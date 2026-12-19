#include "BossCompositionDocument.h"
#include "../../Build/Tool_Defines.h"
#include "../../../Client/Private/Tools/Sequencer/KoukuCompositionCodec.h"
#include "KoukuSaydonActionWorkbench.h"
#include "../../../Client/Private/KoukuSaydonActionWorkbench_Internal.h"
#include "Level_KoukuSaydonArena.h"
#include "ProjectDataRoot.h"
#include "AnimationTargetService.h"
#include "CameraTool.h"
#include "EffectAuthoringResourceTree.h"
#include "EffectRecoveryCamera.h"
#include "WorldGameplayDocument.h"
#include "KoukuCinematicAnimationCatalog.h"
#include "KoukuSaydonPatternTestService.h"
#include "NetworkManager.h"
#include "KoukuSaydonBossTool.h"
#include "Loading_EffectCatalog.h"
#include "Effect_Playback.h"
#include <Windows.h>

#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS) || defined(LOSTARK_VALTAN_AUDITION_SERVICE_HARNESS)
NS_BEGIN(Client)
// VerifyKoukuDiceDurationAuthoring에서 지역 선언에 쓰는 형식이다.
// 이 테스트 전용 접근 형식이 Commit, Append, AppendSavedPresentation 등을 통해 워크벤치 내부 조작을 계약 검사에 노출한다.
struct CKoukuSaydonWorkbenchTestAccess
{
	// 대표 호출 위치 · VerifyKoukuHulaStoredSummon
	// 테스트가 받은 입력을 workbench.Commit_Candidate에 전달하고 처리 결과를 그대로 돌려준다.
	static bool Commit(
		CKoukuSaydonActionWorkbench& workbench, KOUKU_SAYDON_COMPOSITION_DOCUMENT candidate, string& status)
	{
		return workbench.Commit_Candidate(std::move(candidate), "Parent timing fixture", status);
	}
	// 대표 호출 위치 · VerifyKoukuManualLogicAuthoring
	// 테스트가 받은 입력을 workbench.Append_PresentationSource에 전달하고 처리 결과를 그대로 돌려준다.
	static bool Append(
		CKoukuSaydonActionWorkbench& workbench,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& source,
		string& status)
	{
		return workbench.Append_PresentationSource(source, status);
	}
	// 호출 위치 · VerifyKoukuJokerManualBinding (resourceId에 resource->strResourceId 전달)
	// 테스트가 받은 입력을 workbench.Append_PresentationBox에 전달하고 처리 결과를 그대로 돌려준다.
	static bool AppendSavedPresentation(
		CKoukuSaydonActionWorkbench& workbench, const string& resourceId, string& status)
	{
		return workbench.Append_PresentationBox(resourceId, status);
	}
	// 호출 위치 · VerifyKoukuColliderSelectionGroups, VerifyKoukuDiceDurationAuthoring. 호출자에게 workbench.m_TimelinePanel.selectedOccurrenceIds 값을 돌려준다. 참조 반환이므로 원래 저장소의 수명을 따른다.
	static const vector<string>& SelectedBoxes(const CKoukuSaydonActionWorkbench& workbench)
	{
		return workbench.m_TimelinePanel.selectedOccurrenceIds;
	}
	// 대표 호출 위치 · Run_KoukuSoundTimelineContractTests
	// 테스트에서 id에 해당하는 타임라인 상자를 선택한다. toggle은 기존 선택을 추가·해제하는 동작에 전달한다.
	static void Select(CKoukuSaydonActionWorkbench& workbench, const string& id, bool toggle)
	{
		workbench.Select_TimelineBox({}, id, toggle);
	}
	// 호출 위치 · Run_KoukuSoundTimelineContractTests
	// 테스트가 받은 입력을 workbench.Move_PresentationTimelineSelection에 전달하고 처리 결과를 그대로 돌려준다.
	static bool Move(
		CKoukuSaydonActionWorkbench& workbench,
		const string& patternId,
		const vector<string>& ids,
		int64_t delta,
		uint64_t generation,
		string& status)
	{
		return workbench.Move_PresentationTimelineSelection(patternId, ids, delta, generation, status);
	}
	// 호출 위치 · Run_KoukuFixedDamageContractTests
	// 워크벤치의 피해 편집 상태를 미리 수정됨으로 표시해 후속 명령이 이를 처리하는지 확인한다.
	// 실제 패널이 선택 시 사용하는 Bind와 위젯이 수정하는 입력을 테스트에서 그대로 사용한다.
	static KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& BindColliderDetail(
		CKoukuCompositionEditor& editor, const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, const string& occurrenceId)
	{
		const auto box = ranges::find(
			pattern.PresentationOccurrences,
			occurrenceId,
			&Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE::strOccurrenceId);

		if (box == pattern.PresentationOccurrences.end())
		{
			throw runtime_error("Collider detail fixture lost its occurrence.");
		}

		editor.m_BoxDetailKouku.Bind_Collider(editor, pattern, *box);

		return editor.m_BoxDetailKouku.m_PresentationEdit;
	}
	static void TypeColliderDamage(CKoukuCompositionEditor& editor, int percent)
	{
		editor.m_BoxDetailKouku.m_Collider.damageSettings.iPercent = percent;
		editor.m_BoxDetailKouku.m_Collider.damageDirty = true;
	}
	static int ColliderDamage(const CKoukuCompositionEditor& editor)
	{
		return editor.m_BoxDetailKouku.m_Collider.damageSettings.iPercent;
	}
	static bool ApplyColliderDetail(CKoukuCompositionEditor& editor, string& status)
	{
		return editor.m_BoxDetailKouku.Apply_Collider(editor, status);
	}
	static void PrimeDamageDirty(CKoukuSaydonActionWorkbench& workbench)
	{
		workbench.m_BoxDetailKouku.m_Collider.damageDirty = true;
	}
	// 호출 위치 · Run_KoukuFixedDamageContractTests
	// 호출자에게 workbench.m_BoxDetailKouku.m_Collider.damageDirty 값을 돌려준다.
	static bool DamageDirty(const CKoukuSaydonActionWorkbench& workbench)
	{
		return workbench.m_BoxDetailKouku.m_Collider.damageDirty;
	}
	// 호출 위치 · Run_KoukuFixedDamageContractTests
	// 호출자에게 workbench.m_ePatternSelection 값을 돌려준다.
	static KOUKU_PATTERN_SELECTION Selection(const CKoukuSaydonActionWorkbench& workbench)
	{
		return workbench.m_ePatternSelection;
	}
	// 호출 위치 · VerifyKoukuDiceDurationAuthoring, VerifyKoukuCardRainDurationAppend. 호출자에게 돌려주는 결과는 workbench.m_SelectedBoxes[CKoukuSaydonActionWorkbench::BOX_DETAIL_TRACK::LOGIC]이다.
	static const string& SelectedLogicBox(const CKoukuSaydonActionWorkbench& workbench)
	{
		return workbench.m_SelectedBoxes[CKoukuSaydonActionWorkbench::BOX_DETAIL_TRACK::LOGIC];
	}
	// 호출 위치 · VerifyKoukuCardRainDurationAppend. 호출자에게 workbench.m_strSelectedLogicId 값을 돌려준다. 참조 반환이므로 원래 저장소의 수명을 따른다.
	static const string& SelectedLogicResource(const CKoukuSaydonActionWorkbench& workbench)
	{
		return workbench.m_strSelectedLogicId;
	}
	// 호출 위치 · VerifyKoukuCardRainDurationAppend (id에 original.strLogicId 전달)
	// 검사 시나리오가 다음에 편집할 로직의 식별자를 지정한다.
	static void SelectLogicResource(CKoukuSaydonActionWorkbench& workbench, const string& id)
	{
		workbench.m_strSelectedLogicId = id;
	}
	// 호출 위치 · VerifyKoukuCardRainDurationAppend
	// 성공 플래그로 편집 기록을 닫아 테스트가 완료된 수정의 실행 취소 상태를 확인할 수 있게 한다.
	static void FinishHistory(CKoukuSaydonActionWorkbench& workbench)
	{
		workbench.Finish_EditHistory(true);
	}
	// 호출 위치 · VerifyKoukuCircusWorldAppend
	// 테스트가 받은 입력을 workbench.Stage_NewWorldPlacement에 전달하고 처리 결과를 그대로 돌려준다.
	static bool StageWorldPlacement(
		const CKoukuSaydonActionWorkbench& workbench,
		const string& id,
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		optional<KOUKU_SAYDON_WORLD_PLACEMENT>& placement,
		string& status)
	{
		return workbench.Stage_NewWorldPlacement(id, placement, status, &pattern);
	}

	// 호출 위치 · VerifyKoukuHulaStoredSummon. 호출자에게 돌려주는 결과는 workbench.m_SelectedBoxes[CKoukuSaydonActionWorkbench::BOX_DETAIL_TRACK::SUMMON]이다.
	static const string& SelectedSummonBox(const CKoukuSaydonActionWorkbench& workbench)
	{
		return workbench.m_SelectedBoxes[CKoukuSaydonActionWorkbench::BOX_DETAIL_TRACK::SUMMON];
	}
	// 화면을 만들지 않고 제품의 표시 캐시만 호출한다. 문서와 재생 상태는 아래 계약에서 별도로 보존을 검사한다.
	// 호출 위치 · VerifyKoukuPatternChildFolding
	// 테스트가 받은 입력을 workbench.Set_PatternChildRowsExpanded에 전달하고 처리 결과를 그대로 돌려준다.
	static bool ExpandPatternChildren(
		CKoukuSaydonActionWorkbench& workbench, const string& parentId, const string& occurrenceId, bool expanded)
	{
		return workbench.Set_PatternChildRowsExpanded(parentId, occurrenceId, expanded);
	}
	// 호출 위치 · VerifyKoukuPatternChildFolding
	// 테스트가 받은 입력을 workbench.Is_PatternChildRowsExpanded에 전달하고 처리 결과를 그대로 돌려준다.
	static bool PatternChildrenExpanded(
		const CKoukuSaydonActionWorkbench& workbench, const string& parentId, const string& occurrenceId)
	{
		return workbench.Is_PatternChildRowsExpanded(parentId, occurrenceId);
	}
	// 호출 위치 · VerifyKoukuPatternChildFolding 내부 람다
	// 테스트 시나리오의 parent를 기준으로 워크벤치의 하위 패턴 행을 다시 구성한다.
	static void RebuildPatternChildren(
		CKoukuSaydonActionWorkbench& workbench, const KOUKU_SAYDON_COMPOSITION_PATTERN& parent)
	{
		workbench.Rebuild_PatternChildRows(parent);
	}
	// 호출자에게 workbench.m_PatternChildRows 값을 돌려준다. 참조 반환이므로 원래 저장소의 수명을 따른다.
	static const auto& PatternChildren(const CKoukuSaydonActionWorkbench& workbench)
	{
		return workbench.m_PatternChildRows;
	}
	static auto FindPatternChildByOwner(const CKoukuSaydonActionWorkbench& workbench, const string& ownerId)
	{
		return ranges::find(
			workbench.m_PatternChildRows,
			ownerId,
			&CKoukuCompositionEditor::PATTERN_CHILD_ROW::ownerOccurrenceId);
	}
	static auto PatternChildTimeBounds(const CKoukuSaydonActionWorkbench& workbench)
	{
		return ranges::minmax_element(
			workbench.m_PatternChildRows,
			{},
			&CKoukuCompositionEditor::PATTERN_CHILD_ROW::startMs);
	}
	// 호출자에게 workbench.m_PatternChildGroups 값을 돌려준다. 참조 반환이므로 원래 저장소의 수명을 따른다.
	static const auto& PatternChildGroups(const CKoukuSaydonActionWorkbench& workbench)
	{
		return workbench.m_PatternChildGroups;
	}
	// 호출 위치 · VerifyKoukuPatternChildFolding
	// 호출자에게 workbench.m_iPatternChildDisplayRows 값을 돌려준다.
	static size_t PatternChildDisplayRows(const CKoukuSaydonActionWorkbench& workbench)
	{
		return workbench.m_iPatternChildDisplayRows;
	}
	// 호출자에게 workbench.m_strChildRowsStatus 값을 돌려준다. 참조 반환이므로 원래 저장소의 수명을 따른다.
	static const string& PatternChildrenStatus(const CKoukuSaydonActionWorkbench& workbench)
	{
		return workbench.m_strChildRowsStatus;
	}
	// 대표 호출 위치 · VerifyKoukuCircusWorldAppend
	// clock의 밀리초 값을 타임라인 커서에 지정해 해당 시각에 대한 편집 동작을 검사한다.
	static void SetCursor(CKoukuSaydonActionWorkbench& workbench, uint32_t clock)
	{
		workbench.m_TimelinePanel.cursorMs = clock;
	}
	// 호출 위치 · VerifyKoukuPatternChildFolding 내부 람다
	// 호출자에게 workbench.m_TimelinePanel.cursorMs 값을 돌려준다.
	static uint32_t Cursor(const CKoukuSaydonActionWorkbench& workbench)
	{
		return workbench.m_TimelinePanel.cursorMs;
	}
	// 공용 시퀀서가 그릴 시간축 사본을 화면 없이 만든다. 패턴 선택을 맞추고 자식 행 캐시를 먼저 갱신한다.
	// 호출자에게 돌려주는 결과는 workbench.m_CompositionTimeline이다.
	static const COMPOSITION_TIMELINE& BuildCompositionTimeline(
		CKoukuSaydonActionWorkbench& workbench, const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
	{
		workbench.m_ePatternSelection = KOUKU_PATTERN_SELECTION::PATTERN;
		workbench.m_strSelectedPatternId = pattern.strPatternId;

		if (workbench.m_TimelinePanel.selectionPatternId != pattern.strPatternId)
		{
			workbench.Clear_TimelineSelection();
			workbench.m_TimelinePanel.selectionPatternId = pattern.strPatternId;
		}

		workbench.Rebuild_PatternChildRows(pattern);
		workbench.Ensure_CompositionTimeline(pattern, KoukuWorkbenchDetail::Pattern_DurationMs(pattern));

		return workbench.m_CompositionTimeline;
	}
	// 호출 위치 · Run_KoukuCompositionTimelineContractTests (반환값을 revision에 저장)
	// 호출자에게 workbench.m_iCompositionDocumentRevision 값을 돌려준다.
	static uint64_t CompositionDocumentRevision(const CKoukuSaydonActionWorkbench& workbench)
	{
		return workbench.m_iCompositionDocumentRevision;
	}
};
NS_END
NS_BEGIN(BossCompositionDocumentTestsDetail)
static Client::WORLD_GAMEPLAY_PLACEMENT* g_AppendWorldFixture = nullptr;
static filesystem::path g_AppendWorldFixturePath;
static string g_AppendWorldFixtureArea;
static string g_AppendEffectFixtureId;
static shared_ptr<const Client::EFFECT_DOCUMENT_DESC> g_AppendEffectFixture;
NS_END
using namespace BossCompositionDocumentTestsDetail;
// V1 Append의 길이 재조회만 격리된 CPU fixture로 제공한다. 그 외 catalog 접근은 기존처럼 실패한다.
// 호출 위치 · ValtanCanonicalGraphContractTests.cpp의 CEffectCatalog::Find
// 호출자에게 돌려주는 결과는 assetId == g_AppendEffectFixtureId ? g_AppendEffectFixture : nullptr이다.
shared_ptr<const Client::EFFECT_DOCUMENT_DESC> Find_BossEditorEffectFixture(const string& assetId)
{
	return assetId == g_AppendEffectFixtureId ? g_AppendEffectFixture : nullptr;
}
NS_BEGIN(BossCompositionDocumentTestsDetail)
// Resources 계약에서만 합성 V1 행을 빌린다. 다른 테스트가 실수로 인벤토리를 요청하면 기존처럼 실패한다.
class SCOPED_CATALOG_EFFECT final
{
public:
	using RESOURCE = Client::CEffectAuthoringResourceTree::RESOURCE;

	static bool Active() noexcept
	{
		return s_Row != nullptr;
	}

	static bool Read(vector<RESOURCE>& rows, string& status)
	{
		if (!s_Row)
		{
			throw runtime_error("CPU editor contracts unexpectedly queried the live Effect inventory.");
		}

		rows = {*s_Row};
		status = "Fixture V1 Effect metadata.";

		return true;
	}

private:
	inline static thread_local const RESOURCE* s_Row = nullptr;
	const RESOURCE* m_Previous;

public:
	explicit SCOPED_CATALOG_EFFECT(const RESOURCE& row) : m_Previous(std::exchange(s_Row, &row))
	{
	}
	~SCOPED_CATALOG_EFFECT()
	{
		s_Row = m_Previous;
	}
};
NS_END

// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실제 이펙트 자료에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
Client::EFFECT_TOOL_KOUKU_EFFECT_VIEW Client::Describe_KoukuSavedEffect(const string&, const string&, vector<string>)
{
	throw runtime_error("CPU editor contracts unexpectedly described a live saved Effect.");
}
// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실제 이펙트 자료에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
bool Client::Matches_KoukuSavedEffect(const EFFECT_TOOL_KOUKU_EFFECT_VIEW&, const string&)
{
	throw runtime_error("CPU editor contracts unexpectedly searched live saved Effects.");
}
// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실제 이펙트 자료에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
Client::EFFECT_TOOL_KOUKU_EFFECT_TREE Client::Build_KoukuSavedEffectTree(vector<EFFECT_TOOL_KOUKU_EFFECT_VIEW> rows)
{
	// 합성 V1은 일반 Effect다. 쿠크 연출용 항목이 없을 때의 빈 표시 트리만 제공한다.
	if (SCOPED_CATALOG_EFFECT::Active() && rows.empty())
	{
		return {};
	}

	throw runtime_error("CPU editor contracts unexpectedly built the live Effect tree.");
}
// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실제 이펙트 자료에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
void Client::Render_KoukuSavedEffectTree(
	const EFFECT_TOOL_KOUKU_EFFECT_TREE&,
	const function<void(size_t)>&,
	bool,
	string_view,
	const function<bool(size_t)>&)
{
	throw runtime_error("CPU editor contracts unexpectedly rendered the live Effect tree.");
}
// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실제 네트워크에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
CNetworkManager& CNetworkManager::Get()
{
	throw runtime_error("CPU editor contracts unexpectedly requested a live Network manager.");
}
// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실제 네트워크에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
bool CNetworkManager::Is_Connected() const
{
	throw runtime_error("CPU editor contracts unexpectedly inspected a live connection.");
}
// 호출자에게 돌려주는 결과는 service이다.
Client::CKoukuSaydonPatternTestService& Client::CKoukuSaydonPatternTestService::Get()
{
	static CKoukuSaydonPatternTestService service;

	return service;
}
// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실제 네트워크에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
bool Client::CKoukuSaydonPatternTestService::Stop(string&)
{
	throw runtime_error("CPU editor contracts unexpectedly stopped live Server test.");
}
// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실제 카메라에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
bool Client::CLevel_KoukuSaydonArena::Duplicate_CameraShot(string_view, string_view, string&, string&)
{
	throw runtime_error("CPU editor contracts unexpectedly duplicated a live camera shot.");
}
// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실제 카메라에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
bool Client::CLevel_KoukuSaydonArena::Discard_UnsavedCameraShot(string_view, string&)
{
	throw runtime_error("CPU editor contracts unexpectedly discarded a live camera shot.");
}
// CPU 문서 테스트가 새 카메라 메뉴를 링크할 수 있게 하되 실제 자원·Arena 호출은 즉시 실패시킨다.
// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실제 카메라에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
bool Client::CEffectRecoveryCamera::Load_Resource(const string&, const string&, EFFECT_CAMERA_ROW&, string&)
{
	throw runtime_error("CPU editor contracts unexpectedly loaded a live Recovery camera.");
}
// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실제 카메라에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
bool Client::CEffectRecoveryCamera::Read_Inventory(vector<EFFECT_RECOVERY_CAMERA_RESOURCE>&, string&)
{
	throw runtime_error("CPU editor contracts unexpectedly enumerated live Recovery cameras.");
}
// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실제 카메라에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
bool_t Client::CLevel_KoukuSaydonArena::Import_RecoveryCameraShot(
	const string&, const string&, const float4x4_t&, float, string&, string&)
{
	throw runtime_error("CPU editor contracts unexpectedly imported a live Recovery camera.");
}
// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실행 중인 제품 서비스에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
bool_t Client::CAnimationTargetService::Resolve_RootTransform(float4x4_t*)
{
	throw runtime_error("CPU editor contracts unexpectedly sampled a live animation root.");
}
// 호출자에게 돌려주는 결과는 0.3325f이다.
float Client::CEffectPlayback::Calculate_ElementEndSeconds(const EFFECT_ELEMENT_DESC& element, bool)
{
	if (g_AppendEffectFixture && std::any_of(
									 g_AppendEffectFixture->Elements.begin(),
									 g_AppendEffectFixture->Elements.end(),
									 [&](const auto& row)
									 {
										 return &row == &element;
									 }))
	{
		return 0.3325f;
	}

	throw runtime_error("This CPU editor fixture does not provide the Effect playback lifetime contract.");
}
// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실행 중인 제품 서비스에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
bool Client::CKoukuSaydonBossTool::Reload(string&)
{
	throw runtime_error("CPU editor contracts unexpectedly reloaded the live Boss tool.");
}
// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실제 이펙트 자료에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
shared_ptr<const Client::EFFECT_DOCUMENT_DESC> Client::CEffectCatalog::Find_Loaded(const string&)
{
	throw runtime_error("CPU editor contracts unexpectedly queried the live Effect catalog.");
}

// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실행 중인 제품 서비스에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
bool Client::CKoukuCinematicAnimationCatalog::Load(vector<KOUKU_CINEMATIC_ANIMATION_GROUP>&, string&)
{
	throw runtime_error("CPU editor contracts unexpectedly queried the live Cinematic inventory.");
}

bool Client::CEffectAuthoringResourceTree::Read_V1Organization(vector<RESOURCE>& rows, string& status)
{
	return SCOPED_CATALOG_EFFECT::Read(rows, status);
}

bool Client::CEffectAuthoringResourceTree::Read_V1Inventory(vector<RESOURCE>& rows, string& status)
{
	return SCOPED_CATALOG_EFFECT::Read(rows, status);
}

// 이 단계에서 status의 기존 원소를 비운다.
bool_t Client::CWorldGameplayDocument::Load(const filesystem::path& path, const string& area, string& status)
{
	if (g_AppendWorldFixture && path.lexically_normal() == g_AppendWorldFixturePath.lexically_normal() &&
		area == g_AppendWorldFixtureArea)
	{
		status.clear();
		return true;
	}

	throw runtime_error("CPU editor contracts unexpectedly queried live World placement.");
}

// 호출자에게 돌려주는 결과는 g_AppendWorldFixture이다.
Client::WORLD_GAMEPLAY_PLACEMENT* Client::CWorldGameplayDocument::Find(const string& id)
{
	if (g_AppendWorldFixture && id == g_AppendWorldFixture->placementId)
	{
		return g_AppendWorldFixture;
	}

	throw runtime_error("CPU editor contracts unexpectedly queried live World placement.");
}

// CPU editor contracts never create a live Level or operate its camera UI.
// Keep link-only dependencies strict so a new live call fails the contract.
Client::CLevel_KoukuSaydonArena* Client::CLevel_KoukuSaydonArena::s_pActiveInstance = nullptr;

// 이 CPU 편집 검사에서 카메라 저작본을 다시 불러오라는 요청은 대역이 false로 응답한다.
bool_t Client::CLevel_KoukuSaydonArena::Reload_CameraShotAuthoring(string&)
{
	return false;
}

// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실제 카메라에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
bool_t Client::CLevel_KoukuSaydonArena::Ensure_CameraShotAuthoring(string&)
{
	throw runtime_error("CPU editor harness unexpectedly requested live Camera authoring.");
}

// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실제 카메라에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
bool_t Client::CLevel_KoukuSaydonArena::Create_CameraShot(string_view, string&, string&)
{
	throw runtime_error("CPU editor harness unexpectedly requested live Camera creation.");
}

// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실제 카메라에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
bool_t Client::CLevel_KoukuSaydonArena::Update_CameraShot(const KOUKU_CAMERA_SHOT&, string&)
{
	throw runtime_error("CPU editor harness unexpectedly requested live Camera update.");
}

// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실제 카메라에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
bool_t Client::CLevel_KoukuSaydonArena::Capture_CameraShot(string_view, string&)
{
	throw runtime_error("CPU editor harness unexpectedly requested live Camera capture.");
}

// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실제 카메라에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
bool_t Client::CLevel_KoukuSaydonArena::Save_CameraShots(string&)
{
	throw runtime_error("CPU editor harness unexpectedly requested live Camera Save.");
}

// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실제 카메라에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
void Client::CLevel_KoukuSaydonArena::Stop_CompositionCamera(bool_t)
{
	throw runtime_error("CPU editor harness unexpectedly stopped a live Camera.");
}

// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실제 카메라에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
Client::VALTAN_CINEMATIC_CAMERA_CUE Client::CLevel_KoukuSaydonArena::CameraShot_ToCue(const KOUKU_CAMERA_SHOT&)
{
	throw runtime_error("CPU editor harness unexpectedly requested a live Camera cue.");
}

// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실제 카메라에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
bool_t Client::CCameraTool::Capture_ViewPose(VALTAN_CINEMATIC_CAMERA_POSE&)
{
	throw runtime_error("CPU editor harness unexpectedly captured a live Camera.");
}

// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실행 중인 제품 서비스에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
string Client::CAnimationTargetService::Resolve_AssetName()
{
	throw runtime_error("CPU editor harness unexpectedly queried the live animation target.");
}

// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실행 중인 제품 서비스에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
shared_ptr<Client::CCharacter> Client::CAnimationTargetService::Resolve_SceneCharacter()
{
	throw runtime_error("CPU editor harness unexpectedly queried the live Scene Character.");
}

// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실행 중인 제품 서비스에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
bool_t Client::CAnimationTargetService::Resolve_ModelTarget(ANIMATION_BONE_TARGET, ANIMATION_MODEL_TARGET_VIEW&)
{
	throw runtime_error("CPU editor harness unexpectedly queried a live bone target.");
}
#endif

NS_BEGIN(BossCompositionDocumentTestsDetail)
class SCOPED_TEST_DIRECTORY final
{
private:
	filesystem::path m_Path;

public:
	// 테스트가 소유할 임시 경로를 생성자 초기화 목록에서 보관하고, 이 객체의 수명에 정리를 묶는다.
	explicit SCOPED_TEST_DIRECTORY(filesystem::path path) : m_Path(std::move(path))
	{
	}
	// 테스트 종료나 예외로 범위를 벗어날 때 자신이 보관한 임시 경로의 파일을 정리한다.
	~SCOPED_TEST_DIRECTORY()
	{
		error_code error;
		filesystem::remove_all(m_Path, error);
	}
};

class SCOPED_ENVIRONMENT_VARIABLE final
{
public:
	// 대표 호출 위치 · VerifyFixedSourceClosureAndRollback (value에 fixture.dataRoot 전달)
	// 호출자에게 돌려주는 결과는 FALSE != SetEnvironmentVariableW( m_Name.c_str(), value.c_str())이다.
	bool Set(const filesystem::path& value)
	{
		return FALSE != SetEnvironmentVariableW(m_Name.c_str(), value.c_str());
	}

private:
	wstring m_Name;
	wstring m_Previous;
	bool m_HadValue = false;

public:
	// 변수를 바꾸기 전의 존재 여부와 Windows 환경 변수 값을 보관해 소멸 시 복원할 수 있게 한다.
	explicit SCOPED_ENVIRONMENT_VARIABLE(const wchar_t* name) : m_Name(name)
	{
		const DWORD required = GetEnvironmentVariableW(m_Name.c_str(), nullptr, 0u);

		if (0u == required)
		{
			return;
		}

		vector<wchar_t> value(required);
		const DWORD copied = GetEnvironmentVariableW(m_Name.c_str(), value.data(), required);

		if (0u != copied && copied < required)
		{
			m_HadValue = true;
			m_Previous.assign(value.data(), copied);
		}
	}
	// 검사 시작 전에 보관한 값으로 환경 변수를 복원한다. 원래 없던 변수는 제거한다.
	~SCOPED_ENVIRONMENT_VARIABLE()
	{
		SetEnvironmentVariableW(m_Name.c_str(), m_HadValue ? m_Previous.c_str() : nullptr);
	}
};

// 대표 호출 위치 · Verify_KoukuBingoFields
// 호출자가 준 조건이 실패하면 검사 위치의 설명을 붙여 예외로 알린다.
static void Require(const bool condition, const char* const message)
{
	if (!condition)
	{
		throw runtime_error(message);
	}
}

// 대표 호출 위치 · Build_Fixture (path에 fixture.koukuSaydonBossPath 전달)
// 테스트 파일을 바이너리 모드로 열어 내용을 그대로 읽는다. 호출자가 저장 전후의 텍스트를 비교할 때 사용한다.
static string ReadText(const filesystem::path& path)
{
	ifstream input(path, ios::binary);

	return {istreambuf_iterator<char>(input), istreambuf_iterator<char>()};
}

// 대표 호출 위치 · VerifyFixedSourceClosureAndRollback (path에 fixture.koukuSaydonArenaPath 전달)
// 호출자가 만든 시험용 텍스트를 지정한 경로에 쓰고 파일 기록 성공 여부를 반환한다.
static bool WriteText(const filesystem::path& path, const string_view text)
{
	error_code error;
	filesystem::create_directories(path.parent_path(), error);

	if (error)
	{
		return false;
	}

	ofstream output(path, ios::binary | ios::trunc);
	output.write(text.data(), static_cast<streamsize>(text.size()));

	return output.good();
}

// 대표 호출 위치 · Build_Fixture (destination에 fixture.koukuSaydonBossPath 전달)
// 목적지의 상위 디렉터리를 만든 뒤 테스트용 사본을 준비한다. 파일시스템 오류는 호출자에게 실패로 전달한다.
static bool CopyFixture(const filesystem::path& source, const filesystem::path& destination)
{
	error_code error;
	filesystem::create_directories(destination.parent_path(), error);

	if (error)
	{
		return false;
	}

	return filesystem::copy_file(source, destination, filesystem::copy_options::overwrite_existing, error) && !error;
}

// 대표 호출 위치 · VerifyLegacyEditorMigration
// text에서 처음 찾은 needle만 replacement로 바꾼다. 바꿀 위치가 없으면 원문을 유지하고 false를 반환한다.
static bool ReplaceOnce(string& text, const string_view needle, const string_view replacement)
{
	const size_t offset = text.find(needle);

	if (string::npos == offset)
	{
		return false;
	}

	text.replace(offset, needle.size(), replacement);

	return true;
}

// VerifyFixedSourceClosureAndRollback에서 지역 선언에 쓰고, RequirePreserved에서 매개변수로 받는다.
// 검사 코드의 VerifyFixedSourceClosureAndRollback에서 같은 값으로 묶이는 compositionId, sequencerId, bossRevision를 이 형식으로 전달한다.
struct CATALOG_SNAPSHOT final
{
	// RequirePreserved에서 편집 전후 catalog 사본의 revision과 개별 건수를 필드별로 대조한다.
	bool operator==(const CATALOG_SNAPSHOT&) const = default;
	string compositionId;
	string sequencerId;
	uint32_t bossRevision = 0u;
	uint32_t arenaRevision = 0u;
	size_t profileCount = 0u;
	size_t trackCount = 0u;
};

// 대표 호출 위치 · RequirePreserved
// 검사 조건 중 nullptr != boss && nullptr != arena가 참인지 확인해 이 경로의 회귀를 검출한다.
static CATALOG_SNAPSHOT Snapshot(
	const Client::CCompositionDocumentCatalog& catalog, const string& compositionId, const string& sequencerId)
{
	const Client::CBossCompositionDocument* boss = catalog.Find_Boss(compositionId);
	const Client::CArenaSequencerDocument* arena = catalog.Find_Arena(sequencerId);

	Require(nullptr != boss && nullptr != arena, "selected descriptor pair is missing from the catalog");

	return {
		boss->Get_CompositionId(),
		arena->Get_SequencerId(),
		boss->Get_Revision(),
		arena->Get_Revision(),
		boss->Get_Coverage().profiles.size(),
		arena->Get_Tracks().size()};
}

// BossCompositionDocumentContractTests.cpp의 BuildFixture에서 dataRoot·koukuSaydonArenaBaseline 필드에 값을 기록한다.
// BossCompositionDocumentContractTests.cpp의 VerifyFixedSourceClosureAndRollback에서 koukuSaydonArenaBaseline·koukuSaydonBossBaseline 값을 읽는다.
// 검사 코드의 Build_Fixture, VerifyFixedSourceClosureAndRollback에서 같은 값으로 묶이는 testRoot, dataRoot, koukuSaydonBossPath를 이 형식으로 전달한다.
struct FIXTURE final
{
	filesystem::path testRoot;
	filesystem::path dataRoot;
	filesystem::path koukuSaydonBossPath;
	filesystem::path koukuSaydonArenaPath;
	filesystem::path valtanBossPath;
	filesystem::path valtanArenaPath;
	string koukuSaydonBossBaseline;
	string koukuSaydonArenaBaseline;
	string valtanBossBaseline;
	string valtanArenaBaseline;
	Client::CCompositionDocumentCatalog catalog;
	CATALOG_SNAPSHOT committed;
};

// 호출 위치 · VerifyFixedSourceClosureAndRollback (반환값을 fixture에 저장)
// 호출자에게 돌려주는 결과는 fixture이다.
static FIXTURE Build_Fixture()
{
	const filesystem::path repositoryDataRoot = Client::CProjectDataRoot::Get();

	FIXTURE fixture;
	fixture.testRoot =
		filesystem::temp_directory_path() / ("LostArkBossCompositionDocumentHarness-" +
											 to_string(GetCurrentProcessId()) + "-" + to_string(GetTickCount64()));
	fixture.dataRoot = fixture.testRoot / "Data";
	fixture.koukuSaydonBossPath = fixture.dataRoot / "Compositions/Bosses/KoukuSaydonGate1.bosscomposition.json";
	fixture.koukuSaydonArenaPath = fixture.dataRoot / "Compositions/Sequences/KoukuSaydonArena.sequencer.json";
	fixture.valtanBossPath = fixture.dataRoot / "Compositions/Bosses/Valtan.bosscomposition.json";
	fixture.valtanArenaPath = fixture.dataRoot / "Compositions/Sequences/ValtanArena.sequencer.json";
	Require(
		CopyFixture(
			repositoryDataRoot / "Compositions/Bosses/KoukuSaydonGate1.bosscomposition.json",
			fixture.koukuSaydonBossPath) &&
			CopyFixture(
				repositoryDataRoot / "Compositions/Sequences/KoukuSaydonArena.sequencer.json",
				fixture.koukuSaydonArenaPath) &&
			CopyFixture(
				repositoryDataRoot / "Compositions/Bosses/Valtan.bosscomposition.json",
				fixture.valtanBossPath) &&
			CopyFixture(
				repositoryDataRoot / "Compositions/Sequences/ValtanArena.sequencer.json",
				fixture.valtanArenaPath),
		"could not copy Composition descriptor fixtures");

	const vector<filesystem::path> sourceFiles{
		"Valtan/Valtan.gameplay.json",
		"Valtan/Valtan.presentation.json",
		"Valtan/Valtan.combatobjects.json",
		"Valtan/Valtan.worldeventsets.json",
		"Animation/Authored/Valtan/Valtan.patternbindings.json",
		"Animation/Authored/Valtan/Valtan.patterneffectcues.json",
		"Animation/Authored/Valtan/Valtan.patterneffectv1aliases.json",
		"Effects/V2/Bindings/BOSS_VALTAN.effectv2bindings.json",
		"Animation/Authored/Valtan/Valtan.patternsoundcues.json",
		"Animation/Authored/Valtan/Valtan.patternshakecues.json",
		"Animation/Authored/Valtan/Valtan.combatobjectsoundcues.json",
		"Maps/Authoring/LV_LUT_HEARTRB_ED/LV_LUT_HEARTRB_ED.mapeffects.json",
		"Maps/Authoring/LV_LUT_HEARTRB_ED/LV_LUT_HEARTRB_ED.maplights.json",
		"Animation/Reference/KoukuSaydon/MN_RPCZ_00.actionreference.json",
		"Animation/Authored/KoukuSaydon/MN_RPCZ_00.actionbindings.json",
		"Animation/Authored/KoukuSaydon/MN_RPCZ_00.patternbindings.json",
		"Animation/Reference/KoukuSaydon/MN_RPCT_05.actionreference.json",
		"Animation/Authored/KoukuSaydon/MN_RPCT_05.actionbindings.json",
		"Animation/Authored/KoukuSaydon/MN_RPCT_05.patternbindings.json",
		"Animation/Reference/KoukuSaydon/MN_RPCT_06.actionreference.json",
		"Animation/Authored/KoukuSaydon/MN_RPCT_06.actionbindings.json",
		"Animation/Authored/KoukuSaydon/MN_RPCT_06.patternbindings.json",
		"Animation/Reference/KoukuSaydon/MN_RPCT_07.actionreference.json",
		"Animation/Authored/KoukuSaydon/MN_RPCT_07.actionbindings.json",
		"Animation/Authored/KoukuSaydon/MN_RPCT_07.patternbindings.json",
		"Maps/Authoring/LV_LUT_MIDNIGHTC_ED/LV_LUT_MIDNIGHTC_ED.worldsequences.json",
		"Maps/Authoring/LV_LUT_MIDNIGHTC_ED/LV_LUT_MIDNIGHTC_ED.camerashots.json",
		"Rendering/Authored/RenderingProfiles.json",
		"Items/ItemCatalog.json",
	};

	for (const filesystem::path& relative : sourceFiles)
	{
		Require(WriteText(fixture.dataRoot / relative, "{}\n"), "could not create a Composition owner placeholder");
	}

	fixture.koukuSaydonBossBaseline = ReadText(fixture.koukuSaydonBossPath);
	fixture.koukuSaydonArenaBaseline = ReadText(fixture.koukuSaydonArenaPath);
	fixture.valtanBossBaseline = ReadText(fixture.valtanBossPath);
	fixture.valtanArenaBaseline = ReadText(fixture.valtanArenaPath);

	return fixture;
}

// 호출 위치 · VerifyFixedSourceClosureAndRollback (expected에 fixture.committed 전달)
// 검사 조건 중 Snapshot(catalog, compositionId, sequencerId) == expected가 참인지 확인해 이 경로의 회귀를 검출한다.
static void RequirePreserved(
	const Client::CCompositionDocumentCatalog& catalog,
	const CATALOG_SNAPSHOT& expected,
	const string& compositionId,
	const string& sequencerId)
{
	Require(
		Snapshot(catalog, compositionId, sequencerId) == expected,
		"failed pair load replaced the last committed descriptor pair");
}

// 호출 위치 · Run_BossCompositionDocumentContractTests
// 검사 조건 중 dataEnvironment.Set(fixture.dataRoot)가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyFixedSourceClosureAndRollback()
{
	FIXTURE fixture = Build_Fixture();
	SCOPED_TEST_DIRECTORY cleanup(fixture.testRoot);
	SCOPED_ENVIRONMENT_VARIABLE dataEnvironment(L"LOSTARK_PROJECT_DATA_ROOT");

	Require(dataEnvironment.Set(fixture.dataRoot), "could not redirect the Composition Data root");

	string status;

	Require(
		fixture.catalog.Load_Pair("boss.composition.koukusaydon", "arena.sequencer.koukusaydon", status),
		("valid KoukuSaydon descriptor pair failed: " + status).c_str());
	fixture.committed = Snapshot(fixture.catalog, "boss.composition.koukusaydon", "arena.sequencer.koukusaydon");

	string wrongArenaPath = fixture.koukuSaydonArenaBaseline;

	Require(
		ReplaceOnce(
			wrongArenaPath,
			"Data/Maps/Authoring/LV_LUT_MIDNIGHTC_ED/LV_LUT_MIDNIGHTC_ED.worldsequences.json",
			"Data/Items/ItemCatalog.json") &&
			WriteText(fixture.koukuSaydonArenaPath, wrongArenaPath),
		"could not stage the wrong Arena source path fixture");
	Require(
		!fixture.catalog.Load_Pair("boss.composition.koukusaydon", "arena.sequencer.koukusaydon", status) &&
			status.find("source role/path closure") != string::npos,
		"native Arena parser accepted a Python-rejected source path");
	RequirePreserved(fixture.catalog, fixture.committed, "boss.composition.koukusaydon", "arena.sequencer.koukusaydon");

	Require(
		WriteText(fixture.koukuSaydonArenaPath, fixture.koukuSaydonArenaBaseline),
		"could not restore the Arena descriptor fixture");
	string wrongBossRole = fixture.koukuSaydonBossBaseline;

	Require(
		ReplaceOnce(wrongBossRole, "ACTION_REFERENCE_MN_RPCZ_00", "ACTION_REFERENCE_WRONG") &&
			WriteText(fixture.koukuSaydonBossPath, wrongBossRole),
		"could not stage the wrong Boss source role fixture");
	Require(
		!fixture.catalog.Load_Pair("boss.composition.koukusaydon", "arena.sequencer.koukusaydon", status) &&
			status.find("source role/path closure") != string::npos,
		"native Boss parser accepted a Python-rejected source role");
	RequirePreserved(fixture.catalog, fixture.committed, "boss.composition.koukusaydon", "arena.sequencer.koukusaydon");

	Require(
		WriteText(fixture.koukuSaydonBossPath, fixture.koukuSaydonBossBaseline),
		"could not restore the Boss descriptor fixture");
	string extraArenaSource = fixture.koukuSaydonArenaBaseline;
	const size_t sourceStart = extraArenaSource.find("\"sourceDocuments\"");
	const size_t sourceEnd = extraArenaSource.find("\n  ],", sourceStart);

	Require(
		string::npos != sourceStart && string::npos != sourceEnd,
		"could not locate the Arena sourceDocuments fixture");
	extraArenaSource.insert(
		sourceEnd,
		",\n    {\n      \"role\": \"UNUSED\",\n"
		"      \"path\": \"Data/Items/ItemCatalog.json\"\n    }");
	Require(
		WriteText(fixture.koukuSaydonArenaPath, extraArenaSource),
		"could not stage the extra Arena source fixture");
	Require(
		!fixture.catalog.Load_Pair("boss.composition.koukusaydon", "arena.sequencer.koukusaydon", status) &&
			status.find("source role/path closure") != string::npos,
		"native Arena parser accepted a Python-rejected extra source");
	RequirePreserved(fixture.catalog, fixture.committed, "boss.composition.koukusaydon", "arena.sequencer.koukusaydon");

	Require(
		WriteText(fixture.koukuSaydonArenaPath, fixture.koukuSaydonArenaBaseline),
		"could not restore the extra Arena source fixture");
	Client::CCompositionDocumentCatalog valtanCatalog;

	Require(
		valtanCatalog.Load_Pair("boss.composition.valtan", "arena.sequencer.valtan", status),
		("valid Valtan descriptor pair failed: " + status).c_str());

	const CATALOG_SNAPSHOT valtanCommitted =
		Snapshot(valtanCatalog, "boss.composition.valtan", "arena.sequencer.valtan");

	string wrongValtanBossRole = fixture.valtanBossBaseline;

	Require(
		ReplaceOnce(wrongValtanBossRole, "\"role\": \"GAMEPLAY\"", "\"role\": \"WRONG_GAMEPLAY\"") &&
			WriteText(fixture.valtanBossPath, wrongValtanBossRole),
		"could not stage the wrong Valtan Boss source role fixture");
	Require(
		!valtanCatalog.Load_Pair("boss.composition.valtan", "arena.sequencer.valtan", status) &&
			status.find("source role/path closure") != string::npos,
		"native Valtan Boss parser accepted a Python-rejected source role");
	RequirePreserved(valtanCatalog, valtanCommitted, "boss.composition.valtan", "arena.sequencer.valtan");

	Require(
		WriteText(fixture.valtanBossPath, fixture.valtanBossBaseline),
		"could not restore the Valtan Boss descriptor fixture");
	string wrongValtanArenaPath = fixture.valtanArenaBaseline;

	Require(
		ReplaceOnce(
			wrongValtanArenaPath,
			"Data/Maps/Authoring/LV_LUT_HEARTRB_ED/LV_LUT_HEARTRB_ED.mapeffects.json",
			"Data/Items/ItemCatalog.json") &&
			WriteText(fixture.valtanArenaPath, wrongValtanArenaPath),
		"could not stage the wrong Valtan Arena source path fixture");
	Require(
		!valtanCatalog.Load_Pair("boss.composition.valtan", "arena.sequencer.valtan", status) &&
			status.find("source role/path closure") != string::npos,
		"native Valtan Arena parser accepted a Python-rejected source path");
	RequirePreserved(valtanCatalog, valtanCommitted, "boss.composition.valtan", "arena.sequencer.valtan");
}
NS_END

// 호출 위치 · Main.cpp의 main (반환값을 BossCompositionDocumentFailures에 저장)
// 이 계약 검사 묶음을 실행하고 나온 정수 결과를 상위 테스트 실행기에 전달한다.
int Run_BossCompositionDocumentContractTests()
{
	try
	{
		VerifyFixedSourceClosureAndRollback();
		cout << "BossCompositionDocumentContractTests: 7/7 passed\n";
		return 0;
	}
	catch (const exception& error)
	{
		cerr << "BossCompositionDocumentContractTests: FAIL: " << error.what() << '\n';
		return 1;
	}
}

NS_BEGIN(BossCompositionDocumentTestsDetail)
// 대표 호출 위치 · VerifyKoukuSequenceDocumentIsolation (status에 row.strLoadError 전달)
// succeeded가 false이면 어느 편집 단계(step)가 왜 실패했는지 status와 함께 예외로 보고한다.
static void RequireEditorStep(const bool succeeded, const string& status, const char* const step)
{
	if (!succeeded)
	{
		throw runtime_error(string(step) + ": " + status);
	}
}

// 호출 위치 · VerifyKoukuGateBundleStorage, VerifyKoukuObjectContactAuthoring. 검사 조건 중 found != patterns.end()가 참인지 확인해 이 경로의 회귀를 검출한다.
static const Client::KOUKU_SAYDON_COMPOSITION_PATTERN& EditorPattern(
	const Client::CKoukuSaydonActionWorkbench& workbench, const string& patternId)
{
	const auto& patterns = workbench.Get_Composition().Patterns;
	const auto found = ranges::find(patterns, patternId, &Client::KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);

	Require(found != patterns.end(), "editor Pattern was lost");

	return *found;
}

// 대표 호출 위치 · Run_KoukuFixedDamageContractTests
// 검사 조건 중 !workbench.Is_Dirty()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void RequireEditorRoundtrip(Client::CKoukuSaydonActionWorkbench& workbench)
{
	string status;

	RequireEditorStep(workbench.Save(status), status, "save editor draft");
	Require(!workbench.Is_Dirty(), "successful Save left the draft dirty");

	const auto saved = workbench.Get_Composition();

	RequireEditorStep(workbench.Reload(status), status, "reload saved editor draft");
	Require(
		workbench.Get_Composition() == saved,
		"Save/Reload changed Stage, occurrence, profile, timing or stable ID");
}

// 대표 호출 위치 · Run_KoukuSequenceDocumentContractTests
// 한 워크벤치에서 같은 패턴 ID를 가진 문서를 오갈 때 초안·선택·편집 이력의 소유자를 검사한다.
// 격리한 실제 파일을 열고 메모리만 편집하여 저장 전환이나 다른 문서의 이력 소비를 함께 검출한다.
static void VerifySharedWorkbenchHistory()
{
	using namespace Client;
	CKoukuCompositionWorkbench workbench;
	string status;
	auto& pattern = workbench.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);
	auto& sequence = workbench.Open_Document(KOUKU_COMPOSITION_WORKSPACE::SEQUENCE);

	RequireEditorStep(pattern.Reload(status), status, "load Pattern draft");
	RequireEditorStep(sequence.Reload(status), status, "load Sequence draft");
	Require(
		!pattern.Get_Composition().Patterns.empty() && !sequence.Get_Composition().Patterns.empty(),
		"both fixture documents need a Pattern for the independent history check");

	const string id = pattern.Get_Composition().Patterns.front().strPatternId;

	Require(sequence.Get_Composition().Patterns.front().strPatternId == id, "fixture requires overlapping Pattern IDs");

	const auto patternName = pattern.Get_Composition().Patterns.front().strDisplayName;
	const auto sequenceName = sequence.Get_Composition().Patterns.front().strDisplayName;

	RequireEditorStep(pattern.Select_PatternById(id, status), status, "select Pattern row");
	RequireEditorStep(sequence.Select_PatternById(id, status), status, "select Sequence row");
	RequireEditorStep(pattern.Rename_Pattern(id, "Pattern draft", status), status, "edit Pattern");
	Require(!sequence.Is_Dirty(), "editing Pattern dirtied Sequence");
	RequireEditorStep(sequence.Rename_Pattern(id, "Sequence draft", status), status, "edit Sequence");
	auto& reopened = workbench.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

	Require(&reopened == &pattern && reopened.Get_SelectedPatternId() == id, "switch lost the selected Pattern");
	RequireEditorStep(sequence.Undo_Edit(status), status, "undo Sequence");
	Require(
		sequence.Get_Composition().Patterns.front().strDisplayName == sequenceName &&
			pattern.Get_Composition().Patterns.front().strDisplayName == "Pattern draft" && pattern.Is_Dirty(),
		"Sequence Undo changed the Pattern draft or consumed the wrong edit");
	RequireEditorStep(pattern.Undo_Edit(status), status, "undo Pattern");
	Require(
		pattern.Get_Composition().Patterns.front().strDisplayName == patternName,
		"Pattern Undo lost its own baseline");
	RequireEditorStep(sequence.Redo_Edit(status), status, "redo Sequence");
	Require(
		sequence.Get_Composition().Patterns.front().strDisplayName == "Sequence draft" &&
			pattern.Get_Composition().Patterns.front().strDisplayName == patternName,
		"Sequence Redo changed the Pattern draft");
}

static bool Has_PreservedInvalidJson(const Client::KOUKU_SAYDON_COMPOSITION_PATTERN& row)
{
	return !row.strLoadError.empty() && row.strPreservedJson.find("invalid") != string::npos;
}

static bool Has_RejectedRootScale(const Client::KOUKU_SAYDON_COMPOSITION_PATTERN& row)
{
	return !row.strLoadError.empty() && row.strPreservedJson.find("animationRootHorizontalScale") != string::npos;
}

// 검사 조건 중 WriteText(sequencePath, CKoukuSaydonCompositionDocument::Serialize(sequenceSeed))가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyKoukuSequenceDocumentIsolation(
	const filesystem::path& actionPath, const filesystem::path& sequencePath)
{
	using namespace Client;
	const auto actionBytes = ReadText(actionPath);
	string status;

	// 현재 저작본은 관문마다 여러 완결 연출을 허용한다. 이 검사는 자동 진입의
	// 단일 소유자 계약을 검사하므로 임시 복사본에만 관문별 첫 진입 세 개를 구성한다.
	KOUKU_SAYDON_COMPOSITION_DOCUMENT sequenceSeed;

	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Parse_Text(ReadText(sequencePath), sequenceSeed, status),
		status,
		"load configurable Sequence fixture");
	vector<string> seededGates;

	for (auto& row : sequenceSeed.Patterns)
	{
		const bool combatGate = row.strGateId == "GATE1" || row.strGateId == "GATE2" || row.strGateId == "GATE3";
		row.bEnterCombatOnFinish =
			row.bEnterCombatOnFinish && combatGate &&
			std::find(seededGates.begin(), seededGates.end(), row.strGateId) == seededGates.end();

		// 판단 1. 연출이 끝난 뒤 전투에 들어간다고 표시된 관문만 따로 모은다. 저장한 시퀀스가 관문별 진입 의도를 보존하는지 비교할 기준이다.
		if (row.bEnterCombatOnFinish)
		{
			seededGates.push_back(row.strGateId);
		}
	}

	Require(
		WriteText(sequencePath, CKoukuSaydonCompositionDocument::Serialize(sequenceSeed)),
		"could not prepare isolated Sequence entry fixture");

	const auto sequenceBytes = ReadText(sequencePath);
	CKoukuSaydonCompositionDocument action(actionPath), sequence(sequencePath);

	Require(
		CKoukuSaydonCompositionDocument::Resolve_Path() == actionPath &&
			CKoukuSaydonCompositionDocument::Resolve_SequencePath() == sequencePath,
		"Action and Sequence resolvers do not select their independent Data files");
	RequireEditorStep(action.Reload(status), status, "load Action owner for isolation");
	RequireEditorStep(sequence.Reload(status), status, "load independent Sequence seed");

	const auto actionGood = action.Get_LastGood();
	const auto sequenceGood = sequence.Get_LastGood();
	vector<const KOUKU_SAYDON_COMPOSITION_PATTERN*> entries;
	vector<const KOUKU_SAYDON_COMPOSITION_PATTERN*> legacyGateOne;

	for (const auto& row : sequenceGood.Patterns)
	{
		RequireEditorStep(
			row.strLoadError.empty(),
			row.strLoadError,
			("admit Sequence seed " + row.strPatternId).c_str());

		if (row.bEnterCombatOnFinish)
		{
			entries.push_back(&row);
		}
		else if (row.strGateId == "GATE1")
		{
			legacyGateOne.push_back(&row);
		}
	}

	Require(
		sequenceGood.strCompositionId == "boss.composition.koukusaydon.sequencer" && entries.size() == 3u &&
			legacyGateOne.size() >= 2u,
		"Sequence seed lost the three combat entries or legacy Gate 1 timelines");

	const auto entryFor = [&](const string_view gate) -> const KOUKU_SAYDON_COMPOSITION_PATTERN&
	{
		const auto found = ranges::find(entries, gate, &Client::KOUKU_SAYDON_COMPOSITION_PATTERN::strGateId);

		Require(
			found != entries.end() &&
				ranges::count(entries, gate, &Client::KOUKU_SAYDON_COMPOSITION_PATTERN::strGateId) == 1,
			"Gate must have exactly one combat entry");
		return **found;
	};
	KOUKU_SAYDON_COMPOSITION_DOCUMENT roundTrip;

	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Parse_Text(
			CKoukuSaydonCompositionDocument::Serialize(sequenceGood),
			roundTrip,
			status),
		status,
		"entry metadata round trip");
	Require(roundTrip == sequenceGood, "Sequence serialization lost combat entry metadata or authored lanes");

	auto malformedText = CKoukuSaydonCompositionDocument::Serialize(sequenceGood);

	Require(
		ReplaceOnce(malformedText, "\"enterCombatOnFinish\": true", "\"enterCombatOnFinish\": \"invalid\""),
		"could not stage malformed entry metadata");
	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Parse_Text(malformedText, roundTrip, status),
		status,
		"isolate malformed combat entry metadata");
	Require(
		std::count_if(roundTrip.Patterns.begin(), roundTrip.Patterns.end(), Has_PreservedInvalidJson) == 1,
		"malformed entry metadata did not preserve exactly the failed Pattern");

	CKoukuCompositionWorkbench sequenceWorkbenchHost;
	auto& sequenceWorkbench = sequenceWorkbenchHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::SEQUENCE);

	RequireEditorStep(sequenceWorkbench.Reload(status), status, "load Sequence playback workspace");

	const auto consumeSequence = [&](const string& expectedId, const bool expectedPaused = false)
	{
		KOUKU_SAYDON_COMPOSITION_PATTERN pattern;
		uint32_t clockMs = 999u;
		bool_t paused = false;
		string target;

		Require(
			sequenceWorkbench.Consume_PatternPreviewRequest(pattern, clockMs, paused, target) &&
				pattern.strPatternId == expectedId && pattern.bEnterCombatOnFinish && clockMs == 0u &&
				paused == expectedPaused && target.empty(),
			"Complete Play lost its entry selection, zero start or pause state");
		Require(
			!sequenceWorkbench.Consume_PatternPreviewRequest(pattern, clockMs, paused, target),
			"Complete Play submitted the entry twice");
	};
	const auto& gateOne = entryFor("GATE1");

	RequireEditorStep(
		sequenceWorkbench.Select_PatternById(legacyGateOne.back()->strPatternId, status),
		status,
		"select legacy finale before Complete Play");
	RequireEditorStep(sequenceWorkbench.Request_CompleteSequencePlay(status), status, "queue integrated entry");
	Require(
		sequenceWorkbench.Get_SelectedPatternId() == gateOne.strPatternId &&
			!sequenceWorkbench.Advance_CompleteSequencePlay(gateOne.strPatternId),
		"unadmitted entry advanced");
	Require(sequenceWorkbench.Request_PreviewPause(), "queued entry could not pause");
	consumeSequence(gateOne.strPatternId, true);
	sequenceWorkbench.Notify_SequencePreviewAdmission(false, "WORLD source unavailable");
	Require(
		!sequenceWorkbench.Is_CompleteSequencePlaying() &&
			!sequenceWorkbench.Advance_CompleteSequencePlay(gateOne.strPatternId) &&
			sequenceWorkbench.Get_Status().find("WORLD source unavailable") != string::npos,
		"failed entry admission started combat or discarded its reason");

	for (const string gate : {"GATE1", "GATE2", "GATE3"})
	{
		const auto& entry = entryFor(gate);

		RequireEditorStep(
			sequenceWorkbench.Request_CompleteSequencePlay(status, gate),
			status,
			"queue exact Gate entry");
		consumeSequence(entry.strPatternId);
		sequenceWorkbench.Notify_SequencePreviewAdmission(true, "entry ready");
		Require(
			!sequenceWorkbench.Advance_CompleteSequencePlay(legacyGateOne.front()->strPatternId),
			"legacy/clear/maze completion advanced combat entry");
		string completedGate;

		Require(
			sequenceWorkbench.Advance_CompleteSequencePlay(entry.strPatternId, &completedGate) &&
				!sequenceWorkbench.Is_CompleteSequencePlaying() && completedGate == gate,
			"entry completion queued another cutscene or handed off the wrong Gate");
		Require(
			!sequenceWorkbench.Advance_CompleteSequencePlay(entry.strPatternId, &completedGate) &&
				completedGate.empty(),
			"duplicate completion started combat twice");
	}

	RequireEditorStep(sequenceWorkbench.Select_PatternById(gateOne.strPatternId, status), status, "return to Gate 1");
	sequenceWorkbench.Set_CompleteSequenceAdmission(
		[](string_view gate, string& reason)
		{
			reason = "saved flow unavailable for " + string(gate);
			return false;
		});
	Require(
		!sequenceWorkbench.Request_CompleteSequencePlay(status, "GATE1") &&
			!sequenceWorkbench.Is_CompleteSequencePlaying() && status == "saved flow unavailable for GATE1",
		"failed battle preflight started the entry or discarded its failure");
	sequenceWorkbench.Set_CompleteSequenceAdmission({});
	RequireEditorStep(sequenceWorkbench.Request_CompleteSequencePlay(status), status, "queue before owner loss");
	sequenceWorkbench.Cancel_CompleteSequencePlay();
	KOUKU_SAYDON_COMPOSITION_PATTERN cancelled;
	uint32_t clock = 0u;
	bool_t paused = false;
	string target;

	Require(
		!sequenceWorkbench.Is_CompleteSequencePlaying() &&
			!sequenceWorkbench.Consume_PatternPreviewRequest(cancelled, clock, paused, target),
		"owner loss retained an automatic entry request");
	Require(
		!sequenceWorkbench.Request_CompleteSequencePlay(status, "BINGO"),
		"Gate without an entry replayed another Gate");
	CKoukuCompositionWorkbench actionWorkbenchHost;
	auto& actionWorkbench = actionWorkbenchHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

	Require(!actionWorkbench.Request_CompleteSequencePlay(status), "Action workspace admitted Sequence Complete Play");
	Require(
		KOUKU_SAYDON_COMPOSITION_PATTERN{}.fAnimationRootHorizontalScale == 1.0,
		"omitted horizontal root scale did not keep its original displacement");

	for (const double scale : {0.0, 0.5})
	{
		auto scaled = sequenceGood;
		scaled.iRevision = sequence.Get_LastGood().iRevision;

		for (auto& row : scaled.Patterns)
		{
			row.fAnimationRootHorizontalScale = scale;
		}

		RequireEditorStep(
			CKoukuSaydonCompositionDocument::Parse_Text(
				CKoukuSaydonCompositionDocument::Serialize(scaled),
				roundTrip,
				status),
			status,
			"horizontal root scale round trip");
		Require(roundTrip == scaled, "horizontal root scale serialization changed authored sequence rows");
		RequireEditorStep(sequence.Save_Atomic(scaled, status), status, "save horizontal root scale");
		RequireEditorStep(sequence.Reload(status), status, "reload horizontal root scale");
		Require(
			std::all_of(
				sequence.Get_LastGood().Patterns.begin(),
				sequence.Get_LastGood().Patterns.end(),
				[&](const auto& row)
				{
					return row.strLoadError.empty() && row.fAnimationRootHorizontalScale == scale;
				}) &&
				ReadText(actionPath) == actionBytes,
			"horizontal root scale save/reload lost values or changed the Action owner");
	}

	auto invalidRootScale = CKoukuSaydonCompositionDocument::Serialize(sequence.Get_LastGood());

	Require(
		ReplaceOnce(invalidRootScale, "\"animationRootHorizontalScale\": 0.5", "\"animationRootHorizontalScale\": 1.5"),
		"could not stage out-of-range horizontal root scale");
	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Parse_Text(invalidRootScale, roundTrip, status),
		status,
		"isolate malformed horizontal root scale");
	Require(
		std::any_of(roundTrip.Patterns.begin(), roundTrip.Patterns.end(), Has_RejectedRootScale),
		"malformed horizontal root scale did not quarantine and preserve its Pattern");
	Require(WriteText(sequencePath, sequenceBytes), "could not restore root scale fixture");
	RequireEditorStep(sequence.Reload(status), status, "restore Sequence owner after root scale test");

	// Saving and resetting a Sequence must leave a fresh local request
	// available while MainApp waits for an old Server-owned run to stop.
	const auto sound = std::find_if(
		gateOne.PresentationOccurrences.begin(),
		gateOne.PresentationOccurrences.end(),
		[&](const auto& box)
		{
			return std::any_of(
				sequenceGood.PresentationResources.begin(),
				sequenceGood.PresentationResources.end(),
				[&](const auto& resource)
				{
					return resource.strResourceId == box.strResourceId &&
						   resource.eKind == KOUKU_SAYDON_PRESENTATION_KIND::SOUND;
				});
		});

	Require(sound != gateOne.PresentationOccurrences.end(), "Gate 1 entry has no saved Sound row");

	auto editedSound = *sound;
	editedSound.iStartMs += 137u;
	RequireEditorStep(
		sequenceWorkbench.Set_PresentationBox(gateOne.strPatternId, editedSound, status),
		status,
		"edit Sequence Sound start");
	RequireEditorStep(sequenceWorkbench.Save(status), status, "save Sequence Sound timing");

	const auto soundRevision = sequenceWorkbench.Get_Composition().iRevision;
	sequenceWorkbench.Request_PreviewReset();
	Require(
		sequenceWorkbench.Has_PendingPreviewReset() && !sequenceWorkbench.Has_PendingLocalPreviewRequest(),
		"Reset did not expose its stop edge or retained an obsolete local request");
	KOUKU_PREVIEW_TRANSPORT resetTransport;
	uint32_t resetMs = 0u;

	Require(
		sequenceWorkbench.Consume_PreviewTransportRequest(resetTransport, resetMs) &&
			resetTransport == KOUKU_PREVIEW_TRANSPORT::STOP && !sequenceWorkbench.Has_PendingPreviewReset(),
		"Sequence Reset was not a single consumable stop request");
	RequireEditorStep(
		sequenceWorkbench.Request_PatternPreview(gateOne.strPatternId, 0u, status),
		status,
		"local Play after Sound Save and Reset");
	Require(
		sequenceWorkbench.Has_PendingLocalPreviewRequest() && sequenceWorkbench.Has_PendingLocalPreviewRequest(),
		"waiting for Server stop consumed the pending Sequence request");
	KOUKU_SAYDON_COMPOSITION_PATTERN localSequence;
	uint32_t localClock = 999u;
	bool_t localPaused = true;
	string localTarget;

	Require(
		sequenceWorkbench.Consume_PatternPreviewRequest(localSequence, localClock, localPaused, localTarget) &&
			localClock == 0u && !localPaused && !sequenceWorkbench.Has_PendingLocalPreviewRequest() &&
			sequenceWorkbench.Get_PatternPreviewDocument().iRevision == soundRevision &&
			std::any_of(
				localSequence.PresentationOccurrences.begin(),
				localSequence.PresentationOccurrences.end(),
				[&](const auto& box)
				{
					return box.strOccurrenceId == editedSound.strOccurrenceId && box.iStartMs == editedSound.iStartMs;
				}),
		"local Sequence Play retained stale Sound timing or required Complete Play");
	Require(ReadText(actionPath) == actionBytes, "Sequence Sound save changed the Action document");
	Require(WriteText(sequencePath, sequenceBytes), "could not restore Sound timing fixture");
	RequireEditorStep(sequenceWorkbench.Reload(status), status, "restore Sequence after Sound timing test");

	auto duplicate = sequenceGood;

	for (auto& row : duplicate.Patterns)
	{
		if (row.strPatternId == legacyGateOne.front()->strPatternId)
		{
			row.bEnterCombatOnFinish = true;
		}
	}

	Require(
		WriteText(sequencePath, CKoukuSaydonCompositionDocument::Serialize(duplicate)),
		"could not stage duplicate entry");
	RequireEditorStep(sequenceWorkbench.Reload(status), status, "load duplicate entry fixture");
	Require(
		!sequenceWorkbench.Request_CompleteSequencePlay(status, "GATE1"),
		"ambiguous combat entries were silently selected");
	Require(WriteText(sequencePath, sequenceBytes), "could not restore entry source fixture");
	Require(
		!sequenceWorkbench.Is_Dirty() && ReadText(actionPath) == actionBytes,
		"Complete Play or its failure path changed the action source");

	auto wrongAction = actionGood;
	wrongAction.strCompositionId = sequenceGood.strCompositionId;
	Require(
		!action.Save_Atomic(wrongAction, status) && action.Get_LastGood() == actionGood && action.Is_Fresh() &&
			ReadText(actionPath) == actionBytes,
		"Sequence identity overwrote the Action source or invalidated a valid baseline");

	auto wrongSequence = sequenceGood;
	wrongSequence.strCompositionId = actionGood.strCompositionId;
	Require(
		!sequence.Save_Atomic(wrongSequence, status) && sequence.Get_LastGood() == sequenceGood &&
			sequence.Is_Fresh() && ReadText(sequencePath) == sequenceBytes,
		"Action identity overwrote the independent Sequence source");

	auto candidate = sequenceGood;
	candidate.Patterns.front().strDisplayName = "Native independent Sequence save";
	RequireEditorStep(sequence.Save_Atomic(candidate, status), status, "save independent Sequence");

	const auto saved = sequence.Get_LastGood();
	const auto savedBytes = ReadText(sequencePath);

	Require(
		saved.iRevision == sequenceGood.iRevision + 1u && ReadText(actionPath) == actionBytes,
		"Sequence Save changed the Action source or failed to advance only its own revision");

	const auto externalBytes = savedBytes + "\n";

	Require(WriteText(sequencePath, externalBytes), "could not stage Sequence CAS conflict");
	Require(
		!sequence.Save_Atomic(saved, status) && !sequence.Is_Fresh() && sequence.Get_LastGood() == saved &&
			ReadText(sequencePath) == externalBytes && ReadText(actionPath) == actionBytes,
		"Sequence CAS conflict did not preserve the external file and last-good state");
	RequireEditorStep(sequence.Reload(status), status, "reload Sequence after CAS conflict");
	Require(sequence.Get_LastGood() == saved, "Sequence CAS recovery changed the saved timeline");

	Require(WriteText(sequencePath, actionBytes), "could not stage wrong identity at Sequence path");
	Require(
		!sequence.Reload(status) && sequence.Get_LastGood() == saved && ReadText(sequencePath) == actionBytes &&
			ReadText(actionPath) == actionBytes,
		"Sequence Reload admitted Action identity or overwrote either source");
	Require(WriteText(actionPath, sequenceBytes), "could not stage wrong identity at Action path");
	Require(
		!action.Reload(status) && action.Get_LastGood() == actionGood && ReadText(actionPath) == sequenceBytes,
		"Action Reload admitted Sequence identity or replaced its last-good state");
	Require(
		WriteText(actionPath, actionBytes) && WriteText(sequencePath, sequenceBytes),
		"could not restore isolated scratch documents");
}

static bool Has_StageAnimation(const Client::KOUKU_SAYDON_COMPOSITION_STAGE& stage)
{
	return !stage.AnimationOccurrences.empty();
}

static bool Has_MultipleAnimatedStages(const Client::KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	return pattern.strLoadError.empty() && pattern.Stages.size() >= 2u &&
		   std::all_of(pattern.Stages.begin(), pattern.Stages.end(), Has_StageAnimation);
}

// 호출 위치 · VerifyKoukuEditorRoundtrip
// 검사 조건 중 fixture != source.Patterns.end()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyLegacyEditorMigration(const filesystem::path& sourcePath)
{
	using namespace Client;
	const string original = ReadText(sourcePath);
	KOUKU_SAYDON_COMPOSITION_DOCUMENT source;
	string status;

	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Parse_Text(original, source, status),
		status,
		"parse current composition for legacy fixture");

	const auto fixture = std::find_if(source.Patterns.begin(), source.Patterns.end(), Has_MultipleAnimatedStages);

	Require(fixture != source.Patterns.end(), "real multi-Stage fixture is missing");

	// v1에는 관문별 Mario/raid 계약이 없었다. migration 자체를 검사할 최소 animation 문서를
	// 격리해 현재 저작본의 Gate 3 전용 Result가 v1 기본 Gate 1 검증에 끼어들지 않게 한다.
	auto base = *fixture;
	base.strFolderId.clear();
	base.LogicOccurrences.clear();
	base.SummonOccurrences.clear();
	base.WorldOccurrences.clear();
	base.SceneProfileOccurrences.clear();
	base.PresentationOccurrences.clear();
	base.PatternOccurrences.clear();
	base.bEnterCombatOnFinish = false;
	source.Patterns = {base};
	source.Folders.clear();
	source.Bundles.clear();
	source.PlayAllPatternIds.clear();
	source.PatternFlows.clear();
	source.Logics.clear();
	source.Summons.clear();
	source.Worlds.clear();
	source.SceneProfiles.clear();
	source.PresentationResources.clear();

	const auto legacyOwner = base.strActorProfileId;
	auto mixed = base;
	mixed.strPatternId = "KOUKUSAYDON_G1_NATIVE_MIXED_LEGACY";
	mixed.strAuthoringStatus = "DRAFT";

	// 판단 1. 이전 형식의 단계를 실제 순서에 따라 구별되는 actionId로 준비한다. 마이그레이션 뒤 소유자와 단계가 기존 연출 연결을 잃지 않는지 본다.
	for (size_t index = 0u; index < mixed.Stages.size(); ++index)
	{
		mixed.Stages[index].strActionId = mixed.strPatternId + ".stage." + to_string(index + 1u);
		mixed.Stages[index].AnimationOccurrences.at(0u).strOccurrenceId =
			mixed.strPatternId + ".animation." + to_string(index + 1u);
	}

	mixed.Stages[0].AnimationOccurrences[0].strProfileId = legacyOwner == "MN_RPCT_05" ? "MN_RPCZ_00" : "MN_RPCT_05";
	source.Patterns.push_back(mixed);
	string serialized = CKoukuSaydonCompositionDocument::Serialize(source);

	Require(
		ReplaceOnce(serialized, "\"formatVersion\": 3", "\"formatVersion\": 1"),
		"could not form a legacy v1 document");
	istringstream lines(serialized);
	string line;
	string legacy;

	while (std::getline(lines, line))
	{
		if (line.find("\"actorProfileId\"") == string::npos)
		{
			legacy += line + "\n";
		}
	}

	Require(WriteText(sourcePath, legacy), "could not write legacy scratch fixture");
	CKoukuSaydonCompositionDocument document;

	RequireEditorStep(
		document.Reload_FromPath(sourcePath, status),
		status,
		"load legacy document with mixed-model quarantine");

	const auto candidate = document.Get_LastGood();

	Require(
		candidate.iFormatVersion == 3u && candidate.Patterns[0].strActorProfileId == legacyOwner &&
			!candidate.Patterns.back().strLoadError.empty() && !candidate.Patterns.back().strPreservedJson.empty(),
		"v1 migration lost deterministic owner or mixed-model raw quarantine");

	const string preserved = candidate.Patterns.back().strPreservedJson;

	RequireEditorStep(document.Save_Atomic(candidate, status), status, "save migrated v3 document with quarantine");
	CKoukuSaydonCompositionDocument reopened;

	RequireEditorStep(reopened.Reload_FromPath(sourcePath, status), status, "reopen migrated v3 document");
	Require(
		reopened.Get_LastGood().iFormatVersion == 3u &&
			reopened.Get_LastGood().Patterns.back().strPreservedJson == preserved &&
			ReadText(sourcePath).find("\"formatVersion\": 3") != string::npos,
		"v3 Save/Reload lost the quarantined legacy source JSON");
	Require(WriteText(sourcePath, original), "could not restore scratch source for editor test");
}

// 호출 위치 · VerifyKoukuEditorRoundtrip
// 검사 조건 중 parsed == candidate가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyKoukuGateBundleStorage(const filesystem::path& sourcePath)
{
	using namespace Client;
	const auto original = ReadText(sourcePath);
	string status;
	CKoukuSaydonCompositionDocument owner;

	RequireEditorStep(owner.Reload_FromPath(sourcePath, status), status, "load hierarchy scratch source");

	auto candidate = owner.Get_LastGood();
	KOUKU_SAYDON_COMPOSITION_FOLDER folder;
	folder.strFolderId = "koukusaydon.folder." + to_string(candidate.iNextFolderOrdinal++);
	folder.strGateId = "GATE2";
	folder.strDisplayName = "Native Gate 2 folder";
	candidate.Folders.push_back(folder);

	auto siblingFolder = folder;
	siblingFolder.strFolderId = "koukusaydon.folder." + to_string(candidate.iNextFolderOrdinal++);
	siblingFolder.strDisplayName = "Native second Gate 2 folder";
	candidate.Folders.push_back(siblingFolder);

	auto foreignFolder = folder;
	foreignFolder.strFolderId = "koukusaydon.folder." + to_string(candidate.iNextFolderOrdinal++);
	foreignFolder.strGateId = "GATE1";
	foreignFolder.strDisplayName = "Native other Gate folder";
	candidate.Folders.push_back(foreignFolder);
	KOUKU_SAYDON_COMPOSITION_BUNDLE bundle;
	bundle.strBundleId = "koukusaydon.bundle." + to_string(candidate.iNextBundleOrdinal++);
	bundle.strGateId = folder.strGateId;
	bundle.strFolderId = folder.strFolderId;
	bundle.strDisplayName = "Native parallel bundle";

	auto emptyBundle = bundle;
	emptyBundle.strBundleId = "koukusaydon.bundle." + to_string(candidate.iNextBundleOrdinal++);
	emptyBundle.strFolderId = siblingFolder.strFolderId;
	emptyBundle.strDisplayName = "Native empty bundle";
	candidate.Bundles.push_back(emptyBundle);
	KOUKU_SAYDON_ACTION_REFERENCE_SET references;

	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Load_ImmutableActionReferences(references, status),
		status,
		"load hierarchy references");
	candidate.Bundles.push_back(bundle);
	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Validate(candidate, references, status),
		status,
		"validate empty DRAFT folder and bundle");

	for (const auto* actor : {"MN_RPCZ_00", "MN_RPCT_06"})
	{
		KOUKU_SAYDON_COMPOSITION_PATTERN pattern;
		pattern.strPatternId = "KOUKUSAYDON_G1_PATTERN_" + to_string(candidate.iNextPatternOrdinal++);
		pattern.strDisplayName = string("Native child ") + actor;
		pattern.strAuthoringStatus = "DRAFT";
		pattern.strCategory = "NORMAL";
		pattern.strActorProfileId = actor;
		pattern.strGateId = "GATE2";
		pattern.strTargetBossPlacementId =
			CKoukuSaydonCompositionDocument::Resolve_DefaultPlacementId(pattern.strGateId, actor);
		auto& target = candidate.Bundles.back();
		target.Members.push_back(
			{target.strBundleId + ".member." + to_string(target.iNextMemberOrdinal++), pattern.strPatternId, 0u});
		candidate.Patterns.push_back(pattern);
	}

	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Validate(candidate, references, status),
		status,
		"validate distinct Gate 2 targets");
	KOUKU_SAYDON_COMPOSITION_DOCUMENT parsed;

	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Parse_Text(
			CKoukuSaydonCompositionDocument::Serialize(candidate),
			parsed,
			status),
		status,
		"roundtrip Gate 2 hierarchy");
	Require(parsed == candidate, "hierarchy roundtrip changed IDs, targets, references or counters");
	RequireEditorStep(owner.Save_Atomic(candidate, status), status, "save Gate 2 hierarchy");

	const auto saved = owner.Get_LastGood();
	CKoukuSaydonCompositionDocument reopened;

	RequireEditorStep(reopened.Reload_FromPath(sourcePath, status), status, "reload saved Gate 2 hierarchy");
	Require(reopened.Get_LastGood() == saved, "saved Gate 2 hierarchy failed exact reload");

	auto invalid = saved;
	auto duplicateTarget = invalid.Patterns[invalid.Patterns.size() - 2u];
	duplicateTarget.strPatternId = "KOUKUSAYDON_G1_PATTERN_" + to_string(invalid.iNextPatternOrdinal++);
	invalid.Patterns.push_back(duplicateTarget);
	invalid.Bundles.back().Members.back().strPatternId = duplicateTarget.strPatternId;
	Require(
		!CKoukuSaydonCompositionDocument::Validate(invalid, references, status),
		"distinct Patterns targeting one boss were admitted to a bundle");

	const auto savedBytes = ReadText(sourcePath);

	Require(
		!reopened.Save_Atomic(invalid, status) && reopened.Get_LastGood() == saved &&
			ReadText(sourcePath) == savedBytes,
		"invalid duplicate target changed saved hierarchy or admitted state");

	CKoukuCompositionWorkbench workbenchHost;
	auto& workbench = workbenchHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

	RequireEditorStep(workbench.Reload(status), status, "load hierarchy for native Pattern creation");
	workbench.Select_WorkbenchBoss(COMPOSITION_WORKBENCH_BOSS::KOUKU_SAYDON_GATE2);
	RequireEditorStep(
		workbench.Select_ActorProfile("MN_RPCT_06", status),
		status,
		"select Gate 2 Kouku for direct Parent creation");
	RequireEditorStep(
		workbench.Set_PatternCreationDestination(folder.strFolderId, {}, status),
		status,
		"select a Parent with Bundle None");

	const auto beforeCreation = workbench.Get_Composition();
	const auto generationBeforeDestination = workbench.Get_DraftGeneration();

	// 판단 1. 존재하지 않는 폴더와 다른 소유자의 폴더 등을 각각 생성 목적지로 지정해 잘못된 관문·번들 아래에 새 패턴이 생기지 않는지 본다.
	for (const auto& rejectedDestination : vector<pair<string, string>>{
			 {"koukusaydon.folder.999999", {}},
			 {foreignFolder.strFolderId, {}},
			 {folder.strFolderId, emptyBundle.strBundleId},
			 {{}, bundle.strBundleId},
			 {folder.strFolderId, "koukusaydon.bundle.999999"}})
	{
		Require(
			!workbench.Set_PatternCreationDestination(rejectedDestination.first, rejectedDestination.second, status) &&
				!status.empty() && workbench.Get_Composition() == beforeCreation && !workbench.Is_Dirty() &&
				workbench.Get_DraftGeneration() == generationBeforeDestination && ReadText(sourcePath) == savedBytes,
			"invalid Parent or mismatched Bundle changed the document or saved source");
	}

	string directPatternId;

	RequireEditorStep(
		workbench.Create_Pattern("Native direct Parent child", "NORMAL", directPatternId, status),
		status,
		"create a Pattern under the retained Parent without a Bundle");

	const auto& directPattern = EditorPattern(workbench, directPatternId);

	Require(
		directPattern.strGateId == "GATE2" && directPattern.strActorProfileId == "MN_RPCT_06" &&
			directPattern.strFolderId == folder.strFolderId && directPattern.Stages.empty() &&
			workbench.Get_Composition().Folders == beforeCreation.Folders &&
			workbench.Get_Composition().Bundles == beforeCreation.Bundles &&
			workbench.Get_Composition().iNextBundleOrdinal == beforeCreation.iNextBundleOrdinal,
		"Bundle None lost its Parent after rejection or created an unwanted Bundle/member");

	for (const auto& previous : beforeCreation.Patterns)
	{
		Require(
			EditorPattern(workbench, previous.strPatternId) == previous,
			"direct Parent creation changed an existing Gate or Bundle Pattern");
	}

	RequireEditorRoundtrip(workbench);
	Require(
		EditorPattern(workbench, directPatternId).strFolderId == folder.strFolderId,
		"Save/Reload lost direct Parent placement");
	CKoukuSaydonCompositionDocument directOwner;

	RequireEditorStep(
		directOwner.Reload_FromPath(sourcePath, status),
		status,
		"load saved direct Parent placement for invalid-reference checks");

	const auto directSaved = directOwner.Get_LastGood();
	const auto directSavedBytes = ReadText(sourcePath);

	for (const auto& rejectedParent : {string("koukusaydon.folder.999999"), foreignFolder.strFolderId})
	{
		auto invalidParent = directSaved;
		invalidParent.Patterns.back().strFolderId = rejectedParent;
		Require(
			!CKoukuSaydonCompositionDocument::Validate(invalidParent, references, status),
			"missing or cross-Gate direct Parent was admitted by document validation");
		KOUKU_SAYDON_COMPOSITION_DOCUMENT isolated;

		RequireEditorStep(
			CKoukuSaydonCompositionDocument::Parse_Text(
				CKoukuSaydonCompositionDocument::Serialize(invalidParent),
				isolated,
				status),
			status,
			"parse an invalid direct Parent while retaining the other hierarchy rows");
		Require(
			isolated.Patterns.back().strPatternId == directPatternId &&
				!isolated.Patterns.back().strLoadError.empty() &&
				isolated.Patterns.back().strPreservedJson.find(rejectedParent) != string::npos &&
				isolated.Folders == directSaved.Folders && isolated.Bundles == directSaved.Bundles,
			"invalid direct Parent lost its raw Pattern or damaged valid hierarchy rows");
		Require(
			!directOwner.Save_Atomic(invalidParent, status) && directOwner.Get_LastGood() == directSaved &&
				ReadText(sourcePath) == directSavedBytes,
			"invalid direct Parent overwrote the saved hierarchy or admitted state");
	}

	RequireEditorStep(
		workbench.Set_PatternCreationDestination({}, {}, status),
		status,
		"select legacy Gate-root creation with Parent and Bundle None");
	string gatePatternId;

	RequireEditorStep(
		workbench.Create_Pattern("Native Gate-root child", "NORMAL", gatePatternId, status),
		status,
		"create a compatible Gate-root Pattern");
	Require(
		EditorPattern(workbench, gatePatternId).strFolderId.empty() &&
			EditorPattern(workbench, gatePatternId).strGateId == "GATE2" &&
			workbench.Get_Composition().Bundles == beforeCreation.Bundles,
		"Gate-root creation retained a previous Parent or created a Bundle member");
	RequireEditorRoundtrip(workbench);

	const auto beforeBundleCreation = workbench.Get_Composition();

	RequireEditorStep(
		workbench.Set_PatternCreationDestination(siblingFolder.strFolderId, emptyBundle.strBundleId, status),
		status,
		"select a Bundle under its matching Parent");
	string bundlePatternId;

	RequireEditorStep(
		workbench.Create_Pattern("Native bundled child", "NORMAL", bundlePatternId, status),
		status,
		"create a Bundle member through the destination API");
	Require(
		EditorPattern(workbench, bundlePatternId).strFolderId.empty(),
		"Bundle member also acquired direct Parent ownership");

	for (const auto& previous : beforeBundleCreation.Bundles)
	{
		auto expectedBundle = previous;

		if (previous.strBundleId == emptyBundle.strBundleId)
		{
			expectedBundle.Members.push_back(
				{expectedBundle.strBundleId + ".member." + to_string(expectedBundle.iNextMemberOrdinal++),
				 bundlePatternId,
				 0u});
		}

		const auto& bundles = workbench.Get_Composition().Bundles;
		const auto actual =
			ranges::find(bundles, previous.strBundleId, &Client::KOUKU_SAYDON_COMPOSITION_BUNDLE::strBundleId);

		Require(
			actual != bundles.end() && *actual == expectedBundle,
			"Bundle creation changed another Bundle or lost its exact member identity");
	}

	RequireEditorRoundtrip(workbench);
	RequireEditorStep(
		workbench.Append_ActionAsStages(bundlePatternId, "MN_RPCT_06", 4221801u, status),
		status,
		"give the existing reparent target real Stage and animation content");
	RequireEditorRoundtrip(workbench);

	for (const auto& destination : {folder.strFolderId, string{}})
	{
		auto expectedReparent = workbench.Get_Composition();
		const auto target = ranges::find(
			expectedReparent.Patterns,
			bundlePatternId,
			&Client::KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);

		Require(
			target != expectedReparent.Patterns.end() && !target->Stages.empty() &&
				!target->Stages.front().AnimationOccurrences.empty(),
			"reparent fixture lost authored clips");
		target->strFolderId = destination;
		RequireEditorStep(
			workbench.Set_PatternFolder(bundlePatternId, destination, status),
			status,
			destination.empty() ? "move an existing Pattern to Gate root"
								: "move an existing Pattern to another Parent");
		Require(
			workbench.Get_Composition() == expectedReparent,
			"Pattern reparent changed Stage/action/clip content, Bundle references or unrelated metadata");
		RequireEditorRoundtrip(workbench);
		Require(
			EditorPattern(workbench, bundlePatternId).strFolderId == destination,
			"Save/Reload lost the existing Pattern's selected Parent");
	}

	const auto reparentSaved = workbench.Get_Composition();
	const auto reparentGeneration = workbench.Get_DraftGeneration();
	const auto reparentBytes = ReadText(sourcePath);

	for (const auto& rejectedParent : {string("koukusaydon.folder.999999"), foreignFolder.strFolderId})
	{
		Require(
			!workbench.Set_PatternFolder(bundlePatternId, rejectedParent, status) && !status.empty() &&
				workbench.Get_Composition() == reparentSaved && !workbench.Is_Dirty() &&
				workbench.Get_DraftGeneration() == reparentGeneration && ReadText(sourcePath) == reparentBytes,
			"invalid existing-Pattern Parent changed saved content or dirty state");
	}

	Require(
		!workbench.Set_PatternFolder("MISSING_PATTERN", folder.strFolderId, status) &&
			workbench.Get_Composition() == reparentSaved && !workbench.Is_Dirty() &&
			workbench.Get_DraftGeneration() == reparentGeneration && ReadText(sourcePath) == reparentBytes,
		"reparenting a missing Pattern changed the admitted document");
	Require(WriteText(sourcePath, original), "could not restore hierarchy scratch fixture");
}

// 호출 위치 · VerifyKoukuPresentationDocument (firstColliderId에 firstContactCircle.strOccurrenceId 전달)
// 검사 조건 중 firstTarget != secondTarget가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyKoukuObjectContactAuthoring(
	Client::CKoukuSaydonActionWorkbench& workbench,
	const filesystem::path& sourcePath,
	const string& patternId,
	const string& firstColliderId,
	const string& secondColliderId)
{
	using namespace Client;
	RequireEditorRoundtrip(workbench);

	const auto beforeContact = workbench.Get_Composition();
	const auto originalPattern = EditorPattern(workbench, patternId);
	string status, worldId, firstTarget, secondTarget;

	RequireEditorStep(
		workbench.Create_World("Native contact cards", "world.object.instance.kouku.card", worldId, status),
		status,
		"create a saved card definition for contact targets");
	RequireEditorStep(
		workbench.Append_WorldBox(patternId, worldId, 0u, 1000u, firstTarget, status),
		status,
		"place the first contact card");
	RequireEditorStep(
		workbench.Append_WorldBox(patternId, worldId, 0u, 1000u, secondTarget, status),
		status,
		"place the same saved card again with an independent occurrence identity");
	Require(firstTarget != secondTarget, "contact cards reused one WORLD occurrence identity");

	const auto createLogic = [&](KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION values)
	{
		string id;

		RequireEditorStep(
			workbench.Create_Logic(values.strDisplayName, values.strLogicType, id, status),
			status,
			"create contact authoring Logic");
		RequireEditorStep(
			workbench.Set_LogicDefinitionValues(id, values, status),
			status,
			"apply typed contact authoring values");
		return id;
	};
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION signal;
	signal.strDisplayName = "Native external completion";
	signal.strLogicType = "DURATION";
	signal.strJudgementKind = "EXTERNAL_SIGNAL";
	signal.Judgement.bEndsPatternOnSuccess = true;

	const auto signalId = createLogic(signal);
	string signalWindowId;

	RequireEditorStep(
		workbench.Append_LogicBox(patternId, signalId, 0u, 1000u, signalWindowId, status),
		status,
		"place an externally completed Logic window");
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION contact;
	contact.strDisplayName = "Native shared card contact";
	contact.strLogicType = "TRIGGER";
	contact.strTriggerKind = "OBJECT_CONTACT";
	contact.BossMovement.TargetWorldOccurrenceIds = {firstTarget, secondTarget};
	contact.Attachment.fTargetRadiusM = 1.25;
	contact.Contact.strContactGroupId = "native.contact.cards";
	contact.Contact.iContactPriority = 10u;

	const auto contactId = createLogic(contact);
	const auto findCollider = [&](const string& id)
	{
		const auto& rows = EditorPattern(workbench, patternId).PresentationOccurrences;
		const auto found =
			ranges::find(rows, id, &Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE::strOccurrenceId);

		Require(found != rows.end(), "contact Collider was lost");
		return *found;
	};
	const auto findWindow = [&](const string& id)
	{
		const auto& rows = EditorPattern(workbench, patternId).LogicOccurrences;
		const auto found = ranges::find(rows, id, &Client::KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE::strOccurrenceId);

		Require(found != rows.end(), "contact Logic window was lost");
		return *found;
	};

	RequireEditorStep(
		workbench.Connect_ColliderLogic(patternId, findCollider(firstColliderId), contactId, status),
		status,
		"connect the first Collider to OBJECT_CONTACT");

	const auto contactWindowId = findCollider(firstColliderId).Anchor.strLogicOccurrenceId;
	const auto windowOrdinal = EditorPattern(workbench, patternId).iNextLogicOccurrenceOrdinal;
	auto secondCollider = findCollider(secondColliderId);
	secondCollider.iStartMs = 100u;
	secondCollider.iDurationMs = 400u;
	secondCollider.Anchor.strLogicOccurrenceId = contactWindowId; // Explicit Shared selection owns this clock.
	RequireEditorStep(
		workbench.Connect_ColliderLogic(patternId, secondCollider, contactId, status),
		status,
		"reuse the contact window for a second Collider");
	Require(
		findCollider(secondColliderId).Anchor.strLogicOccurrenceId == contactWindowId &&
			findCollider(secondColliderId).iStartMs == 0u && findCollider(secondColliderId).iDurationMs == 1000u &&
			EditorPattern(workbench, patternId).iNextLogicOccurrenceOrdinal == windowOrdinal,
		"shared contact connection duplicated its window or overwrote the shared clock");
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION motions;
	motions.strDisplayName = "Native flip contacted card";
	motions.strLogicType = "RESULT";
	motions.strOutcomeKind = "PLAY_CONTACT_WORLD_OBJECT_MOTION";
	motions.Contact.ContactMotions = {
		{firstTarget, "world.object.instance.kouku.card_flip"},
		{secondTarget, "world.object.instance.kouku.card_flip"}};

	const auto motionsId = createLogic(motions);
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION complete;
	complete.strDisplayName = "Native complete on first card";
	complete.strLogicType = "RESULT";
	complete.strOutcomeKind = "COMPLETE_LOGIC_WINDOW";
	complete.BossMovement.strTargetLogicOccurrenceId = signalWindowId;
	complete.Contact.strContactTargetWorldOccurrenceId = firstTarget;

	const auto completeId = createLogic(complete);

	RequireEditorStep(
		workbench.Set_LogicBoxOutcomes(
			patternId,
			contactWindowId,
			KOUKU_SAYDON_OUTCOME_SLOT::SUCCESS,
			{motionsId, completeId},
			status),
		status,
		"wire target-specific Motion and external completion Results");

	auto firstCollider = findCollider(firstColliderId);
	firstCollider.iStartMs = 100u;
	firstCollider.iDurationMs = 800u;
	RequireEditorStep(
		workbench.Set_PresentationBox(patternId, firstCollider, status),
		status,
		"retime contact through a linked Collider");
	Require(
		findWindow(contactWindowId).iStartMs == 100u && findWindow(contactWindowId).iDurationMs == 800u &&
			findCollider(secondColliderId).iStartMs == 100u && findCollider(secondColliderId).iDurationMs == 800u,
		"Collider timing edit did not update the shared window and second Collider");
	RequireEditorStep(
		workbench.Set_LogicBoxWindow(patternId, contactWindowId, 200u, 600u, status),
		status,
		"retime both Colliders through the contact window");

	for (const auto& id : {firstColliderId, secondColliderId})
	{
		Require(
			findCollider(id).iStartMs == 200u && findCollider(id).iDurationMs == 600u &&
				findCollider(id).Anchor.strLogicOccurrenceId == contactWindowId,
			"shared window edit lost a Collider link or left stale timing");
	}

	Require(
		findWindow(contactWindowId).OnSuccessLogicIds == vector<string>{motionsId, completeId} &&
			findWindow(signalWindowId).iStartMs == 0u && findWindow(signalWindowId).iDurationMs == 1000u,
		"contact retiming rewired its Results or changed the externally completed window");

	auto boneCollider = findCollider(firstColliderId);
	boneCollider.Anchor.strAnchorKind = "BOSS";
	boneCollider.Anchor.strWorldId.clear();
	boneCollider.Anchor.strBoneTarget = "WEAPON";
	boneCollider.Anchor.strBone = "b_rpct_03";
	boneCollider.Anchor.bFollowBoss = true;
	RequireEditorStep(
		workbench.Set_PresentationBox(patternId, boneCollider, status),
		status,
		"anchor a contact Collider to an explicit weapon Bone");
	RequireEditorRoundtrip(workbench);
	Require(
		findCollider(firstColliderId) == boneCollider,
		"Save/Reload lost the weapon Bone or modified its linked Collider window");

	const auto requireRejectedEdit = [&](const auto& edit, const char* const message)
	{
		const auto saved = workbench.Get_Composition();
		const auto generation = workbench.Get_DraftGeneration();
		const auto bytes = ReadText(sourcePath);

		Require(
			!edit() && !status.empty() && workbench.Get_Composition() == saved && !workbench.Is_Dirty() &&
				workbench.Get_DraftGeneration() == generation && ReadText(sourcePath) == bytes,
			message);
	};

	// 판단 1. 알 수 없는 본·월드 기준·비어 있는 본·추적이 아닌 부착을 각각 시험한다. 뼈를 따라야 하는 충돌 상자의 계약이 어느 경우에도 느슨해지지 않아야 한다.
	for (const auto invalidKind : {"UNKNOWN", "WORLD", "EMPTY_BONE", "NOT_FOLLOWING"})
	{
		auto invalidBone = boneCollider;

		if (string(invalidKind) == "UNKNOWN")
		{
			invalidBone.Anchor.strBoneTarget = "UNKNOWN";
		}
		else if (string(invalidKind) == "WORLD")
		{
			invalidBone.Anchor.strAnchorKind = "WORLD";
		}
		else if (string(invalidKind) == "EMPTY_BONE")
		{
			invalidBone.Anchor.strBone.clear();
		}
		else
		{
			invalidBone.Anchor.bFollowBoss = false;
		}

		requireRejectedEdit(
			[&]()
			{
				return workbench.Set_PresentationBox(patternId, invalidBone, status);
			},
			"invalid weapon Bone anchor changed the saved Collider or shared Logic");
	}

	auto invalidContact = contact;
	invalidContact.BossMovement.TargetWorldOccurrenceIds = {firstTarget, firstTarget};
	requireRejectedEdit(
		[&]()
		{
			return workbench.Set_LogicDefinitionValues(contactId, invalidContact, status);
		},
		"duplicate contact target partially replaced the saved definition");
	invalidContact.BossMovement.TargetWorldOccurrenceIds = {firstTarget, patternId + ".world.999999"};
	requireRejectedEdit(
		[&]()
		{
			return workbench.Set_LogicDefinitionValues(contactId, invalidContact, status);
		},
		"missing contact target changed the existing card mapping");

	auto invalidMotions = motions;
	invalidMotions.Contact.ContactMotions.pop_back();
	requireRejectedEdit(
		[&]()
		{
			return workbench.Set_LogicDefinitionValues(motionsId, invalidMotions, status);
		},
		"incomplete per-target Motion map was accepted by a shared contact window");
	invalidMotions.Contact.ContactMotions = {motions.Contact.ContactMotions[0], motions.Contact.ContactMotions[0]};
	requireRejectedEdit(
		[&]()
		{
			return workbench.Set_LogicDefinitionValues(motionsId, invalidMotions, status);
		},
		"duplicate Motion target overwrote the saved contact map");

	auto invalidComplete = complete;
	invalidComplete.BossMovement.strTargetLogicOccurrenceId = contactWindowId;
	requireRejectedEdit(
		[&]()
		{
			return workbench.Set_LogicDefinitionValues(completeId, invalidComplete, status);
		},
		"external completion was allowed to target its contact Trigger window");
	invalidComplete = complete;
	invalidComplete.Contact.strContactTargetWorldOccurrenceId = patternId + ".world.999999";
	requireRejectedEdit(
		[&]()
		{
			return workbench.Set_LogicDefinitionValues(completeId, invalidComplete, status);
		},
		"external completion accepted an unrelated contact-target filter");

	for (const auto& previous : originalPattern.LogicOccurrences)
	{
		Require(
			findWindow(previous.strOccurrenceId) == previous,
			"contact authoring changed an existing ENTER_AREA or Duration window");
	}

	for (const auto& previous : originalPattern.PresentationOccurrences)
	{
		if (previous.strOccurrenceId != firstColliderId && previous.strOccurrenceId != secondColliderId)
		{
			Require(
				findCollider(previous.strOccurrenceId) == previous,
				"contact authoring changed an existing damage Collider or presentation");
		}
	}

	for (const auto& previous : beforeContact.Logics)
	{
		const auto& logics = workbench.Get_Composition().Logics;
		const auto found =
			ranges::find(logics, previous.strLogicId, &Client::KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION::strLogicId);

		Require(
			found != logics.end() && *found == previous,
			"contact authoring rewrote a shared ENTER_AREA damage Result or other Logic");
	}
}

static bool Has_OneSecondOpeningStage(const Client::KOUKU_SAYDON_COMPOSITION_PATTERN& row)
{
	return row.strLoadError.empty() && !row.Stages.empty() && row.Stages.front().iDurationMs >= 1000u;
}

// 호출 위치 · VerifyKoukuEditorRoundtrip
// 검사 조건 중 parsed == source가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyKoukuPresentationDocument(const filesystem::path& sourcePath)
{
	using namespace Client;
	KOUKU_SAYDON_COMPOSITION_DOCUMENT source;
	string status;

	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Parse_Text(ReadText(sourcePath), source, status),
		status,
		"parse presentation source");

	auto pattern = std::find_if(source.Patterns.begin(), source.Patterns.end(), Has_OneSecondOpeningStage);

	Require(
		pattern != source.Patterns.end() && !source.Worlds.empty(),
		"presentation test needs an authored Pattern and World");

	const auto patternId = pattern->strPatternId;
	pattern->strAuthoringStatus = "DRAFT";
	pattern->bResetBossToSpawn = true;
	pattern->PresentationOccurrences.clear();
	source.Worlds.front().strAnchorKind = "BOSS_SPAWN";
	source.Worlds.front().AnchorPosition = {-0.319, 1.9, 737.531};
	source.Worlds.front().PositionOffset = {0.0, 0.58, 0.0};
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION area;
	area.strLogicId = "koukusaydon.g1.logic." + to_string(source.iNextLogicOrdinal++);
	area.strDisplayName = "Native Area Overlap";
	area.strLogicType = "DURATION";
	area.strJudgementKind = "AREA_OVERLAP";
	area.Judgement.strInsideOutcome = "FAIL";
	source.Logics.push_back(area);
	KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE window;
	window.strOccurrenceId = patternId + ".logic." + to_string(pattern->iNextLogicOccurrenceOrdinal++);
	window.strLogicId = area.strLogicId;
	window.iDurationMs = 1000u;
	pattern->LogicOccurrences.push_back(window);

	// 판단 1. 네 개의 연출 리소스를 서로 구별되는 ID로 구성한다. 저장 후 한 리소스의 참조가 다른 행의 참조로 바뀌는 경우를 식별할 수 있다.
	for (size_t i = 0u; i < 4u; ++i)
	{
		KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE resource;
		resource.strResourceId = "koukusaydon.g1.presentation." + to_string(source.iNextPresentationResourceOrdinal++);
		resource.strDisplayName = "Native presentation " + to_string(i);
		resource.eKind = static_cast<KOUKU_SAYDON_PRESENTATION_KIND>(i);
		resource.strAssetId = i == 0u   ? "boss.kouku.disarm"
							  : i == 1u ? "Sound/native/test.wav"
							  : i == 2u ? "native.camera.shot"
										: "";

		if (i == 3u)
		{
			resource.Collider.strColliderKind = "ROULETTE_CARD_REGION";
			resource.Collider.strShape = "SECTOR";
			resource.Collider.fHalfAngleDegrees = 22.5;
		}

		source.PresentationResources.push_back(resource);
		KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE box;
		box.strOccurrenceId = patternId + ".presentation." + to_string(pattern->iNextPresentationOccurrenceOrdinal++);
		box.strResourceId = resource.strResourceId;
		box.iDurationMs = 1000u;
		box.Transform.PositionOffset = {1.0, 0.5, -2.0};
		box.Transform.RotationDegrees = {10.0, 22.5, 30.0};
		box.Transform.Scale = {1.5, 2.0, 1.5};
		box.Effect.iFadeInMs = 100u;
		box.Effect.iFadeOutMs = 200u;
		box.Effect.fDissolveStart = 0.25;
		box.Effect.fDissolveEnd = 0.75;

		if (i == 3u)
		{
			box.Card.strRegionId = "native.roulette.spade.black";
			box.Card.strCardSymbol = "SPADE";
			box.Card.strCardColor = "BLACK";
			box.Anchor.strAnchorKind = "WORLD";
			box.Anchor.strWorldId = source.Worlds.front().strWorldId;
			box.Anchor.strLogicOccurrenceId = window.strOccurrenceId;
		}

		pattern->PresentationOccurrences.push_back(box);
	}

	KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE circle;
	circle.strResourceId = "koukusaydon.g1.presentation." + to_string(source.iNextPresentationResourceOrdinal++);
	circle.strDisplayName = "Native Circle";
	circle.eKind = KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER;
	circle.Collider.strShape = "CIRCLE";
	circle.Collider.fRadiusM = 4.25;
	source.PresentationResources.push_back(circle);
	KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE circleBox;
	circleBox.strOccurrenceId = patternId + ".presentation." + to_string(pattern->iNextPresentationOccurrenceOrdinal++);
	circleBox.strResourceId = circle.strResourceId;
	circleBox.iDurationMs = 1000u;
	circleBox.bDebugRender = false;
	pattern->PresentationOccurrences.push_back(circleBox);

	auto secondCircle = circleBox;
	secondCircle.strOccurrenceId =
		patternId + ".presentation." + to_string(pattern->iNextPresentationOccurrenceOrdinal++);
	pattern->PresentationOccurrences.push_back(secondCircle);

	auto firstContactCircle = circleBox;
	firstContactCircle.strOccurrenceId =
		patternId + ".presentation." + to_string(pattern->iNextPresentationOccurrenceOrdinal++);
	pattern->PresentationOccurrences.push_back(firstContactCircle);

	auto secondContactCircle = circleBox;
	secondContactCircle.strOccurrenceId =
		patternId + ".presentation." + to_string(pattern->iNextPresentationOccurrenceOrdinal++);
	pattern->PresentationOccurrences.push_back(secondContactCircle);
	KOUKU_SAYDON_COMPOSITION_DOCUMENT parsed;

	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Parse_Text(CKoukuSaydonCompositionDocument::Serialize(source), parsed, status),
		status,
		"roundtrip presentation resources and windows");
	Require(
		parsed == source,
		"presentation roundtrip changed transforms, fades, card/World/Logic identities or spawn reset");

	auto damaged = source;
	auto& damagedPattern =
		*ranges::find(damaged.Patterns, patternId, &Client::KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);

	damagedPattern.PresentationOccurrences.front().Effect.iFadeInMs = 900u;
	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Parse_Text(
			CKoukuSaydonCompositionDocument::Serialize(damaged),
			parsed,
			status),
		status,
		"isolate malformed presentation window");

	const auto isolated =
		ranges::find(parsed.Patterns, patternId, &Client::KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);

	Require(
		isolated != parsed.Patterns.end() && !isolated->strLoadError.empty() && !isolated->strPreservedJson.empty(),
		"invalid fade sum did not preserve the broken Pattern JSON");
	damaged = source;
	damaged.PresentationResources.back().strAssetId = "Sound/../outside.wav";

	const auto lastGood = parsed;

	Require(
		!CKoukuSaydonCompositionDocument::Parse_Text(
			CKoukuSaydonCompositionDocument::Serialize(damaged),
			parsed,
			status) &&
			parsed == lastGood,
		"invalid presentation resource partially replaced the last-good document");
	Require(
		Kouku_IsOutcomeSlotAllowed("ROULETTE_CARD_MATCH", KOUKU_SAYDON_OUTCOME_SLOT::TIMEOUT) &&
			Kouku_IsOutcomeSlotAllowed("AREA_OVERLAP", KOUKU_SAYDON_OUTCOME_SLOT::FAIL) &&
			!Kouku_IsOutcomeSlotAllowed("ENTER_AREA", KOUKU_SAYDON_OUTCOME_SLOT::FAIL),
		"roulette/area result slots differ from their Server judgement contracts");

	const auto originalBytes = ReadText(sourcePath);

	Require(
		WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(source)),
		"could not stage Circle editor scratch source");
	CKoukuCompositionWorkbench workbenchHost;
	auto& workbench = workbenchHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

	RequireEditorStep(workbench.Reload(status), status, "reload Circle Trigger fixture");
	RequireEditorStep(
		workbench.Set_ColliderTriggerDamage(patternId, circleBox, 15u, status),
		status,
		"create Trigger damage atomically");

	const auto findBox = [&](const string& id)
	{
		const auto& document = workbench.Get_Composition();
		const auto owner =
			ranges::find(document.Patterns, patternId, &Client::KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);
		const auto box = ranges::find(
			owner->PresentationOccurrences,
			id,
			&Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE::strOccurrenceId);

		return *box;
	};
	const auto findWindow = [&](const string& id)
	{
		const auto& document = workbench.Get_Composition();
		const auto owner =
			ranges::find(document.Patterns, patternId, &Client::KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);
		const auto window = ranges::find(
			owner->LogicOccurrences,
			id,
			&Client::KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE::strOccurrenceId);

		Require(window != owner->LogicOccurrences.end(), "Collider Trigger has no real Logic window");
		return *window;
	};
	const auto first = findBox(circleBox.strOccurrenceId);
	const auto firstWindow = findWindow(first.Anchor.strLogicOccurrenceId);
	const auto& damageLogics = workbench.Get_Composition().Logics;
	const auto damageTrigger = ranges::find(
		damageLogics,
		firstWindow.strLogicId,
		&Client::KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION::strLogicId);

	Require(
		damageTrigger != damageLogics.end() && damageTrigger->BossMovement.fBossChargeDistanceM == 0.0,
		"automatic Collider damage inherited another Pattern's boss charge");
	Require(
		!first.bDebugRender && firstWindow.OnSuccessLogicIds.size() == 1u,
		"Circle debug flag or Trigger damage Result was lost");

	const auto firstDamage = firstWindow.OnSuccessLogicIds.front();
	const auto ordinal = workbench.Get_Composition().iNextLogicOrdinal;

	RequireEditorStep(
		workbench.Set_ColliderTriggerDamage(patternId, first, 15u, status),
		status,
		"reuse existing Trigger damage");
	Require(
		workbench.Get_Composition().iNextLogicOrdinal == ordinal &&
			findBox(first.strOccurrenceId).Anchor.strLogicOccurrenceId == first.Anchor.strLogicOccurrenceId,
		"repeated Trigger Apply created duplicate Logic or Result");
	RequireEditorStep(
		workbench.Set_ColliderTriggerDamage(patternId, secondCircle, 15u, status),
		status,
		"reuse damage definition with independent Trigger window");

	const auto second = findBox(secondCircle.strOccurrenceId);

	Require(
		second.Anchor.strLogicOccurrenceId != first.Anchor.strLogicOccurrenceId &&
			findWindow(second.Anchor.strLogicOccurrenceId).OnSuccessLogicIds.front() == firstDamage,
		"independent Colliders unexpectedly shared a window or failed to reuse their Result");
	RequireEditorStep(
		workbench.Set_ColliderTriggerDamage(patternId, first, 20u, status),
		status,
		"tune one Trigger damage without mutating shared Result");
	Require(
		findWindow(second.Anchor.strLogicOccurrenceId).OnSuccessLogicIds.front() == firstDamage &&
			findWindow(first.Anchor.strLogicOccurrenceId).OnSuccessLogicIds.front() != firstDamage,
		"damage tuning rewrote another Collider's Result");
	KOUKU_COLLIDER_DAMAGE_SETTINGS pushDamage;
	pushDamage.iPercent = 20;
	pushDamage.bRepeatAfterKnockback = true;
	pushDamage.fPushRangeM = 2.0;
	pushDamage.iPushMs = 242u;
	pushDamage.strPushDirection = "BOSS_FORWARD";

	const auto secondWindowBeforePush = findWindow(second.Anchor.strLogicOccurrenceId);

	RequireEditorStep(
		workbench.Set_ColliderTriggerDamage(patternId, first, pushDamage, status),
		status,
		"edit damage, repeat and boss-forward push directly on Collider");

	const auto pushedWindow = findWindow(first.Anchor.strLogicOccurrenceId);
	const auto& pushedLogics = workbench.Get_Composition().Logics;
	const auto pushedResult = std::find_if(
		pushedLogics.begin(),
		pushedLogics.end(),
		[&](const auto& row)
		{
			return row.strLogicId == pushedWindow.OnSuccessLogicIds.front();
		});
	const auto pushedTrigger = ranges::find(
		pushedLogics,
		pushedWindow.strLogicId,
		&Client::KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION::strLogicId);

	Require(
		pushedResult != pushedLogics.end() && pushedResult->Outcome.iPercent == 20u &&
			pushedResult->Push.fPushRangeM == 2.0 && pushedResult->Push.iPushMs == 242u &&
			pushedResult->Push.strPushDirection == "BOSS_FORWARD" && pushedTrigger != pushedLogics.end() &&
			pushedTrigger->Contact.bRepeatAfterKnockback && !pushedTrigger->Contact.bRearmOnExit &&
			findWindow(second.Anchor.strLogicOccurrenceId) == secondWindowBeforePush,
		"direct Collider damage lost push settings or changed another Collider's shared Trigger/Result");

	const auto pushOrdinal = workbench.Get_Composition().iNextLogicOrdinal;

	RequireEditorStep(
		workbench.Set_ColliderTriggerDamage(patternId, first, pushDamage, status),
		status,
		"reapply identical Collider damage settings");
	Require(
		workbench.Get_Composition().iNextLogicOrdinal == pushOrdinal,
		"identical direct damage settings created duplicate definitions");
	RequireEditorRoundtrip(workbench);

	const auto lastPushGood = workbench.Get_Composition();
	auto invalidPush = pushDamage;
	invalidPush.iPushMs = 0u;
	Require(
		!workbench.Set_ColliderTriggerDamage(patternId, first, invalidPush, status) &&
			workbench.Get_Composition() == lastPushGood,
		"unpaired push values changed the saved Collider draft");
	invalidPush = pushDamage;
	invalidPush.bRearmOnExit = true;
	Require(
		!workbench.Set_ColliderTriggerDamage(patternId, first, invalidPush, status) &&
			workbench.Get_Composition() == lastPushGood,
		"incompatible contact repeat modes changed the saved Collider draft");

	const auto beforeDebug = workbench.Get_Composition();
	const auto beforeDebugGeneration = workbench.Get_DraftGeneration();
	auto expectedDebug = beforeDebug;

	for (auto& owner : expectedDebug.Patterns)
	{
		if (owner.strPatternId == patternId)
		{
			for (auto& box : owner.PresentationOccurrences)
			{
				if (box.strOccurrenceId == first.strOccurrenceId)
				{
					box.bDebugRender = true;
				}
			}
		}
	}

	RequireEditorStep(
		workbench.Set_PresentationBoxDebugRender(patternId, first.strOccurrenceId, true, status),
		status,
		"apply only Collider debug flag");
	Require(
		workbench.Get_Composition() == expectedDebug && workbench.Get_DraftGeneration() == beforeDebugGeneration + 1u,
		"Debug Render changed geometry, timing, outcomes or failed to advance draft generation");
	Require(
		!workbench.Set_PresentationBoxDebugRender(patternId, "absent.collider", false, status) &&
			workbench.Get_Composition() == expectedDebug &&
			workbench.Get_DraftGeneration() == beforeDebugGeneration + 1u,
		"missing Collider debug target mutated the draft or generation");

	const auto lastTriggerGood = workbench.Get_Composition();

	Require(
		!workbench.Set_ColliderTriggerDamage(patternId, first, 0u, status) &&
			workbench.Get_Composition() == lastTriggerGood,
		"invalid Trigger damage partially committed Logic or geometry");
	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Parse_Text(
			CKoukuSaydonCompositionDocument::Serialize(lastTriggerGood),
			parsed,
			status),
		status,
		"roundtrip Circle/debugRender/insideOutcome and atomic Trigger wiring");
	Require(parsed == lastTriggerGood, "Trigger damage save/reload changed its explicit contracts");
	VerifyKoukuObjectContactAuthoring(
		workbench,
		sourcePath,
		patternId,
		firstContactCircle.strOccurrenceId,
		secondContactCircle.strOccurrenceId);
	string companionPatternId, companionWorldId, companionWorldBoxId;

	RequireEditorStep(
		workbench.Create_Pattern("Native World companion", "NORMAL", companionPatternId, status),
		status,
		"create companion Pattern");
	RequireEditorStep(
		workbench.Set_PatternDuration(companionPatternId, 2000u, status),
		status,
		"set companion Pattern lifetime");
	RequireEditorStep(
		workbench.Create_World(
			"Native companion World",
			source.Worlds.front().strSequenceInstanceId,
			companionWorldId,
			status),
		status,
		"create companion World");

	const auto effectResource = ranges::find(
		source.PresentationResources,
		KOUKU_SAYDON_PRESENTATION_KIND::EFFECT,
		&Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE::eKind);

	Require(effectResource != source.PresentationResources.end(), "companion test has no Effect resource");
	RequireEditorStep(
		workbench.Set_WorldCompanionEffect(companionWorldId, effectResource->strResourceId, status),
		status,
		"select World companion Effect");
	RequireEditorStep(
		workbench.Append_WorldBox(companionPatternId, companionWorldId, 100u, 900u, companionWorldBoxId, status),
		status,
		"append World with one explicit companion Effect");

	const auto companionPattern = [&]()
	{
		const auto& document = workbench.Get_Composition();

		return *ranges::find(
			document.Patterns,
			companionPatternId,
			&Client::KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);
	};
	auto paired = companionPattern();

	Require(
		paired.WorldOccurrences.size() == 1u && paired.PresentationOccurrences.size() == 1u &&
			paired.PresentationOccurrences.front().Anchor.strWorldOccurrenceId == companionWorldBoxId &&
			paired.PresentationOccurrences.front().strResourceId == effectResource->strResourceId &&
			paired.PresentationOccurrences.front().iStartMs == 100u &&
			paired.PresentationOccurrences.front().iDurationMs == 900u,
		"World Append did not create one matching Effect box");
	RequireEditorStep(
		workbench.Set_WorldBoxWindow(companionPatternId, companionWorldBoxId, 300u, 400u, 1.f, status),
		status,
		"move and trim World companion together");
	paired = companionPattern();
	Require(
		paired.PresentationOccurrences.front().iStartMs == 300u &&
			paired.PresentationOccurrences.front().iDurationMs == 400u,
		"World timing edit left its companion at the old window");

	auto independentTiming = workbench.Get_Composition();
	auto timingPattern = ranges::find(
		independentTiming.Patterns,
		companionPatternId,
		&Client::KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);

	timingPattern->PresentationOccurrences.front().iStartMs = 320u;
	timingPattern->PresentationOccurrences.front().iDurationMs = 100u;
	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Parse_Text(
			CKoukuSaydonCompositionDocument::Serialize(independentTiming),
			parsed,
			status),
		status,
		"allow independent companion Effect timing");
	Require(parsed == independentTiming, "World link forced Effect timing equality");

	auto duplicateEffect = timingPattern->PresentationOccurrences.front();
	duplicateEffect.strOccurrenceId =
		companionPatternId + ".presentation." + to_string(timingPattern->iNextPresentationOccurrenceOrdinal++);
	timingPattern->PresentationOccurrences.push_back(duplicateEffect);
	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Parse_Text(
			CKoukuSaydonCompositionDocument::Serialize(independentTiming),
			parsed,
			status),
		status,
		"isolate duplicate World companion");

	const auto duplicateOwner =
		ranges::find(parsed.Patterns, companionPatternId, &Client::KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);

	Require(
		duplicateOwner != parsed.Patterns.end() && !duplicateOwner->strLoadError.empty(),
		"duplicate World companion was admitted");
	RequireEditorStep(
		workbench.Set_WorldCompanionEffect(companionWorldId, "", status),
		status,
		"unlink World while retaining explicit Effect");
	Require(
		companionPattern().PresentationOccurrences.size() == 1u &&
			companionPattern().PresentationOccurrences.front().Anchor.strWorldOccurrenceId.empty(),
		"unlinking World destroyed its independently editable Effect");
	RequireEditorStep(
		workbench.Set_WorldCompanionEffect(companionWorldId, effectResource->strResourceId, status),
		status,
		"relink World with a new owned Effect");
	RequireEditorStep(
		workbench.Delete_WorldBox(companionPatternId, companionWorldBoxId, status),
		status,
		"delete World and only its linked Effect");
	paired = companionPattern();
	Require(
		paired.WorldOccurrences.empty() && paired.PresentationOccurrences.size() == 1u &&
			paired.PresentationOccurrences.front().Anchor.strWorldOccurrenceId.empty(),
		"World delete removed an independent Effect or left a dangling companion");
	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Parse_Text(
			CKoukuSaydonCompositionDocument::Serialize(workbench.Get_Composition()),
			parsed,
			status),
		status,
		"roundtrip World companion edit transactions");
	Require(parsed == workbench.Get_Composition(), "World companion roundtrip changed definitions or occurrences");
	Require(WriteText(sourcePath, originalBytes), "could not restore Circle editor scratch source");
}

static bool Has_LoadedStages(const Client::KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	return pattern.strLoadError.empty() && !pattern.Stages.empty();
}

// 호출 위치 · VerifyKoukuEditorRoundtrip
// 검사 조건 중 found != candidate.Patterns.end()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyKoukuRootVerticalScale(const filesystem::path& sourcePath)
{
	using namespace Client;
	CKoukuSaydonCompositionDocument document(sourcePath);
	string status;

	RequireEditorStep(document.Reload(status), status, "load root height source");

	auto candidate = document.Get_LastGood();
	const auto found = std::find_if(candidate.Patterns.begin(), candidate.Patterns.end(), Has_LoadedStages);

	Require(found != candidate.Patterns.end(), "root height test needs an authored Pattern");

	const auto index = static_cast<size_t>(found - candidate.Patterns.begin());

	for (const double scale : {0.0, 0.8, 1.0})
	{
		candidate.Patterns[index].fAnimationRootVerticalScale = scale;
		RequireEditorStep(document.Save_Atomic(candidate, status), status, "save independent root height");
		RequireEditorStep(document.Reload(status), status, "reload independent root height");
		Require(
			document.Get_LastGood().Patterns[index].fAnimationRootVerticalScale == scale,
			"root height lost its authored scalar through Save/Reload");
		candidate = document.Get_LastGood();
	}

	const auto good = document.Get_LastGood();
	const auto bytes = ReadText(sourcePath);

	for (const double scale : {-0.1, 1.1, (numeric_limits<double>::infinity)(), (numeric_limits<double>::quiet_NaN)()})
	{
		candidate = good;
		candidate.Patterns[index].fAnimationRootVerticalScale = scale;
		Require(
			!document.Save_Atomic(candidate, status) && document.Get_LastGood() == good &&
				ReadText(sourcePath) == bytes,
			"invalid root height replaced the prior saved document");
	}
}

static bool Has_AnimatedMnRpct06Opening(const Client::KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	return pattern.strLoadError.empty() && pattern.strActorProfileId == "MN_RPCT_06" && !pattern.Stages.empty() &&
		   pattern.Stages.front().iDurationMs >= 1000u && !pattern.Stages.front().AnimationOccurrences.empty();
}

static bool Is_GeometryCollider(const Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& row)
{
	return row.eKind == Client::KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER && row.Collider.strColliderKind == "GEOMETRY";
}

// 호출 위치 · VerifyKoukuEditorRoundtrip
// 검사 조건 중 WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(source))가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyKoukuBoneColliderPreview(const filesystem::path& sourcePath)
{
	using namespace Client;
	const auto originalBytes = ReadText(sourcePath);
	KOUKU_SAYDON_COMPOSITION_DOCUMENT source;
	string status;

	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Parse_Text(originalBytes, source, status),
		status,
		"parse Bone preview fixture source");

	auto owner = std::find_if(source.Patterns.begin(), source.Patterns.end(), Has_AnimatedMnRpct06Opening);
	const auto resource =
		std::find_if(source.PresentationResources.begin(), source.PresentationResources.end(), Is_GeometryCollider);

	Require(
		owner != source.Patterns.end() && resource != source.PresentationResources.end(),
		"Bone preview fixture needs the real hammer actor animation and a Collider resource");

	const auto patternId = owner->strPatternId;
	owner->strAuthoringStatus = "DRAFT";
	KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE collider;
	collider.strOccurrenceId = patternId + ".presentation." + to_string(owner->iNextPresentationOccurrenceOrdinal++);
	collider.strResourceId = resource->strResourceId;
	collider.iStartMs = 100u;
	collider.iDurationMs = 600u;
	collider.Anchor.strBoneTarget = "WEAPON";
	collider.Anchor.strBone = "b_rpct_01";
	collider.Anchor.bFollowBoss = true;
	owner->PresentationOccurrences.push_back(collider);

	auto edge = collider;
	edge.strOccurrenceId = patternId + ".presentation." + to_string(owner->iNextPresentationOccurrenceOrdinal++);
	edge.Transform.Scale = {2.0, 1.0, 2.0};
	owner->PresentationOccurrences.push_back(edge);
	Require(
		WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(source)),
		"could not write Bone preview fixture");
	CKoukuCompositionWorkbench workbenchHost;
	auto& workbench = workbenchHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

	RequireEditorStep(workbench.Reload(status), status, "reload Bone preview fixture");

	const auto saved = workbench.Get_Composition();
	const auto savedBytes = ReadText(sourcePath);
	const auto generation = workbench.Get_DraftGeneration();
	auto edited = collider;
	edited.iStartMs = 250u;
	edited.Transform.PositionOffset = {0.25, -0.5, 1.5};
	edited.Transform.RotationDegrees = {0.0, 25.0, 0.0};
	edited.Transform.Scale = {0.5, 0.75, 1.25};

	auto expected = EditorPattern(workbench, patternId);

	// 판단 1. 기대 문서의 충돌 occurrence 한 건만 편집값으로 대체한다. 실제 미리보기 갱신이 같은 본의 다른 충돌 박스까지 바꾸는지 전체 문서와 대조한다.
	for (auto& row : expected.PresentationOccurrences)
	{
		if (row.strOccurrenceId == edited.strOccurrenceId)
		{
			row = edited;
		}
	}

	KOUKU_SAYDON_COMPOSITION_PATTERN preview;
	uint32_t clock = 0u;
	bool_t paused = true;
	string target;
	const auto consumeExpected = [&]()
	{
		Require(
			workbench.Consume_PatternPreviewRequest(preview, clock, paused, target) && preview == expected &&
				clock == edited.iStartMs && !paused && target.empty(),
			"Bone preview lost its source actor/clips, edited transform, other Collider or Pattern clock");
		KOUKU_PRESENTATION_PREVIEW_REQUEST standalone;

		Require(
			!workbench.Consume_PresentationPreviewRequest(standalone),
			"Bone preview also queued the player-root resource route");
		Require(
			workbench.Get_Composition() == saved && !workbench.Is_Dirty() &&
				workbench.Get_DraftGeneration() == generation && ReadText(sourcePath) == savedBytes,
			"Bone preview committed un-applied Detail values to the draft or disk");
	};

	RequireEditorStep(
		workbench.Request_ColliderBoxPreview(patternId, edited, status),
		status,
		"preview edited Bone Collider");
	consumeExpected();

	for (const auto invalidKind :
		 {"PATTERN", "BOX", "RESOURCE", "BONE", "BONE_ID", "TARGET", "ANCHOR", "FOLLOW", "TIME", "TRANSFORM"})
	{
		RequireEditorStep(
			workbench.Request_ColliderBoxPreview(patternId, edited, status),
			status,
			"retain valid queued Bone preview");

		auto invalid = edited;
		string invalidPattern = patternId;
		const string kind = invalidKind;

		if (kind == "PATTERN")
		{
			invalidPattern = "absent.pattern";
		}
		else if (kind == "BOX")
		{
			invalid.strOccurrenceId = "absent.box";
		}
		else if (kind == "RESOURCE")
		{
			invalid.strResourceId = "absent.resource";
		}
		else if (kind == "BONE")
		{
			invalid.Anchor.strBone.clear();
		}
		else if (kind == "BONE_ID")
		{
			invalid.Anchor.strBone = "../bone";
		}
		else if (kind == "TARGET")
		{
			invalid.Anchor.strBoneTarget = "UNKNOWN";
		}
		else if (kind == "ANCHOR")
		{
			invalid.Anchor.strAnchorKind = "WORLD";
		}
		else if (kind == "FOLLOW")
		{
			invalid.Anchor.bFollowBoss = false;
		}
		else if (kind == "TIME")
		{
			invalid.iDurationMs = 600000u;
		}
		else
		{
			invalid.Transform.PositionOffset[0] = (numeric_limits<double>::quiet_NaN)();
		}

		Require(
			!workbench.Request_ColliderBoxPreview(invalidPattern, invalid, status) && !status.empty(),
			"invalid Bone preview unexpectedly replaced the pending valid request");
		consumeExpected();
	}

	Require(WriteText(sourcePath, originalBytes), "could not restore source after Bone preview fixture");
}

// 대표 호출 위치 · Run_KoukuWorldEffectFrameContractTests
// 검사 조건 중 parsed == source가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyKoukuWorldEffectColliderFrame(const filesystem::path& sourcePath)
{
	using namespace Client;
	const auto originalBytes = ReadText(sourcePath);
	KOUKU_SAYDON_COMPOSITION_DOCUMENT source;
	string status;

	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Parse_Text(originalBytes, source, status),
		status,
		"parse World Effect frame fixture");
	size_t patternIndex = source.Patterns.size(), boxIndex = 0u;

	for (size_t i = 0u; i < source.Patterns.size() && patternIndex == source.Patterns.size(); ++i)
	{
		const auto& pattern = source.Patterns[i];

		// 판단 1. 원본 패턴 로드에 실패한 행은 월드 이펙트 좌표계의 기준이 될 수 없다. 정상적으로 읽힌 패턴 안에서 테스트할 충돌 짝을 찾는다.
		if (!pattern.strLoadError.empty())
		{
			continue;
		}

		for (size_t j = 0u; j < pattern.PresentationOccurrences.size(); ++j)
		{
			const auto& box = pattern.PresentationOccurrences[j];
			const auto resource = ranges::find(
				source.PresentationResources,
				box.strResourceId,
				&Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE::strResourceId);

			if (resource != source.PresentationResources.end() &&
				resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER && box.Anchor.strAnchorKind == "WORLD" &&
				!box.Anchor.strWorldOccurrenceId.empty() && box.Anchor.bFollowBoss &&
				box.Anchor.strBoneTarget == "BODY" && !box.Anchor.strBone.empty() &&
				box.Anchor.strBoneRotation == "BONE")
			{
				patternIndex = i;
				boxIndex = j;
				break;
			}
		}
	}

	Require(patternIndex < source.Patterns.size(), "World Effect frame fixture needs an authored WORLD bone Collider");
	auto& box = source.Patterns[patternIndex].PresentationOccurrences[boxIndex];
	const auto patternId = source.Patterns[patternIndex].strPatternId;
	const auto boxId = box.strOccurrenceId;
	box.Anchor.strWorldEffectTrackId.clear();
	KOUKU_SAYDON_COMPOSITION_DOCUMENT parsed;
	auto bytes = CKoukuSaydonCompositionDocument::Serialize(source);
	const auto boxStart = bytes.find("\"occurrenceId\": \"" + boxId + "\"");

	Require(
		boxStart != string::npos &&
			bytes.substr(boxStart, bytes.find('}', boxStart) - boxStart).find("worldEffectTrackId") == string::npos,
		"legacy Collider serialization unexpectedly emitted a World Effect frame");
	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Parse_Text(bytes, parsed, status),
		status,
		"roundtrip legacy Object frame");
	Require(parsed == source, "empty World Effect frame changed legacy Colliders or unrelated authored data");
	box.Anchor.strWorldEffectTrackId = "effect.doll.flame";
	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Parse_Text(CKoukuSaydonCompositionDocument::Serialize(source), parsed, status),
		status,
		"roundtrip named World Effect frame");
	Require(parsed == source, "named World Effect frame was lost or changed another Collider");
	Require(
		WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(source)),
		"could not write World Effect frame fixture");
	CKoukuCompositionWorkbench workbenchHost;
	auto& workbench = workbenchHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

	RequireEditorStep(workbench.Reload(status), status, "reload World Effect frame fixture");

	auto edited = box;
	edited.Anchor.strWorldEffectTrackId = "effect.fixture.applied";
	RequireEditorStep(
		workbench.Set_PresentationBox(patternId, edited, status),
		status,
		"apply World Effect frame edit");
	RequireEditorRoundtrip(workbench);

	auto expected = source;
	expected.Patterns[patternIndex].PresentationOccurrences[boxIndex] = edited;
	expected.iRevision = workbench.Get_Composition().iRevision;
	Require(
		workbench.Get_Composition() == expected &&
			CKoukuSaydonCompositionDocument::Serialize(workbench.Get_Composition()) ==
				CKoukuSaydonCompositionDocument::Serialize(expected),
		"World Effect frame Apply/Save changed unrelated authored data");

	const auto saved = workbench.Get_Composition();
	const auto savedBytes = ReadText(sourcePath);
	edited.Anchor.strWorldEffectTrackId = "effect.fixture.preview";
	RequireEditorStep(
		workbench.Request_PresentationGeometryPreview(patternId, edited, status),
		status,
		"preview World Effect frame edit");
	KOUKU_PRESENTATION_GEOMETRY_PREVIEW_REQUEST geometry;
	KOUKU_SAYDON_COMPOSITION_PATTERN preview;
	uint32_t clock = 0u;
	bool_t paused = false;
	string target;

	Require(
		workbench.Consume_PresentationGeometryPreviewRequest(geometry) &&
			geometry.Occurrence.Anchor.strWorldEffectTrackId == edited.Anchor.strWorldEffectTrackId,
		"geometry overlay did not preserve the World Effect frame edit");
	Require(
		workbench.Consume_PatternPreviewRequest(preview, clock, paused, target),
		"World Effect frame did not queue a Pattern snapshot");

	const auto previewBox = ranges::find(
		preview.PresentationOccurrences,
		boxId,
		&Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE::strOccurrenceId);

	Require(
		previewBox != preview.PresentationOccurrences.end() &&
			previewBox->Anchor.strWorldEffectTrackId == edited.Anchor.strWorldEffectTrackId,
		"Pattern preview placement copy dropped the World Effect frame");
	Require(
		workbench.Get_Composition() == saved && workbench.Is_Dirty() && ReadText(sourcePath) == savedBytes,
		"World Effect frame preview changed the applied draft/disk or lost its staged dirty state");
	workbench.Cancel_PresentationGeometryPreview();
	Require(
		!workbench.Is_Dirty() && workbench.Get_Composition() == saved,
		"discarded World Effect frame preview remained staged or changed the applied draft");
	edited.Anchor.strWorldEffectTrackId.clear();
	RequireEditorStep(workbench.Set_PresentationBox(patternId, edited, status), status, "restore legacy Object frame");
	RequireEditorRoundtrip(workbench);
	expected.Patterns[patternIndex].PresentationOccurrences[boxIndex] = edited;
	expected.iRevision = workbench.Get_Composition().iRevision;
	Require(workbench.Get_Composition() == expected, "clearing World Effect frame changed unrelated authored data");
	edited.Anchor.strWorldEffectTrackId = "effect.doll.flame";
	RequireEditorStep(
		workbench.Set_PresentationBox(patternId, edited, status),
		status,
		"restore named World Effect frame");
	RequireEditorRoundtrip(workbench);
	CKoukuSaydonCompositionDocument document(sourcePath);

	RequireEditorStep(document.Reload(status), status, "load World Effect frame rejection baseline");

	const auto good = document.Get_LastGood();
	bytes = ReadText(sourcePath);

	for (const auto invalidKind : {"OWNER", "ANCHOR", "FOLLOW", "BONE", "TARGET", "ROTATION", "TRACK_ID"})
	{
		auto invalid = good;
		auto& invalidBox = invalid.Patterns[patternIndex].PresentationOccurrences[boxIndex];
		const string kind = invalidKind;

		if (kind == "OWNER")
		{
			invalidBox.Anchor.strWorldOccurrenceId.clear();
		}
		else if (kind == "ANCHOR")
		{
			invalidBox.Anchor.strAnchorKind = "BOSS";
		}
		else if (kind == "FOLLOW")
		{
			invalidBox.Anchor.bFollowBoss = false;
		}
		else if (kind == "BONE")
		{
			invalidBox.Anchor.strBone.clear();
		}
		else if (kind == "TARGET")
		{
			invalidBox.Anchor.strBoneTarget = "WEAPON";
		}
		else if (kind == "ROTATION")
		{
			invalidBox.Anchor.strBoneRotation = "TARGET_YAW";
		}
		else
		{
			invalidBox.Anchor.strWorldEffectTrackId = "../flame";
		}

		Require(
			!document.Save_Atomic(invalid, status) && !status.empty() && document.Get_LastGood() == good &&
				ReadText(sourcePath) == bytes,
			"invalid World Effect frame replaced the previous saved document");
	}

	Require(WriteText(sourcePath, originalBytes), "could not restore source after World Effect frame fixture");
	cout
		<< "Kouku World Effect frame: optional/named roundtrip, Apply, preview copy, clear and invalid-anchor rollback passed\n";
}

// 호출 위치 · VerifyKoukuEditorRoundtrip
// 검사 조건 중 EditorPattern(workbench, patternId) == expectedDuration가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyKoukuTimelineControls(
	Client::CKoukuSaydonActionWorkbench& workbench, const filesystem::path& sourcePath)
{
	using namespace Client;
	string status;

	RequireEditorStep(
		workbench.Select_ActorProfile("MN_RPCT_05", status),
		status,
		"select Saydon for timeline controls");
	string patternId;

	RequireEditorStep(
		workbench.Create_Pattern("Timeline control roundtrip", "NORMAL", patternId, status),
		status,
		"create timeline control Pattern");
	RequireEditorRoundtrip(workbench);
	RequireEditorStep(
		workbench.Set_PatternDuration(patternId, 10000u, status),
		status,
		"author a presentation-only Pattern clock");

	const auto clockOnly = EditorPattern(workbench, patternId);

	Require(
		clockOnly.Stages.size() == 1u && clockOnly.Stages.front().iDurationMs == 10000u &&
			clockOnly.Stages.front().AnimationOccurrences.empty(),
		"presentation-only lifetime lost the existing Stage clock contract");
	RequireEditorStep(
		workbench.Request_PatternPreview(patternId, 0u, status),
		status,
		"request presentation-only Pattern preview");
	KOUKU_SAYDON_COMPOSITION_PATTERN clockPreview;
	uint32_t clockStart = 0u;
	bool_t clockPaused = false;
	string clockTarget;

	Require(
		workbench.Consume_PatternPreviewRequest(clockPreview, clockStart, clockPaused, clockTarget) &&
			clockPreview.strPatternId == patternId,
		"presentation-only preview command was not consumable");
	RequireEditorRoundtrip(workbench);
	RequireEditorStep(
		workbench.Delete_TimelineSelection(patternId, {clockOnly.Stages.front().strStageId}, {}, status),
		status,
		"remove the clock-only fixture Stage before animation timing checks");
	RequireEditorRoundtrip(workbench);
	RequireEditorStep(
		workbench.Append_ActionAsStages(patternId, "MN_RPCT_05", 4219811u, status),
		status,
		"append first timeline Stage");
	RequireEditorStep(
		workbench.Append_ActionAsStages(patternId, "MN_RPCT_05", 4219811u, status),
		status,
		"append second timeline Stage");

	const auto occupied = EditorPattern(workbench, patternId);

	RequireEditorStep(
		workbench.Set_PatternDuration(patternId, 10000u, status),
		status,
		"extend total timeline duration");

	auto expectedDuration = occupied;
	expectedDuration.iDurationMs = 10000u;
	Require(
		EditorPattern(workbench, patternId) == expectedDuration,
		"row lifetime retimed a Stage, box, owner or stable ID");
	KOUKU_SAYDON_COMPOSITION_DOCUMENT expanded;

	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Try_ExpandPatternDocument(
			workbench.Get_Composition(),
			patternId,
			expanded,
			status),
		status,
		"expand independent row lifetime");

	const auto expandedPattern =
		ranges::find(expanded.Patterns, patternId, &Client::KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);

	Require(
		expandedPattern != expanded.Patterns.end() && expandedPattern->Stages == occupied.Stages &&
			expandedPattern->iDurationMs == 10000u,
		"preview expansion lengthened the final Stage to wait for a row tail");
	RequireEditorRoundtrip(workbench);

	const auto durationBaseline = workbench.Get_Composition();
	const auto durationBytes = ReadText(sourcePath);

	// 판단 1. 0과 허용되지 않는 길이들을 사용해 편집기가 기존 박스 범위나 길이 상한을 깨는 패턴 수정을 거절하는지 확인한다.
	for (const auto rejectedDuration : {0u, 8665u, 600001u})
	{
		Require(
			!workbench.Set_PatternDuration(patternId, rejectedDuration, status) && !status.empty() &&
				workbench.Get_Composition() == durationBaseline && !workbench.Is_Dirty() &&
				ReadText(sourcePath) == durationBytes,
			"duration below occupied content or outside bounds changed saved state");
	}

	const auto documentBeforeDuplicate = workbench.Get_Composition();
	const auto beforeDuplicate = EditorPattern(workbench, patternId);
	const auto firstStage = beforeDuplicate.Stages[0];
	const auto secondStage = beforeDuplicate.Stages[1];
	const string firstBox = firstStage.AnimationOccurrences[0].strOccurrenceId;
	const string secondBox = secondStage.AnimationOccurrences[0].strOccurrenceId;

	RequireEditorStep(
		workbench.Duplicate_TimelineSelection(patternId, {firstStage.strStageId}, {firstBox, secondBox}, status),
		status,
		"duplicate Stage and standalone box without duplicating its selected child twice");

	const auto duplicated = EditorPattern(workbench, patternId);

	Require(
		duplicated.strActorProfileId == "MN_RPCT_05" && duplicated.Stages.size() == 4u &&
			duplicated.Stages[0] == firstStage && duplicated.Stages[1] == secondStage &&
			duplicated.iNextStageOrdinal == beforeDuplicate.iNextStageOrdinal + 2u &&
			duplicated.iNextAnimationOrdinal == beforeDuplicate.iNextAnimationOrdinal + 2u,
		"multi-duplicate changed owner, original Stage or consumed wrong ID counts");

	for (const auto& untouched : documentBeforeDuplicate.Patterns)
	{
		if (untouched.strPatternId != patternId)
		{
			Require(
				EditorPattern(workbench, untouched.strPatternId) == untouched,
				"duplicate changed another actor's Pattern");
		}
	}

	const auto& clonedStage = duplicated.Stages[2];
	auto expectedStage = firstStage;
	expectedStage.strStageId = clonedStage.strStageId;
	expectedStage.strActionId = clonedStage.strActionId;
	expectedStage.AnimationOccurrences[0].strOccurrenceId = clonedStage.AnimationOccurrences[0].strOccurrenceId;
	Require(
		clonedStage == expectedStage && clonedStage.strStageId != firstStage.strStageId &&
			clonedStage.strActionId != firstStage.strActionId &&
			clonedStage.AnimationOccurrences[0].strOccurrenceId != firstBox,
		"Stage clone lost source identity/timing or reused stable IDs");

	auto expectedSecond = secondStage;
	const auto& clonedSecond = duplicated.Stages[3];
	expectedSecond.strStageId = clonedSecond.strStageId;
	expectedSecond.strActionId = clonedSecond.strActionId;
	expectedSecond.iDurationMs = secondStage.AnimationOccurrences[0].iPlayMs;
	expectedSecond.AnimationOccurrences[0].iStartOffsetMs = 0u;
	expectedSecond.AnimationOccurrences[0].strOccurrenceId = clonedSecond.AnimationOccurrences[0].strOccurrenceId;
	Require(
		clonedSecond == expectedSecond && clonedSecond.strStageId != secondStage.strStageId &&
			clonedSecond.strActionId != secondStage.strActionId &&
			clonedSecond.AnimationOccurrences[0].strOccurrenceId != secondBox,
		"standalone box copy was not appended after the selected block in its own trimmed Stage");
	RequireEditorStep(workbench.Validate_Draft(status), status, "validate duplicate stable IDs and ownership");
	RequireEditorRoundtrip(workbench);

	const auto requireRejectedMove = [&](const string_view target, const int direction, const char* const message)
	{
		const auto before = workbench.Get_Composition();
		const auto generation = workbench.Get_DraftGeneration();
		const bool dirty = workbench.Is_Dirty();
		const auto bytes = ReadText(sourcePath);

		Require(
			!workbench.Move_SelectedStage(target, direction, status) && !status.empty() &&
				workbench.Get_Composition() == before && workbench.Get_DraftGeneration() == generation &&
				workbench.Is_Dirty() == dirty && ReadText(sourcePath) == bytes,
			message);
	};
	const auto requireMixedOrder = [&](vector<KOUKU_SAYDON_COMPOSITION_STAGE> stages, const char* const message)
	{
		auto expected = duplicated;
		expected.Stages = std::move(stages);
		Require(EditorPattern(workbench, patternId) == expected, message);
	};

	requireRejectedMove(patternId, 1, "right-edge multi move changed saved state");
	requireRejectedMove(patternId, 0, "zero-direction multi move changed saved state");
	requireRejectedMove("MISSING_PATTERN", -1, "missing Pattern multi move changed saved state");
	RequireEditorStep(
		workbench.Move_SelectedStage(patternId, -1, status),
		status,
		"move the selected Stage and animation owner earlier together");
	requireMixedOrder(
		{firstStage, clonedStage, clonedSecond, secondStage},
		"multi move changed selected order, Stage clocks or stable IDs");
	RequireEditorStep(
		workbench.Move_SelectedStage(patternId, -1, status),
		status,
		"repeat Earlier without selecting the copied boxes again");
	requireMixedOrder(
		{clonedStage, clonedSecond, firstStage, secondStage},
		"repeated Earlier lost the mixed Stage and animation selection");
	requireRejectedMove(patternId, -1, "left-edge multi move partially moved the selection");
	RequireEditorStep(
		workbench.Move_SelectedStage(patternId, 1, status),
		status,
		"move the same selected block later after an edge rejection");
	requireMixedOrder(
		{firstStage, clonedStage, clonedSecond, secondStage},
		"Later lost the selection after an edge rejection");
	RequireEditorStep(
		workbench.Move_SelectedStage(patternId, 1, status),
		status,
		"repeat Later without selecting the copied boxes again");
	Require(
		EditorPattern(workbench, patternId) == duplicated,
		"Earlier/Later roundtrip changed the selected block or unselected Stages");
	RequireEditorRoundtrip(workbench);

	const auto duplicateBaseline = workbench.Get_Composition();
	const auto duplicateBytes = ReadText(sourcePath);

	Require(
		!workbench.Duplicate_TimelineSelection(patternId, {firstStage.strStageId, "STALE_STAGE"}, {secondBox}, status),
		"stale Stage selection partially duplicated valid entries");
	Require(
		!workbench.Duplicate_TimelineSelection(patternId, {firstStage.strStageId}, {"STALE_BOX"}, status),
		"stale box selection partially duplicated a valid Stage");

	const auto& foreignPatterns = workbench.Get_Composition().Patterns;
	const auto foreignPattern = std::find_if(
		foreignPatterns.begin(),
		foreignPatterns.end(),
		[&](const auto& candidate)
		{
			return candidate.strPatternId != patternId && candidate.strLoadError.empty() && !candidate.Stages.empty() &&
				   !candidate.Stages.front().AnimationOccurrences.empty();
		});

	Require(foreignPattern != foreignPatterns.end(), "foreign Pattern fixture is missing");

	const auto foreignBox = foreignPattern->Stages.front().AnimationOccurrences.front().strOccurrenceId;

	requireRejectedMove(
		foreignPattern->strPatternId,
		-1,
		"multi move applied the current selection to another Pattern");
	Require(
		!workbench.Duplicate_TimelineSelection(patternId, {}, {foreignBox}, status),
		"duplicate imported a box owned by another Pattern");
	Require(
		workbench.Get_Composition() == duplicateBaseline && !workbench.Is_Dirty() &&
			ReadText(sourcePath) == duplicateBytes,
		"stale selection consumed ordinals, changed ownership or saved source");

	KOUKU_SAYDON_COMPOSITION_PATTERN preview;
	uint32_t previewStart = 0u;
	bool_t previewPaused = true;
	string previewTarget;

	RequireEditorStep(
		workbench.Request_PatternPreview(patternId, 1000u, status),
		status,
		"queue timeline Play from cursor");
	Require(
		workbench.Consume_PatternPreviewRequest(preview, previewStart, previewPaused, previewTarget) &&
			preview == EditorPattern(workbench, patternId) && previewStart == 1000u && !previewPaused &&
			previewTarget.empty(),
		"Play request lost cursor, owner, source boxes or running state");
	Require(
		!workbench.Consume_PatternPreviewRequest(preview, previewStart, previewPaused, previewTarget) &&
			workbench.Get_Composition() == duplicateBaseline && !workbench.Is_Dirty(),
		"Play request was not one-shot or edited source state");

	RequireEditorStep(
		workbench.Set_PatternDuration(patternId, 600000u, status),
		status,
		"extend timeline to authoring duration bound");
	RequireEditorRoundtrip(workbench);

	const auto bounded = workbench.Get_Composition();
	const auto boundedBytes = ReadText(sourcePath);

	Require(
		!workbench.Duplicate_TimelineSelection(patternId, {firstStage.strStageId}, {secondBox}, status) &&
			workbench.Get_Composition() == bounded && !workbench.Is_Dirty() && ReadText(sourcePath) == boundedBytes,
		"overlong multi-duplicate partially committed or consumed ID ordinals");
	RequireEditorStep(
		workbench.Request_PatternPreview(patternId, 600000u, status),
		status,
		"restart timeline Play from its end");
	Require(
		workbench.Consume_PatternPreviewRequest(preview, previewStart, previewPaused, previewTarget) &&
			previewStart == 0u && !previewPaused,
		"Play at total duration did not restart from zero");

	string blockPatternId;

	RequireEditorStep(
		workbench.Create_Pattern("Selected block ordering", "NORMAL", blockPatternId, status),
		status,
		"create noncontiguous selection fixture");

	auto shortClip = firstStage.AnimationOccurrences[0];
	shortClip.iPlayMs = 1000u;
	vector<string> blockStageIds, blockBoxIds;

	for (int index = 0; index < 4; ++index)
	{
		string stageId, boxId;

		RequireEditorStep(
			workbench.Append_AnimationAsStage(blockPatternId, shortClip, stageId, boxId, status),
			status,
			"append a selected block fixture Stage");
		blockStageIds.push_back(stageId);
		blockBoxIds.push_back(boxId);
	}

	RequireEditorStep(
		workbench.Set_StageDuration(blockPatternId, blockStageIds[0], 2000u, status),
		status,
		"retain the first source Stage tail");
	RequireEditorStep(
		workbench.Move_Animation(blockPatternId, blockBoxIds[0], 250u, status),
		status,
		"offset the first source animation");
	RequireEditorStep(
		workbench.Set_StageDuration(blockPatternId, blockStageIds[1], 8000u, status),
		status,
		"retain the multi-row source Stage tail");
	RequireEditorStep(
		workbench.Move_Animation(blockPatternId, blockBoxIds[1], 100u, status),
		status,
		"offset the second source animation");
	string unselectedBoxId, laterBoxId;

	RequireEditorStep(
		workbench.Bind_Animation(blockPatternId, blockStageIds[1], shortClip, 3000u, unselectedBoxId, status),
		status,
		"append an unselected middle animation");
	RequireEditorStep(
		workbench.Bind_Animation(blockPatternId, blockStageIds[1], shortClip, 6000u, laterBoxId, status),
		status,
		"append a second selected animation in the same Stage");
	RequireEditorStep(
		workbench.Set_StageDuration(blockPatternId, blockStageIds[2], 3000u, status),
		status,
		"give the third source Stage a distinct clock");
	RequireEditorRoundtrip(workbench);

	const auto blockSource = EditorPattern(workbench, blockPatternId);

	RequireEditorStep(
		workbench.Duplicate_TimelineSelection(
			blockPatternId,
			{blockStageIds[2], blockStageIds[0], blockStageIds[2]},
			{},
			status),
		status,
		"duplicate noncontiguous Stages selected in reverse order with a repeated ID");

	const auto stageBlock = EditorPattern(workbench, blockPatternId);

	Require(
		stageBlock.Stages.size() == 6u && stageBlock.iNextStageOrdinal == blockSource.iNextStageOrdinal + 2u &&
			stageBlock.iNextAnimationOrdinal == blockSource.iNextAnimationOrdinal + 2u,
		"Stage multi selection duplicated an unselected owner or consumed repeated IDs");

	auto firstCopy = blockSource.Stages[0];
	firstCopy.strStageId = stageBlock.Stages[3].strStageId;
	firstCopy.strActionId = stageBlock.Stages[3].strActionId;
	firstCopy.AnimationOccurrences[0].strOccurrenceId = stageBlock.Stages[3].AnimationOccurrences[0].strOccurrenceId;

	auto thirdCopy = blockSource.Stages[2];
	thirdCopy.strStageId = stageBlock.Stages[4].strStageId;
	thirdCopy.strActionId = stageBlock.Stages[4].strActionId;
	thirdCopy.AnimationOccurrences[0].strOccurrenceId = stageBlock.Stages[4].AnimationOccurrences[0].strOccurrenceId;

	auto expectedBlock = blockSource;
	expectedBlock.iNextStageOrdinal += 2u;
	expectedBlock.iNextAnimationOrdinal += 2u;
	expectedBlock.Stages.insert(expectedBlock.Stages.begin() + 3, {firstCopy, thirdCopy});
	Require(
		stageBlock == expectedBlock,
		"noncontiguous Stage copies were interleaved or followed click order instead of source order");
	RequireEditorStep(
		workbench.Move_Stage(blockPatternId, firstCopy.strStageId, -1, status),
		status,
		"separate the selected copied Stages with an unselected Stage");
	RequireEditorStep(
		workbench.Move_SelectedStage(blockPatternId, -1, status),
		status,
		"move noncontiguous selected Stages earlier together");
	expectedBlock.Stages = {
		blockSource.Stages[0],
		firstCopy,
		blockSource.Stages[1],
		thirdCopy,
		blockSource.Stages[2],
		blockSource.Stages[3]};
	Require(
		EditorPattern(workbench, blockPatternId) == expectedBlock,
		"noncontiguous Earlier changed spacing, source order or unselected Stage contents");
	RequireEditorStep(
		workbench.Move_SelectedStage(blockPatternId, 1, status),
		status,
		"move the same noncontiguous Stage selection later");
	RequireEditorStep(
		workbench.Move_Stage(blockPatternId, firstCopy.strStageId, 1, status),
		status,
		"restore adjacent copied Stages after noncontiguous movement");
	Require(
		EditorPattern(workbench, blockPatternId) == stageBlock,
		"noncontiguous movement did not preserve both selected Stage IDs");
	RequireEditorRoundtrip(workbench);

	RequireEditorStep(
		workbench.Duplicate_TimelineSelection(
			blockPatternId,
			{},
			{laterBoxId, blockBoxIds[0], blockBoxIds[1], laterBoxId},
			status),
		status,
		"duplicate animation-only selection across owners with an unselected middle row");

	const auto animationBlock = EditorPattern(workbench, blockPatternId);

	Require(
		animationBlock.Stages.size() == stageBlock.Stages.size() + 2u &&
			animationBlock.iNextStageOrdinal == stageBlock.iNextStageOrdinal + 2u &&
			animationBlock.iNextAnimationOrdinal == stageBlock.iNextAnimationOrdinal + 3u,
		"animation-only duplication reused owners or duplicated a selected animation twice");

	auto firstAnimationCopy = blockSource.Stages[0];
	firstAnimationCopy.strStageId = animationBlock.Stages[2].strStageId;
	firstAnimationCopy.strActionId = animationBlock.Stages[2].strActionId;
	firstAnimationCopy.iDurationMs = 1000u;
	firstAnimationCopy.AnimationOccurrences[0].iStartOffsetMs = 0u;
	firstAnimationCopy.AnimationOccurrences[0].strOccurrenceId =
		animationBlock.Stages[2].AnimationOccurrences[0].strOccurrenceId;

	auto secondAnimationCopy = blockSource.Stages[1];
	secondAnimationCopy.strStageId = animationBlock.Stages[3].strStageId;
	secondAnimationCopy.strActionId = animationBlock.Stages[3].strActionId;
	secondAnimationCopy.iDurationMs = 6900u;
	secondAnimationCopy.AnimationOccurrences.erase(secondAnimationCopy.AnimationOccurrences.begin() + 1);

	for (size_t index = 0; index < secondAnimationCopy.AnimationOccurrences.size(); ++index)
	{
		secondAnimationCopy.AnimationOccurrences[index].iStartOffsetMs -= 100u;
		secondAnimationCopy.AnimationOccurrences[index].strOccurrenceId =
			animationBlock.Stages[3].AnimationOccurrences[index].strOccurrenceId;
	}

	auto expectedAnimationBlock = stageBlock;
	expectedAnimationBlock.iNextStageOrdinal += 2u;
	expectedAnimationBlock.iNextAnimationOrdinal += 3u;
	expectedAnimationBlock.Stages.insert(
		expectedAnimationBlock.Stages.begin() + 2,
		{firstAnimationCopy, secondAnimationCopy});
	Require(
		animationBlock == expectedAnimationBlock,
		"animation block did not trim outer gaps, preserve selected spacing or retain original Stage tails");
	RequireEditorStep(
		workbench.Move_SelectedStage(blockPatternId, -1, status),
		status,
		"move multiple selected animations through each owner Stage once");
	expectedAnimationBlock.Stages = {
		blockSource.Stages[0],
		firstAnimationCopy,
		secondAnimationCopy,
		blockSource.Stages[1],
		blockSource.Stages[2],
		firstCopy,
		thirdCopy,
		blockSource.Stages[3]};
	Require(
		EditorPattern(workbench, blockPatternId) == expectedAnimationBlock,
		"animation selection moved its shared owner more than once or collapsed the selection");
	RequireEditorStep(
		workbench.Move_SelectedStage(blockPatternId, 1, status),
		status,
		"move the same animation-only selection later");
	Require(
		EditorPattern(workbench, blockPatternId) == animationBlock,
		"animation-only Earlier/Later did not preserve selection, timing or source content");
	RequireEditorRoundtrip(workbench);
}

// 호출 위치 · VerifyKoukuEditorRoundtrip
// 검사 조건 중 !workbench.Is_Dirty()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyKoukuLogicControls(Client::CKoukuSaydonActionWorkbench& workbench, const filesystem::path& sourcePath)
{
	using namespace Client;
	const auto originalDraft = workbench.Get_Composition();
	const string originalBytes = ReadText(sourcePath);

	Require(!workbench.Is_Dirty(), "Logic fixture requires a saved editor draft");
	string status;

	RequireEditorStep(workbench.Select_ActorProfile("MN_RPCT_05", status), status, "select Saydon for Logic controls");
	string patternId;

	RequireEditorStep(
		workbench.Create_Pattern("Logic resource roundtrip", "NORMAL", patternId, status),
		status,
		"create Logic fixture Pattern");
	RequireEditorStep(
		workbench.Append_ActionAsStages(patternId, "MN_RPCT_05", 4219811u, status),
		status,
		"append Logic fixture animation");

	const auto animationStages = EditorPattern(workbench, patternId).Stages;
	string referencedLogicId, unrelatedLogicId, boxId;

	RequireEditorStep(
		workbench.Create_Logic("Referenced duration", "DURATION", referencedLogicId, status),
		status,
		"create duration Logic");
	RequireEditorStep(
		workbench.Create_Logic("Unrelated trigger", "TRIGGER", unrelatedLogicId, status),
		status,
		"create unreferenced trigger Logic");

	const auto& definitions = workbench.Get_Composition().Logics;

	Require(
		definitions.size() == originalDraft.Logics.size() + 2u && referencedLogicId != unrelatedLogicId &&
			definitions[definitions.size() - 2u].strLogicId == referencedLogicId &&
			definitions[definitions.size() - 2u].strDisplayName == "Referenced duration" &&
			definitions[definitions.size() - 2u].strLogicType == "DURATION" &&
			definitions.back().strLogicId == unrelatedLogicId && definitions.back().strLogicType == "TRIGGER",
		"Logic creation lost definition identity, name or type");
	RequireEditorStep(
		workbench.Append_LogicBox(patternId, referencedLogicId, 1000u, 1000u, boxId, status),
		status,
		"append Logic box");
	RequireEditorStep(
		workbench.Set_LogicBoxWindow(patternId, boxId, 750u, 1250u, status),
		status,
		"move and trim Logic box");

	const auto edited = EditorPattern(workbench, patternId);

	Require(
		edited.Stages == animationStages && edited.LogicOccurrences.size() == 1u &&
			edited.LogicOccurrences[0].strOccurrenceId == boxId &&
			edited.LogicOccurrences[0].strLogicId == referencedLogicId && edited.LogicOccurrences[0].iStartMs == 750u &&
			edited.LogicOccurrences[0].iDurationMs == 1250u,
		"Logic editing changed animation content or lost box identity/window");
	RequireEditorRoundtrip(workbench);

	const auto nameOnlyDefinition = *ranges::find(
		workbench.Get_Composition().Logics,
		referencedLogicId,
		&Client::KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION::strLogicId);
	auto playableDefinition = nameOnlyDefinition;
	playableDefinition.strJudgementKind = "EXTERNAL_SIGNAL";
	RequireEditorStep(
		workbench.Set_LogicDefinitionValues(referencedLogicId, playableDefinition, status),
		status,
		"complete the referenced duration judgement");
	RequireEditorStep(
		workbench.Set_PatternAuthoringStatus(patternId, "PRODUCT", status),
		status,
		"retain an existing PRODUCT Pattern for Logic re-editing");
	RequireEditorRoundtrip(workbench);

	const auto beforeNameOnlyEdit = workbench.Get_Composition();

	RequireEditorStep(
		workbench.Set_LogicDefinitionValues(referencedLogicId, nameOnlyDefinition, status),
		status,
		"apply name-only Logic to a previously PRODUCT Pattern");
	Require(
		workbench.Is_Dirty() && EditorPattern(workbench, patternId).strAuthoringStatus == "DRAFT" &&
			EditorPattern(workbench, patternId).Stages == animationStages &&
			EditorPattern(workbench, patternId).LogicOccurrences == edited.LogicOccurrences,
		"name-only Logic edit retained PRODUCT restrictions or changed its saved sequence");

	for (const auto& previous : beforeNameOnlyEdit.Patterns)
	{
		// 판단 1. 로직 이름만 편집했다면 다른 패턴의 로직·연출 데이터는 그대로여야 한다. 선택한 패턴을 제외한 저장본을 전부 대조한다.
		if (previous.strPatternId != patternId)
		{
			Require(
				EditorPattern(workbench, previous.strPatternId) == previous,
				"referenced Logic edit changed an unrelated Pattern");
		}
	}

	RequireEditorRoundtrip(workbench);
	Require(
		std::find(
			workbench.Get_Composition().Logics.begin(),
			workbench.Get_Composition().Logics.end(),
			nameOnlyDefinition) != workbench.Get_Composition().Logics.end() &&
			EditorPattern(workbench, patternId).strAuthoringStatus == "DRAFT" && !workbench.Is_PublishRunning(),
		"name-only Logic Save/Reload lost the draft or started publication");

	const auto validDraft = workbench.Get_Composition();
	const string validBytes = ReadText(sourcePath);

	Require(
		!workbench.Set_LogicBoxWindow(patternId, boxId, 4000u, 1000u, status) &&
			!workbench.Delete_Logic(referencedLogicId, status) && workbench.Get_Composition() == validDraft &&
			!workbench.Is_Dirty() && ReadText(sourcePath) == validBytes,
		"invalid Logic window or referenced definition delete changed saved state");

	// An unrelated Stage error must not hide a preserved Logic reference.
	auto damaged = validDraft;

	Require(
		damaged.Patterns.back().strPatternId == patternId,
		"Logic fixture Pattern is not the last authored Pattern");
	damaged.Patterns.back().Stages[0].iDurationMs = 0u;

	const string damagedBytes = CKoukuSaydonCompositionDocument::Serialize(damaged);

	Require(WriteText(sourcePath, damagedBytes), "could not damage scratch Stage duration");
	RequireEditorStep(workbench.Reload(status), status, "isolate Pattern with bad Stage");

	const auto isolatedDraft = workbench.Get_Composition();
	const auto badPattern = EditorPattern(workbench, patternId);

	Require(
		!badPattern.strLoadError.empty() && badPattern.LogicOccurrences.empty() &&
			badPattern.strPreservedJson.find(referencedLogicId) != string::npos,
		"bad Stage fixture did not isolate the Pattern with its raw Logic reference");
	Require(
		!workbench.Delete_Logic(referencedLogicId, status) && !status.empty() &&
			workbench.Get_Composition() == isolatedDraft && !workbench.Is_Dirty() &&
			ReadText(sourcePath) == damagedBytes,
		"deleting a quarantined Pattern's Logic changed draft or source bytes");
	RequireEditorStep(
		workbench.Delete_Logic(unrelatedLogicId, status),
		status,
		"delete unrelated Logic while a Pattern is isolated");
	Require(
		workbench.Get_Composition().Logics.size() == isolatedDraft.Logics.size() - 1u &&
			std::none_of(
				workbench.Get_Composition().Logics.begin(),
				workbench.Get_Composition().Logics.end(),
				[&](const auto& logic)
				{
					return logic.strLogicId == unrelatedLogicId;
				}) &&
			EditorPattern(workbench, patternId) == badPattern && ReadText(sourcePath) == damagedBytes,
		"unrelated Logic deletion changed the isolated Pattern or saved source");
	RequireEditorRoundtrip(workbench);
	Require(
		EditorPattern(workbench, patternId) == badPattern,
		"saving an unrelated Logic deletion changed preserved Pattern JSON");

	// An unreadable reference list blocks definition deletion, not other edits or Save.
	string unresolvedBytes = damagedBytes;
	const size_t patternOffset = unresolvedBytes.find("\"patternId\": \"" + patternId + "\"");
	const size_t listOffset = unresolvedBytes.find("\"logicOccurrences\": [", patternOffset);
	const size_t listStart = unresolvedBytes.find('[', listOffset);
	size_t listEnd = string::npos;
	size_t arrayDepth = 0u;
	bool quoted = false, escaped = false;

	for (size_t i = listStart; i < unresolvedBytes.size(); ++i)
	{
		const char c = unresolvedBytes[i];

		if (quoted)
		{
			if (escaped)
			{
				escaped = false;
			}
			else if (c == '\\')
			{
				escaped = true;
			}
			else if (c == '"')
			{
				quoted = false;
			}

			continue;
		}

		if (c == '"')
		{
			quoted = true;
		}
		else if (c == '[')
		{
			++arrayDepth;
		}
		else if (c == ']' && --arrayDepth == 0u)
		{
			listEnd = i;
			break;
		}
	}

	Require(
		patternOffset != string::npos && listOffset != string::npos && listStart != string::npos &&
			listEnd != string::npos,
		"could not locate the scratch Logic reference list");
	unresolvedBytes.replace(listStart, listEnd - listStart + 1u, "{}");
	Require(WriteText(sourcePath, unresolvedBytes), "could not damage scratch Logic list");
	RequireEditorStep(workbench.Reload(status), status, "isolate unreadable Logic list");

	const auto unresolvedDraft = workbench.Get_Composition();
	const auto unresolvedPattern = EditorPattern(workbench, patternId);

	Require(
		!unresolvedPattern.strLoadError.empty() && !workbench.Delete_Logic(unrelatedLogicId, status) &&
			!status.empty() && workbench.Get_Composition() == unresolvedDraft && !workbench.Is_Dirty() &&
			ReadText(sourcePath) == unresolvedBytes,
		"unresolved Logic references allowed deletion or changed draft/source bytes");
	string additionalLogicId;

	RequireEditorStep(
		workbench.Create_Logic("Still editable result", "RESULT", additionalLogicId, status),
		status,
		"create Logic beside an unresolved Pattern");
	Require(
		workbench.Get_Composition().Logics.size() == unresolvedDraft.Logics.size() + 1u &&
			EditorPattern(workbench, patternId) == unresolvedPattern,
		"unresolved references blocked a normal edit or replaced preserved Pattern JSON");
	RequireEditorRoundtrip(workbench);
	Require(
		EditorPattern(workbench, patternId) == unresolvedPattern,
		"Save changed an unresolved Pattern's preserved JSON");

	Require(WriteText(sourcePath, validBytes), "could not restore valid Logic fixture");
	RequireEditorStep(workbench.Reload(status), status, "reload repaired Logic fixture");
	Require(
		workbench.Get_Composition() == validDraft,
		"Logic fixture did not recover after restoring its valid source");
	RequireEditorStep(
		workbench.Delete_LogicBox(patternId, boxId, status),
		status,
		"delete Logic box before its definition");
	RequireEditorStep(workbench.Delete_Logic(referencedLogicId, status), status, "delete unlinked Logic definition");
	Require(
		EditorPattern(workbench, patternId).LogicOccurrences.empty() &&
			EditorPattern(workbench, patternId).Stages == animationStages,
		"Logic deletion changed animation content or retained the removed box");
	RequireEditorRoundtrip(workbench);

	Require(WriteText(sourcePath, originalBytes), "could not restore pre-Logic scratch source");
	RequireEditorStep(workbench.Reload(status), status, "restore editor state after Logic tests");
	Require(
		workbench.Get_Composition() == originalDraft && !workbench.Is_Dirty() && ReadText(sourcePath) == originalBytes,
		"Logic tests changed the fixture for subsequent editor contracts");
}

// 호출 위치 · VerifyKoukuEditorRoundtrip
// 검사 조건 중 EditorPattern(workbench, patternId).WorldOccurrences == good.Patterns.back().WorldOccurrences가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyKoukuObjectPlacement(
	Client::CKoukuCompositionWorkbench& workbenchHost,
	Client::CKoukuCompositionEditor& workbench,
	const filesystem::path& sourcePath)
{
	using namespace Client;
	const auto original = workbench.Get_Composition();
	const auto originalBytes = ReadText(sourcePath);
	string status, patternId;

	RequireEditorStep(workbench.Select_ActorProfile("MN_RPCT_05", status), status, "select Object fixture owner");
	RequireEditorStep(
		workbench.Create_Pattern("Object placement fixture", "NORMAL", patternId, status),
		status,
		"create Object fixture");
	RequireEditorStep(
		workbench.Append_ActionAsStages(patternId, "MN_RPCT_05", 4219811u, status),
		status,
		"set Object lifetime");
	RequireEditorStep(
		workbench.Set_PatternAuthoringStatus(patternId, "PRODUCT", status),
		status,
		"admit Object fixture before placement editing");
	KOUKU_WORLD_SEQUENCE_RESOURCE card;
	card.strInstanceId = "world.object.instance.editor_fixture.card";
	card.strObjectResourceId = "world.object.editor_fixture.card";
	card.strDisplayName = "Card Idle";
	card.strObjectDisplayName = "Card";
	card.bDefaultMotion = true;
	card.bSupportsPlacement = true;
	card.iDurationMs = 1000u;

	auto joker = card;
	joker.strInstanceId = "world.object.instance.editor_fixture.joker_card";
	joker.strObjectResourceId = "world.object.editor_fixture.joker_card";
	joker.strDisplayName = "Joker Idle";
	joker.strObjectDisplayName = "Joker";

	auto hop = card;
	hop.strInstanceId = "world.object.instance.editor_fixture.card_hop";
	hop.bDefaultMotion = false;
	workbenchHost.Set_WorldSequenceResources({hop, card, joker}, "Object fixture");

	const auto beforeMissingAnchor = workbench.Get_Composition();

	Require(
		!workbench.Append_WorldObject(card.strObjectResourceId, status) &&
			workbench.Get_Composition() == beforeMissingAnchor,
		"Append without a player reference consumed IDs or changed the draft");
	KOUKU_SAYDON_WORLD_PLACEMENT seed;
	seed.Position = {10.0, 2.0, 30.0};
	workbenchHost.Set_WorldPlacementResolver(
		[&](auto& placement, auto&)
		{
			placement = seed;
			return true;
		});
	RequireEditorStep(workbench.Append_WorldObject(card.strObjectResourceId, status), status, "append Card Object");

	const auto first = EditorPattern(workbench, patternId).WorldOccurrences.back();
	seed.Position = {16.0, 2.0, 30.0};
	RequireEditorStep(
		workbench.Append_WorldObject(card.strObjectResourceId, status),
		status,
		"append second Card Object");
	RequireEditorStep(workbench.Append_WorldObject(joker.strObjectResourceId, status), status, "append Joker Object");

	const auto placed = EditorPattern(workbench, patternId).WorldOccurrences;

	Require(
		placed.size() == 3u && placed[0].strWorldId == placed[1].strWorldId &&
			placed[0].strOccurrenceId != placed[1].strOccurrenceId && placed[0].strWorldId != placed[2].strWorldId &&
			placed[0].Placement->Position == first.Placement->Position &&
			placed[1].Placement->Position == seed.Position && placed[0].iDurationMs == 4333u &&
			placed[1].iDurationMs == 4333u,
		"Object Append did not preserve independent placements or full Pattern lifetime");

	const auto& worlds = workbench.Get_Composition().Worlds;
	const auto definition =
		ranges::find(worlds, first.strWorldId, &Client::KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION::strWorldId);

	Require(
		definition != worlds.end() && definition->strObjectResourceId == card.strObjectResourceId &&
			definition->strSequenceInstanceId == card.strInstanceId && definition->strDisplayName == "Card",
		"Object Append selected a non-default state or lost parent identity");

	auto transform = *first.Placement;
	transform.Position = {40.0, 3.0, 70.0};
	transform.RotationDegrees = {15.0, 90.0, -20.0};
	transform.Scale = {2.0, 3.0, 4.0};
	RequireEditorStep(
		workbench.Set_WorldBoxPlacement(patternId, first.strOccurrenceId, transform, status),
		status,
		"edit one Card Transform");

	const auto& changed = EditorPattern(workbench, patternId).WorldOccurrences;

	Require(
		changed[0].Placement == transform && changed[1] == placed[1] && changed[2] == placed[2],
		"one Object Transform changed another card or its state");
	KOUKU_PRESENTATION_PREVIEW_REQUEST preview;

	Require(
		workbench.Consume_PresentationPreviewRequest(preview) && preview.WorldBoxes.size() == 3u &&
			preview.WorldBoxes[0].Placement == transform && preview.WorldBoxes[1].Placement == placed[1].Placement &&
			preview.WorldBoxes[0].strOccurrenceId == first.strOccurrenceId,
		"Append/Transform preview omitted another card or changed its exact identity");

	// An unrelated playing preview previously swallowed every placement request,
	// although the numeric draft and Save both changed successfully.
	for (const auto& previewId :
		 {string("unrelated.pattern"), patternId, string("preview.kouku.resource"), string("unrelated.bundle")})
	{
		KOUKU_PREVIEW_STATE state;
		state.bPlaying = true;
		state.bPaused = true;
		state.strPatternId = previewId;
		workbench.Set_PreviewState(state);
		transform.Position[0] += 1.0;
		RequireEditorStep(
			workbench.Set_WorldBoxPlacement(patternId, first.strOccurrenceId, transform, status),
			status,
			"move Card while another preview owns the clock");
		Require(
			workbench.Consume_PresentationPreviewRequest(preview) &&
				preview.strEditedOccurrenceId == first.strOccurrenceId && preview.WorldBoxes.size() == 3u &&
				preview.WorldBoxes[0].Placement == transform &&
				preview.WorldBoxes[1].Placement == placed[1].Placement &&
				!workbench.Consume_PresentationPreviewRequest(preview),
			"playing/paused preview swallowed or duplicated the Card position update");
	}

	workbench.Set_PreviewState({});

	const auto good = workbench.Get_Composition();

	Require(
		EditorPattern(workbench, patternId).strAuthoringStatus == "PRODUCT" &&
			std::find(good.PlayAllPatternIds.begin(), good.PlayAllPatternIds.end(), patternId) !=
				good.PlayAllPatternIds.end(),
		"valid Object Append/Transform removed an admitted Pattern from Product publication");
	transform.Scale[0] = 0.0;
	Require(
		!workbench.Set_WorldBoxPlacement(patternId, first.strOccurrenceId, transform, status) &&
			workbench.Get_Composition() == good,
		"invalid Object Transform changed the saved draft");
	RequireEditorRoundtrip(workbench);
	Require(
		EditorPattern(workbench, patternId).WorldOccurrences == good.Patterns.back().WorldOccurrences,
		"Map Transform changed during Save/Reload");
	workbenchHost.Set_WorldSequenceResources({}, {});
	workbenchHost.Set_WorldPlacementResolver({});
	Require(WriteText(sourcePath, originalBytes), "could not restore pre-Object fixture");
	RequireEditorStep(workbench.Reload(status), status, "restore editor after Object test");
	Require(workbench.Get_Composition() == original && !workbench.Is_Dirty(), "Object fixture leaked saved edits");
}

static bool Has_OneSecondOpeningAnimation(const Client::KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	return pattern.strLoadError.empty() && !pattern.Stages.empty() &&
		   !pattern.Stages.front().AnimationOccurrences.empty() &&
		   pattern.Stages.front().AnimationOccurrences.front().iPlayMs >= 1000u;
}

// 호출 위치 · Run_KoukuPreviewTransportContractTests
// 검사 조건 중 owner != source.Patterns.end()가 참인지 확인해 이 경로의 회귀를 검출한다.
template <typename ROW> static const ROW& Require_OriginalOccurrence(const vector<ROW>& rows, const string& id)
{
	const auto found = ranges::find(rows, id, &ROW::strOccurrenceId);

	Require(found != rows.end(), "duplicate lost an original occurrence");

	return *found;
}

static void VerifyKoukuAllLaneDuplicateContracts()
{
	using namespace Client;
	const auto sourceRoot = CProjectDataRoot::Get();

	const auto scratchRoot =
		filesystem::temp_directory_path() /
		("LostArkKoukuAllLaneDuplicate-" + to_string(GetCurrentProcessId()) + "-" + to_string(GetTickCount64()));
	SCOPED_TEST_DIRECTORY cleanup(scratchRoot);
	const auto dataRoot = scratchRoot / "Data";
	const auto relativeSource = filesystem::path("KoukuSaydon/KoukuSaydonComposition.json");
	const auto sourcePath = dataRoot / relativeSource;

	for (const char* profile : {"MN_RPCT_05", "MN_RPCT_06", "MN_RPCT_07", "MN_RPCZ_00"})
	{
		const auto relative =
			filesystem::path("Animation/Reference/KoukuSaydon") / (string(profile) + ".actionreference.json");

		Require(CopyFixture(sourceRoot / relative, dataRoot / relative), "could not copy all-lane action reference");
	}

	KOUKU_SAYDON_COMPOSITION_DOCUMENT source;
	string status;

	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Parse_Text(ReadText(sourceRoot / relativeSource), source, status),
		status,
		"parse all-lane fixture source");

	const auto owner = std::find_if(source.Patterns.begin(), source.Patterns.end(), Has_OneSecondOpeningAnimation);

	Require(owner != source.Patterns.end(), "all-lane fixture needs one finite authored animation");
	KOUKU_SAYDON_COMPOSITION_PATTERN pattern;
	pattern.strPatternId = owner->strPatternId;
	pattern.strActorProfileId = owner->strActorProfileId;
	pattern.strGateId = owner->strGateId;
	pattern.strTargetBossPlacementId = owner->strTargetBossPlacementId;
	pattern.strDisplayName = "Native all-lane segment";
	pattern.strAuthoringStatus = "DRAFT";
	pattern.strCategory = "NORMAL";

	const auto patternId = pattern.strPatternId;
	auto animation = owner->Stages.front().AnimationOccurrences.front();
	animation.iStartOffsetMs = 0u;
	animation.iPlayMs = 1000u;

	for (unsigned i = 0u; i < 3u; ++i)
	{
		auto stage = owner->Stages.front();
		const auto ordinal = to_string(pattern.iNextStageOrdinal++);
		stage.strStageId = "STAGE_" + ordinal;
		stage.strActionId = patternId + ".stage." + ordinal;
		stage.iDurationMs = 1000u;
		stage.bRetargetOnEnter = false;
		animation.strOccurrenceId = patternId + ".animation." + to_string(pattern.iNextAnimationOrdinal++);
		stage.AnimationOccurrences = {animation};
		pattern.Stages.push_back(stage);
	}

	source.Patterns.clear();
	source.Folders.clear();
	source.Bundles.clear();
	source.PlayAllPatternIds.clear();
	source.PatternFlows.clear();
	source.Logics.clear();
	source.Summons.clear();
	source.Worlds.clear();
	source.SceneProfiles.clear();
	source.PresentationResources.clear();

	const array<KOUKU_SAYDON_PRESENTATION_KIND, 5u> kinds = {
		KOUKU_SAYDON_PRESENTATION_KIND::EFFECT,
		KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER,
		KOUKU_SAYDON_PRESENTATION_KIND::SOUND,
		KOUKU_SAYDON_PRESENTATION_KIND::CAMERA,
		KOUKU_SAYDON_PRESENTATION_KIND::LIGHT};
	const array<uint32_t, 5u> starts = {100u, 250u, 500u, 50u, 400u};
	const array<uint32_t, 5u> lengths = {700u, 300u, 150u, 800u, 350u};

	// 판단 1. 타임라인의 각 종류마다 복제 표본을 따로 만든다. 애니메이션만 복사되고 다른 레인의 소유 연결이 빠지는 회귀도 드러나게 한다.
	for (size_t i = 0u; i < kinds.size(); ++i)
	{
		KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE resource;
		resource.strResourceId = "koukusaydon.g1.presentation." + to_string(source.iNextPresentationResourceOrdinal++);
		resource.strDisplayName = "Native lane " + to_string(i);
		resource.eKind = kinds[i];
		resource.strAssetId =
			i == 1u ? "" : (i == 2u ? "Sound/Native/duplicate.wav" : "native.duplicate.asset." + to_string(i));

		if (i == 4u)
		{
			resource.strResourceKind.clear();
		}

		source.PresentationResources.push_back(resource);
		KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE box;
		box.strOccurrenceId = patternId + ".presentation." + to_string(pattern.iNextPresentationOccurrenceOrdinal++);
		box.strResourceId = resource.strResourceId;
		box.iStartMs = starts[i];
		box.iDurationMs = lengths[i];
		box.Transform.PositionOffset = {.25, -.5, 1.5};
		box.Transform.RotationDegrees = {0., 15., 0.};

		if (i != 4u)
		{
			box.Transform.Scale = {.75, 1.25, 1.5};
		}

		if (i == 1u)
		{
			box.Card.strRegionId = "native.duplicate.region";
		}

		pattern.PresentationOccurrences.push_back(box);
	}

	KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION world;
	world.strWorldId = "koukusaydon.g1.world." + to_string(source.iNextWorldOrdinal++);
	world.strDisplayName = "Native placed card";
	world.strSequenceInstanceId = "native.duplicate.world";
	world.strCompanionEffectResourceId = source.PresentationResources.front().strResourceId;
	source.Worlds.push_back(world);
	KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE worldBox;
	worldBox.strOccurrenceId = patternId + ".world." + to_string(pattern.iNextWorldOccurrenceOrdinal++);
	worldBox.strWorldId = world.strWorldId;
	worldBox.iStartMs = 100u;
	worldBox.iDurationMs = 700u;
	worldBox.fPlaybackSpeed = .75f;
	worldBox.Placement = KOUKU_SAYDON_WORLD_PLACEMENT{{3., 4., 5.}, {0., 35., 0.}, {.5, 1.5, 2.}};
	pattern.WorldOccurrences.push_back(worldBox);
	pattern.PresentationOccurrences.front().Anchor.strWorldOccurrenceId = worldBox.strOccurrenceId;

	auto persistentWorld = worldBox;
	persistentWorld.strOccurrenceId = patternId + ".world." + to_string(pattern.iNextWorldOccurrenceOrdinal++);
	persistentWorld.iStartMs = 0u;
	persistentWorld.iDurationMs = 3000u;
	pattern.WorldOccurrences.push_back(persistentWorld);
	KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION summon;
	summon.strSummonId = "koukusaydon.g1.summon." + to_string(source.iNextSummonOrdinal++);
	summon.strDisplayName = "Native summon";
	source.Summons.push_back(summon);
	pattern.SummonOccurrences.push_back(
		{patternId + ".summon." + to_string(pattern.iNextSummonOccurrenceOrdinal++), summon.strSummonId, 300u, 200u});
	KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_DEFINITION scene;
	scene.strSceneProfileId = "koukusaydon.g1.sceneprofile." + to_string(source.iNextSceneProfileOrdinal++);
	scene.strDisplayName = "Native scene";
	scene.strRenderingProfileId = "native.duplicate.scene";
	source.SceneProfiles.push_back(scene);
	pattern.SceneProfileOccurrences.push_back(
		{patternId + ".sceneprofile." + to_string(pattern.iNextSceneProfileOccurrenceOrdinal++),
		 scene.strSceneProfileId,
		 350u,
		 400u,
		 75u});

	const auto addLogic = [&](const char* type, const char* name)
	{
		KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION logic;
		logic.strLogicId = "koukusaydon.g1.logic." + to_string(source.iNextLogicOrdinal++);
		logic.strLogicType = type;
		logic.strDisplayName = name;
		return logic;
	};
	auto trigger = addLogic("TRIGGER", "Native contact");
	trigger.strTriggerKind = "OBJECT_CONTACT";
	trigger.Attachment.fTargetRadiusM = 1.25;
	trigger.BossMovement.TargetWorldOccurrenceIds = {worldBox.strOccurrenceId};

	auto motion = addLogic("RESULT", "Native card motion");
	motion.strOutcomeKind = "PLAY_CONTACT_WORLD_OBJECT_MOTION";
	motion.Contact.ContactMotions = {{worldBox.strOccurrenceId, "native.duplicate.card.flip"}};

	auto master = addLogic("DURATION", "Native persistent deadline");
	master.strJudgementKind = "EXTERNAL_SIGNAL";

	auto wipe = addLogic("RESULT", "Native delayed wipe");
	wipe.strOutcomeKind = "INSTANT_DEATH";
	KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE contactBox, masterBox, wipeBox;
	contactBox.strOccurrenceId = patternId + ".logic." + to_string(pattern.iNextLogicOccurrenceOrdinal++);
	contactBox.strLogicId = trigger.strLogicId;
	contactBox.iStartMs = 250u;
	contactBox.iDurationMs = 300u;
	masterBox.strOccurrenceId = patternId + ".logic." + to_string(pattern.iNextLogicOccurrenceOrdinal++);
	masterBox.strLogicId = master.strLogicId;
	masterBox.iDurationMs = 3000u;
	masterBox.OnTimeoutLogicIds = {wipe.strLogicId};
	wipeBox.strOccurrenceId = patternId + ".logic." + to_string(pattern.iNextLogicOccurrenceOrdinal++);
	wipeBox.strLogicId = wipe.strLogicId;
	wipeBox.iStartMs = 2200u;
	wipeBox.iDurationMs = 100u;

	auto signal = addLogic("RESULT", "Native exact completion");
	signal.strOutcomeKind = "COMPLETE_LOGIC_WINDOW";
	signal.BossMovement.strTargetLogicOccurrenceId = masterBox.strOccurrenceId;
	signal.Contact.strContactTargetWorldOccurrenceId = worldBox.strOccurrenceId;
	contactBox.OnSuccessLogicIds = {motion.strLogicId, signal.strLogicId};
	source.Logics = {trigger, motion, master, wipe, signal};
	pattern.LogicOccurrences = {contactBox, masterBox, wipeBox};
	pattern.PresentationOccurrences[1].Anchor.strLogicOccurrenceId = contactBox.strOccurrenceId;
	source.Patterns.push_back(pattern);
	SCOPED_ENVIRONMENT_VARIABLE environment(L"LOSTARK_PROJECT_DATA_ROOT");

	Require(environment.Set(dataRoot), "could not select all-lane scratch root");
	CKoukuCompositionWorkbench workbenchHost;
	auto& workbench = workbenchHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);
	const auto reset = [&](const KOUKU_SAYDON_COMPOSITION_DOCUMENT& fixture)
	{
		Require(
			WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(fixture)),
			"could not write all-lane fixture");
		RequireEditorStep(workbench.Reload(status), status, "reload all-lane fixture");
		RequireEditorStep(
			EditorPattern(workbench, patternId).strLoadError.empty(),
			EditorPattern(workbench, patternId).strLoadError,
			"admit all-lane fixture without quarantine");
	};
	const auto findLogic = [&](const string& id) -> const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION&
	{
		const auto& rows = workbench.Get_Composition().Logics;
		const auto found = ranges::find(rows, id, &Client::KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION::strLogicId);

		Require(found != rows.end(), "duplicate lost a Logic definition");
		return *found;
	};
	vector<string> laneSelection = {
		pattern.SummonOccurrences.front().strOccurrenceId,
		pattern.SceneProfileOccurrences.front().strOccurrenceId};

	for (const auto& box : pattern.PresentationOccurrences)
	{
		laneSelection.push_back(box.strOccurrenceId);
	}

	laneSelection.push_back(
		pattern.PresentationOccurrences.front().strOccurrenceId); // Repeated selection consumes no extra ID.
	const auto verifyLaneCopies = [&](const uint32_t delta, const bool spliced)
	{
		const auto& actual = EditorPattern(workbench, patternId);

		Require(
			actual.PresentationOccurrences.size() == 10u && actual.LogicOccurrences.size() == 4u &&
				actual.WorldOccurrences.size() == 3u && actual.SummonOccurrences.size() == 2u &&
				actual.SceneProfileOccurrences.size() == 2u,
			"selection closure lost a lane, cloned the persistent owner, or duplicated a repeated ID");

		const auto copiedWorld = std::find_if(
			actual.WorldOccurrences.begin(),
			actual.WorldOccurrences.end(),
			[&](const auto& row)
			{
				return row.iStartMs == worldBox.iStartMs + delta;
			});
		const auto copiedContact = std::find_if(
			actual.LogicOccurrences.begin(),
			actual.LogicOccurrences.end(),
			[&](const auto& row)
			{
				return row.iStartMs == contactBox.iStartMs + delta;
			});

		Require(
			copiedWorld != actual.WorldOccurrences.end() && copiedContact != actual.LogicOccurrences.end(),
			"dependency closure did not copy World and Collider Logic");

		auto expectedWorld = worldBox;
		expectedWorld.strOccurrenceId = copiedWorld->strOccurrenceId;
		expectedWorld.iStartMs += delta;
		Require(
			*copiedWorld == expectedWorld && copiedWorld->strOccurrenceId != worldBox.strOccurrenceId,
			"World copy lost placement, speed, window or stable identity");

		for (const auto& original : pattern.PresentationOccurrences)
		{
			Require(
				Require_OriginalOccurrence(actual.PresentationOccurrences, original.strOccurrenceId) == original,
				"duplicate retuned an original presentation box");

			const auto copied = std::find_if(
				actual.PresentationOccurrences.begin(),
				actual.PresentationOccurrences.end(),
				[&](const auto& row)
				{
					return row.strResourceId == original.strResourceId && row.iStartMs == original.iStartMs + delta;
				});

			Require(
				copied != actual.PresentationOccurrences.end() && copied->strOccurrenceId != original.strOccurrenceId,
				"one of the five presentation lanes did not receive a fresh occurrence");

			auto expected = original;
			expected.strOccurrenceId = copied->strOccurrenceId;
			expected.iStartMs += delta;

			if (!expected.Anchor.strWorldOccurrenceId.empty())
			{
				expected.Anchor.strWorldOccurrenceId = copiedWorld->strOccurrenceId;
			}

			if (!expected.Anchor.strLogicOccurrenceId.empty())
			{
				expected.Anchor.strLogicOccurrenceId = copiedContact->strOccurrenceId;
			}

			if (!expected.Card.strRegionId.empty())
			{
				Require(
					!copied->Card.strRegionId.empty() && copied->Card.strRegionId != expected.Card.strRegionId,
					"Collider copy reused its region ID");
				expected.Card.strRegionId = copied->Card.strRegionId;
			}

			Require(*copied == expected, "copied presentation lost relative time, P/R/S, fades or its remapped owner");
		}

		auto expectedSummon = pattern.SummonOccurrences.front();
		expectedSummon.iStartMs += delta;

		const auto& copiedSummon = actual.SummonOccurrences.back();
		expectedSummon.strOccurrenceId = copiedSummon.strOccurrenceId;
		Require(
			copiedSummon == expectedSummon &&
				copiedSummon.strOccurrenceId != pattern.SummonOccurrences.front().strOccurrenceId,
			"Summon copy lost its resource or lifetime");

		auto expectedScene = pattern.SceneProfileOccurrences.front();
		expectedScene.iStartMs += delta;

		const auto& copiedScene = actual.SceneProfileOccurrences.back();
		expectedScene.strOccurrenceId = copiedScene.strOccurrenceId;
		Require(
			copiedScene == expectedScene &&
				copiedScene.strOccurrenceId != pattern.SceneProfileOccurrences.front().strOccurrenceId,
			"Scene copy lost its profile, blend or relative time");
		Require(
			Require_OriginalOccurrence(actual.LogicOccurrences, contactBox.strOccurrenceId) == contactBox &&
				Require_OriginalOccurrence(actual.WorldOccurrences, worldBox.strOccurrenceId) == worldBox,
			"copy-on-write changed the original linked pair");

		auto expectedMaster = masterBox;
		auto expectedPersistent = persistentWorld;
		auto expectedWipe = wipeBox;

		if (spliced)
		{
			expectedMaster.iDurationMs += delta;
			expectedPersistent.iDurationMs += delta;
			expectedWipe.iStartMs += delta;
		}

		Require(
			Require_OriginalOccurrence(actual.LogicOccurrences, masterBox.strOccurrenceId) == expectedMaster &&
				Require_OriginalOccurrence(actual.LogicOccurrences, wipeBox.strOccurrenceId) == expectedWipe &&
				Require_OriginalOccurrence(actual.WorldOccurrences, persistentWorld.strOccurrenceId) ==
					expectedPersistent,
			"segment insertion did not stretch the persistent deadline/World and delay the original wipe exactly once");

		for (const auto& original : source.Logics)
		{
			Require(
				findLogic(original.strLogicId) == original,
				"copy-on-write modified a shared original Logic definition");
		}

		const auto& copiedTrigger = findLogic(copiedContact->strLogicId);
		auto expectedTrigger = trigger;
		expectedTrigger.strLogicId = copiedTrigger.strLogicId;
		expectedTrigger.strDisplayName = copiedTrigger.strDisplayName;
		expectedTrigger.BossMovement.TargetWorldOccurrenceIds = {copiedWorld->strOccurrenceId};
		Require(
			copiedTrigger == expectedTrigger && copiedTrigger.strLogicId != trigger.strLogicId,
			"copied Contact did not isolate its selected World target");
		Require(copiedContact->OnSuccessLogicIds.size() == 2u, "copied Contact lost its ordered outcomes");

		auto expectedContact = contactBox;
		expectedContact.strOccurrenceId = copiedContact->strOccurrenceId;
		expectedContact.strLogicId = copiedContact->strLogicId;
		expectedContact.iStartMs += delta;
		expectedContact.OnSuccessLogicIds = copiedContact->OnSuccessLogicIds;
		Require(
			*copiedContact == expectedContact && copiedContact->strOccurrenceId != contactBox.strOccurrenceId,
			"copied Logic lost its window, enabled state or occurrence identity");

		const auto& copiedMotion = findLogic(copiedContact->OnSuccessLogicIds[0]);
		auto expectedMotion = motion;
		expectedMotion.strLogicId = copiedMotion.strLogicId;
		expectedMotion.strDisplayName = copiedMotion.strDisplayName;
		expectedMotion.Contact.ContactMotions.front().strTargetWorldOccurrenceId = copiedWorld->strOccurrenceId;

		const auto& copiedSignal = findLogic(copiedContact->OnSuccessLogicIds[1]);
		auto expectedSignal = signal;
		expectedSignal.strLogicId = copiedSignal.strLogicId;
		expectedSignal.strDisplayName = copiedSignal.strDisplayName;
		expectedSignal.Contact.strContactTargetWorldOccurrenceId = copiedWorld->strOccurrenceId;
		Require(
			copiedMotion == expectedMotion && copiedSignal == expectedSignal &&
				copiedMotion.strLogicId != motion.strLogicId && copiedSignal.strLogicId != signal.strLogicId,
			"copied outcomes lost their exact card or rewired the unselected persistent master");
		Require(
			workbench.Get_Composition().PresentationResources == source.PresentationResources &&
				workbench.Get_Composition().Worlds == source.Worlds &&
				workbench.Get_Composition().Summons == source.Summons &&
				workbench.Get_Composition().SceneProfiles == source.SceneProfiles,
			"segment duplication cloned or modified reusable resource definitions");
	};

	reset(source);

	auto mixedSelection = laneSelection;
	mixedSelection.push_back(pattern.Stages.front().AnimationOccurrences.front().strOccurrenceId);
	RequireEditorStep(
		workbench.Duplicate_TimelineSelection(
			patternId,
			{pattern.Stages.front().strStageId, pattern.Stages.front().strStageId},
			mixedSelection,
			status),
		status,
		"duplicate one mixed segment with linked-lane closure");

	const auto mixed = EditorPattern(workbench, patternId);

	Require(
		mixed.Stages.size() == 4u && mixed.Stages[0] == pattern.Stages[0] && mixed.Stages[2] == pattern.Stages[1] &&
			mixed.Stages[3] == pattern.Stages[2],
		"mixed segment did not insert once after the selected owner or altered later Stage content");

	auto expectedStage = pattern.Stages.front();
	expectedStage.strStageId = mixed.Stages[1].strStageId;
	expectedStage.strActionId = mixed.Stages[1].strActionId;
	expectedStage.AnimationOccurrences.front().strOccurrenceId =
		mixed.Stages[1].AnimationOccurrences.front().strOccurrenceId;
	Require(
		mixed.Stages[1] == expectedStage && mixed.iNextStageOrdinal == pattern.iNextStageOrdinal + 1u &&
			mixed.iNextAnimationOrdinal == pattern.iNextAnimationOrdinal + 1u,
		"selected Stage plus selected child duplicated its animation twice or lost its source clip");
	verifyLaneCopies(1000u, true);
	RequireEditorRoundtrip(workbench);
	reset(source);
	RequireEditorStep(
		workbench.Duplicate_TimelineSelection(patternId, {}, laneSelection, status),
		status,
		"duplicate lane-only envelope next to itself");
	Require(
		EditorPattern(workbench, patternId).Stages == pattern.Stages,
		"lane-only duplication spliced the Stage timeline");
	verifyLaneCopies(800u, false);
	RequireEditorRoundtrip(workbench);

	auto logicOnly = source;

	for (auto& definition : logicOnly.Logics)
	{
		if (definition.strLogicId == trigger.strLogicId)
		{
			definition.BossMovement.TargetWorldOccurrenceIds = {persistentWorld.strOccurrenceId};
		}

		if (definition.strLogicId == motion.strLogicId)
		{
			definition.Contact.ContactMotions.front().strTargetWorldOccurrenceId = persistentWorld.strOccurrenceId;
		}

		if (definition.strLogicId == signal.strLogicId)
		{
			definition.Contact.strContactTargetWorldOccurrenceId = persistentWorld.strOccurrenceId;
		}
	}

	auto& logicPattern = logicOnly.Patterns.front();
	auto secondLinkedCollider = pattern.PresentationOccurrences[1];
	secondLinkedCollider.strOccurrenceId =
		patternId + ".presentation." + to_string(logicPattern.iNextPresentationOccurrenceOrdinal++);
	secondLinkedCollider.Card.strRegionId = "native.duplicate.second.region";
	secondLinkedCollider.Transform.PositionOffset[0] = 1.75;
	logicPattern.PresentationOccurrences.push_back(secondLinkedCollider);
	reset(logicOnly);
	RequireEditorStep(
		workbench.Duplicate_TimelineSelection(patternId, {}, {contactBox.strOccurrenceId}, status),
		status,
		"duplicate a Logic selection with every linked Collider");

	const auto logicCopy = EditorPattern(workbench, patternId);
	const auto copiedWindow = std::find_if(
		logicCopy.LogicOccurrences.begin(),
		logicCopy.LogicOccurrences.end(),
		[&](const auto& row)
		{
			return row.strOccurrenceId != contactBox.strOccurrenceId && row.strLogicId == contactBox.strLogicId &&
				   row.iStartMs == 550u && row.iDurationMs == 300u;
		});

	Require(
		copiedWindow != logicCopy.LogicOccurrences.end() && logicCopy.LogicOccurrences.size() == 4u &&
			logicCopy.PresentationOccurrences.size() == 8u && logicCopy.Stages == pattern.Stages &&
			logicCopy.WorldOccurrences == pattern.WorldOccurrences &&
			workbench.Get_Composition().Logics == logicOnly.Logics &&
			Require_OriginalOccurrence(logicCopy.LogicOccurrences, masterBox.strOccurrenceId) == masterBox &&
			Require_OriginalOccurrence(logicCopy.LogicOccurrences, wipeBox.strOccurrenceId) == wipeBox,
		"Logic-only closure lost a Collider, cloned shared targets/outcomes or moved the original master/wipe");

	for (const auto& original : {pattern.PresentationOccurrences[1], secondLinkedCollider})
	{
		Require(
			Require_OriginalOccurrence(logicCopy.PresentationOccurrences, original.strOccurrenceId) == original,
			"Logic-only closure altered an original Collider");

		const auto copied = std::find_if(
			logicCopy.PresentationOccurrences.begin(),
			logicCopy.PresentationOccurrences.end(),
			[&](const auto& row)
			{
				return row.Anchor.strLogicOccurrenceId == copiedWindow->strOccurrenceId &&
					   row.Transform.PositionOffset == original.Transform.PositionOffset;
			});

		Require(
			copied != logicCopy.PresentationOccurrences.end() && copied->strOccurrenceId != original.strOccurrenceId &&
				!copied->Card.strRegionId.empty() && copied->Card.strRegionId != original.Card.strRegionId,
			"Logic-only copy did not give each Collider its own IDs and copied owner");

		auto expected = original;
		expected.strOccurrenceId = copied->strOccurrenceId;
		expected.Card.strRegionId = copied->Card.strRegionId;
		expected.Anchor.strLogicOccurrenceId = copiedWindow->strOccurrenceId;
		expected.iStartMs = 550u;
		Require(*copied == expected, "Logic-only copy changed a linked Collider's geometry or resource");
	}

	RequireEditorRoundtrip(workbench);
	reset(source);

	auto lateCamera = pattern.PresentationOccurrences[3];
	lateCamera.iStartMs = 2200u;
	lateCamera.iDurationMs = 700u;
	RequireEditorStep(
		workbench.Set_PresentationBox(patternId, lateCamera, status),
		status,
		"place a late camera for lane-only extension");
	RequireEditorStep(
		workbench.Duplicate_TimelineSelection(patternId, {}, {lateCamera.strOccurrenceId}, status),
		status,
		"extend only the final Stage for an adjacent lane copy");

	const auto extended = EditorPattern(workbench, patternId);

	Require(
		extended.Stages.size() == 3u && extended.Stages[0] == pattern.Stages[0] &&
			extended.Stages[1] == pattern.Stages[1] && extended.Stages.back().iDurationMs == 1600u &&
			Require_OriginalOccurrence(extended.LogicOccurrences, wipeBox.strOccurrenceId) == wipeBox,
		"lane-only tail extension moved an original event or earlier Stage");
	Require(
		std::any_of(
			extended.PresentationOccurrences.begin(),
			extended.PresentationOccurrences.end(),
			[&](const auto& row)
			{
				return row.strResourceId == lateCamera.strResourceId &&
					   row.strOccurrenceId != lateCamera.strOccurrenceId && row.iStartMs == 2900u &&
					   row.iDurationMs == 700u;
			}),
		"lane-only copy did not start exactly at its source endpoint");
	RequireEditorRoundtrip(workbench);

	const auto reject = [&](const vector<string>& stages, const vector<string>& boxes, const char* message)
	{
		const auto before = workbench.Get_Composition();
		const auto generation = workbench.Get_DraftGeneration();
		const auto dirty = workbench.Is_Dirty();
		const auto bytes = ReadText(sourcePath);

		Require(
			!workbench.Duplicate_TimelineSelection(patternId, stages, boxes, status) && !status.empty() &&
				workbench.Get_Composition() == before && workbench.Get_DraftGeneration() == generation &&
				workbench.Is_Dirty() == dirty && ReadText(sourcePath) == bytes,
			message);
	};

	reset(source);
	reject(
		{pattern.Stages.front().strStageId},
		{pattern.PresentationOccurrences.front().strOccurrenceId, "MISSING_OCCURRENCE"},
		"invalid generic occurrence partially committed a mixed copy");
	reject({}, {pattern.Stages.front().strStageId}, "generic occurrence selection accepted a Stage ID");
	RequireEditorStep(
		workbench.Set_PatternDuration(patternId, 600000u, status),
		status,
		"fill the bounded authoring timeline");
	RequireEditorRoundtrip(workbench);
	reject(
		{pattern.Stages.front().strStageId},
		mixedSelection,
		"mixed time overflow changed source, dirty state, generation or ordinals");

	auto exhausted = source;
	exhausted.iNextLogicOrdinal = 1000000u;
	reset(exhausted);
	reject(
		{pattern.Stages.front().strStageId},
		mixedSelection,
		"copy-on-write Logic ordinal exhaustion partially inserted a segment");
	exhausted = source;
	exhausted.Patterns.front().iNextPresentationOccurrenceOrdinal = 1000000u;
	reset(exhausted);
	reject(
		{pattern.Stages.front().strStageId},
		mixedSelection,
		"presentation ordinal exhaustion partially inserted a segment");

	// Parent Loop owns a complete cycle; Motion LOOP remains local to each
	// WORLD box. Exercise the actual command and saved canonical document.
	auto parentSource = source;
	KOUKU_SAYDON_COMPOSITION_FOLDER cycleFolder;
	cycleFolder.strFolderId = "koukusaydon.folder." + to_string(parentSource.iNextFolderOrdinal++);
	cycleFolder.strGateId = pattern.strGateId;
	cycleFolder.strDisplayName = "Native repeating Parent";
	cycleFolder.strTimelinePatternId = patternId;
	parentSource.Folders.push_back(cycleFolder);
	parentSource.Patterns.front().strFolderId = cycleFolder.strFolderId;
	parentSource.Patterns.front().iDurationMs = 3000u;
	reset(parentSource);

	const auto rejectCycle = [&](const string& id, const uint32_t window)
	{
		const auto before = workbench.Get_Composition();
		const auto generation = workbench.Get_DraftGeneration();
		const auto dirty = workbench.Is_Dirty();
		const auto bytes = ReadText(sourcePath);
		string output = "unchanged";

		Require(
			!workbench.Repeat_ParentCycle(id, window, output, status) && !status.empty() && output == "unchanged" &&
				workbench.Get_Composition() == before && workbench.Get_DraftGeneration() == generation &&
				workbench.Is_Dirty() == dirty && ReadText(sourcePath) == bytes,
			"rejected Parent Loop changed draft, ordinals, output or source");
	};

	rejectCycle("missing.parent", 6000u);
	rejectCycle(patternId, 0u);
	rejectCycle(patternId, 2999u);
	rejectCycle(patternId, 600001u);
	rejectCycle(patternId, 600000u); // Expanded Stage/repetition capacity.
	string cycleId;
	const auto beforeCycleBytes = ReadText(sourcePath);
	auto pendingCycleEffect = EditorPattern(workbench, patternId).PresentationOccurrences.front();
	pendingCycleEffect.Transform.PositionOffset = {7.0, 8.0, 9.0};
	RequireEditorStep(
		workbench.Request_PresentationGeometryPreview(patternId, pendingCycleEffect, status),
		status,
		"stage unsaved Parent Effect placement");
	Require(
		EditorPattern(workbench, patternId).PresentationOccurrences.front().Transform.PositionOffset !=
			pendingCycleEffect.Transform.PositionOffset,
		"pending cycle fixture bypassed geometry staging");
	rejectCycle(patternId, 600000u);
	RequireEditorStep(
		workbench.Repeat_ParentCycle(patternId, 6500u, cycleId, status),
		status,
		"repeat all Parent lanes as one cycle");

	const auto& parentCycle = EditorPattern(workbench, patternId);
	const auto& cycle = EditorPattern(workbench, cycleId);

	Require(
		ReadText(sourcePath) == beforeCycleBytes && workbench.Is_Dirty() &&
			parentCycle.PatternOccurrences.size() == 1u &&
			parentCycle.PatternOccurrences.front().strPatternId == cycleId &&
			parentCycle.PatternOccurrences.front().bRepeat && parentCycle.PatternOccurrences.front().iStartMs == 0u &&
			parentCycle.PatternOccurrences.front().iDurationMs == 6500u && parentCycle.iDurationMs == 6500u &&
			parentCycle.Stages.empty() && parentCycle.WorldOccurrences.empty() &&
			parentCycle.PresentationOccurrences.empty() && parentCycle.LogicOccurrences.empty() &&
			parentCycle.SummonOccurrences.empty() && parentCycle.SceneProfileOccurrences.empty(),
		"Parent Loop did not move the entire cycle into one repeating reference or saved without user Save");
	Require(
		cycle.iDurationMs == 3000u && cycle.PatternOccurrences.empty() && cycle.Stages.size() == 3u &&
			cycle.WorldOccurrences.size() == 2u && cycle.PresentationOccurrences.size() == 5u &&
			cycle.LogicOccurrences.size() == 3u && cycle.SummonOccurrences.size() == 1u &&
			cycle.SceneProfileOccurrences.size() == 1u,
		"new cycle omitted a lane or changed its authored lifetime");
	Require(
		cycle.PresentationOccurrences.front().Transform.PositionOffset == pendingCycleEffect.Transform.PositionOffset,
		"Parent Loop lost the current unsaved Effect placement");

	for (size_t i = 0; i < pattern.WorldOccurrences.size(); ++i)
	{
		auto expected = pattern.WorldOccurrences[i];
		expected.strOccurrenceId = cycle.WorldOccurrences[i].strOccurrenceId;
		Require(
			expected == cycle.WorldOccurrences[i] && expected.strOccurrenceId.starts_with(cycleId + ".world."),
			"cycle World copy changed Motion, placement, speed or timing");
	}

	const auto& cycleContact = cycle.LogicOccurrences.front();

	Require(
		cycle.PresentationOccurrences.front().Anchor.strWorldOccurrenceId ==
				cycle.WorldOccurrences.front().strOccurrenceId &&
			cycle.PresentationOccurrences[1].Anchor.strLogicOccurrenceId == cycleContact.strOccurrenceId &&
			findLogic(cycleContact.strLogicId).BossMovement.TargetWorldOccurrenceIds ==
				vector<string>{cycle.WorldOccurrences.front().strOccurrenceId} &&
			findLogic(cycleContact.OnSuccessLogicIds[0]).Contact.ContactMotions.front().strTargetWorldOccurrenceId ==
				cycle.WorldOccurrences.front().strOccurrenceId &&
			findLogic(cycleContact.OnSuccessLogicIds[1]).BossMovement.strTargetLogicOccurrenceId ==
				cycle.LogicOccurrences[1].strOccurrenceId &&
			findLogic(cycleContact.OnSuccessLogicIds[1]).Contact.strContactTargetWorldOccurrenceId ==
				cycle.WorldOccurrences.front().strOccurrenceId,
		"cycle Effect, Collider or exact Logic target retained the old Parent occurrence");

	for (const auto& originalLogic : source.Logics)
	{
		Require(findLogic(originalLogic.strLogicId) == originalLogic, "Parent Loop rewrote a shared Logic definition");
	}

	KOUKU_SAYDON_COMPOSITION_DOCUMENT repeated;

	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Try_ExpandPatternDocument(
			workbench.Get_Composition(),
			patternId,
			repeated,
			status),
		status,
		"expand complete and partial Parent cycles");

	const auto repeatOwner =
		ranges::find(repeated.Patterns, patternId, &Client::KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);

	Require(
		repeatOwner != repeated.Patterns.end() && repeatOwner->WorldOccurrences.size() == 6u &&
			repeatOwner->WorldOccurrences[0].iStartMs == 100u && repeatOwner->WorldOccurrences[2].iStartMs == 3100u &&
			repeatOwner->WorldOccurrences[4].iStartMs == 6100u && repeatOwner->WorldOccurrences[4].iDurationMs == 400u,
		"Parent Loop did not restart all Worlds together or cancel its partial final cycle");
	RequireEditorRoundtrip(workbench);

	const auto loopBoxId = EditorPattern(workbench, patternId).PatternOccurrences.front().strOccurrenceId;

	RequireEditorStep(
		workbench.Set_PatternBoxWindow(patternId, loopBoxId, 0u, 6000u, true, status),
		status,
		"edit saved Parent repeat window");
	RequireEditorRoundtrip(workbench);

	// A Parent already containing a reusable child is flattened once, so the
	// resulting cycle stays within the existing non-nested runtime contract.
	auto childSource = source;
	cycleFolder.strTimelinePatternId.clear();
	childSource.Folders.push_back(cycleFolder);
	childSource.iNextFolderOrdinal = parentSource.iNextFolderOrdinal;
	reset(childSource);

	const auto originalChild = EditorPattern(workbench, patternId);

	RequireEditorStep(
		workbench.Append_PatternBox(cycleFolder.strFolderId, patternId, 0u, 3000u, status),
		status,
		"create Parent around an existing complete child");

	const auto newParentId = workbench.Get_SelectedPatternId();

	RequireEditorStep(
		workbench.Set_PatternDuration(newParentId, 3000u, status),
		status,
		"set one child cycle duration");
	// 새로 만든 순차 Parent는 자식별 Server 실행 상태를 보존하므로 반복 윈도우를 금지한다.
	Require(EditorPattern(workbench, newParentId).bPlayChildrenSequentially, "new Parent lost sequential playback");
	rejectCycle(newParentId, 6000u);
	RequireEditorRoundtrip(workbench);

	// 편집기가 계속 지원하는 기존 윈도우형 Parent는 같은 자식을 한 번 펼치고 반복할 수 있다.
	auto windowedSource = workbench.Get_Composition();

	for (auto& parent : windowedSource.Patterns)
	{
		if (parent.strPatternId == newParentId)
		{
			parent.bPlayChildrenSequentially = false;
		}
	}

	reset(windowedSource);
	RequireEditorStep(
		workbench.Repeat_ParentCycle(newParentId, 6000u, cycleId, status),
		status,
		"repeat a Parent containing an existing child");
	Require(
		EditorPattern(workbench, patternId) == originalChild &&
			EditorPattern(workbench, cycleId).PatternOccurrences.empty() &&
			EditorPattern(workbench, cycleId).WorldOccurrences.size() == 2u &&
			EditorPattern(workbench, cycleId).PresentationOccurrences.size() == 5u,
		"repeating Parent changed its shared child or retained a forbidden nested reference");
	RequireEditorRoundtrip(workbench);
}

static bool Has_OpeningAnimation(const Client::KOUKU_SAYDON_COMPOSITION_PATTERN& row)
{
	return row.strLoadError.empty() && !row.Stages.empty() && !row.Stages.front().AnimationOccurrences.empty();
}

// 대표 호출 위치 · Run_KoukuColliderGroupContractTests
// 검사 조건 중 owner != source.Patterns.end()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyKoukuColliderSelectionGroups(const bool duplicateOnly = false)
{
	using namespace Client;
	const auto sourceRoot = CProjectDataRoot::Get();

	const auto scratchRoot =
		filesystem::temp_directory_path() /
		("LostArkKoukuColliderGroups-" + to_string(GetCurrentProcessId()) + "-" + to_string(GetTickCount64()));
	SCOPED_TEST_DIRECTORY cleanup(scratchRoot);
	const auto dataRoot = scratchRoot / "Data";
	const auto relativeSource = filesystem::path("KoukuSaydon/KoukuSaydonComposition.json");
	const auto sourcePath = dataRoot / relativeSource;

	for (const char* profile : {"MN_RPCT_05", "MN_RPCT_06", "MN_RPCT_07", "MN_RPCZ_00"})
	{
		const auto relative =
			filesystem::path("Animation/Reference/KoukuSaydon") / (string(profile) + ".actionreference.json");

		Require(
			CopyFixture(sourceRoot / relative, dataRoot / relative),
			"could not copy Collider group action reference");
	}

	KOUKU_SAYDON_COMPOSITION_DOCUMENT source;
	string status;

	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Parse_Text(ReadText(sourceRoot / relativeSource), source, status),
		status,
		"parse Collider group source");

	const auto owner = std::find_if(source.Patterns.begin(), source.Patterns.end(), Has_OpeningAnimation);

	Require(owner != source.Patterns.end(), "Collider groups need an authored actor fixture");
	KOUKU_SAYDON_COMPOSITION_PATTERN pattern;
	pattern.strPatternId = owner->strPatternId;
	pattern.strActorProfileId = owner->strActorProfileId;
	pattern.strGateId = owner->strGateId;
	pattern.strTargetBossPlacementId = owner->strTargetBossPlacementId;
	pattern.strDisplayName = "Collider selection group fixture";
	pattern.strAuthoringStatus = "DRAFT";
	pattern.strCategory = "NORMAL";
	pattern.iDurationMs = 10000u;

	const auto patternId = pattern.strPatternId;
	source.Patterns.clear();
	source.Folders.clear();
	source.Bundles.clear();
	source.PlayAllPatternIds.clear();
	source.PatternFlows.clear();
	source.Logics.clear();
	source.Summons.clear();
	source.Worlds.clear();
	source.SceneProfiles.clear();
	source.PresentationResources.clear();
	KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE resource;
	resource.strResourceId = "koukusaydon.g1.presentation." + to_string(source.iNextPresentationResourceOrdinal++);
	resource.strDisplayName = "Group collider";
	resource.eKind = KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER;
	source.PresentationResources.push_back(resource);
	vector<string> ids;

	// 판단 1. 구별되는 충돌 occurrence 다섯 개를 만들어 그룹 선택·복제·이동이 선택 집합에만 적용되는지 비교한다.
	for (unsigned i = 0u; i < 5u; ++i)
	{
		KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE box;
		box.strOccurrenceId = patternId + ".presentation." + to_string(pattern.iNextPresentationOccurrenceOrdinal++);
		box.strResourceId = resource.strResourceId;
		box.iStartMs = 100u + i * 137u;
		box.iDurationMs = 400u + i;
		box.Transform.PositionOffset = {double(i) * 2.0 - 4.0, 1.0, 3.0};
		box.Transform.RotationDegrees = {0.0, 30.0, 0.0};
		box.Transform.Scale = {1.0, 2.0, 11.45};
		box.Anchor.strAnchorKind = "BOSS";
		box.Anchor.bFollowBoss = true;
		ids.push_back(box.strOccurrenceId);
		pattern.PresentationOccurrences.push_back(box);
	}

	source.Patterns.push_back(pattern);
	Require(
		WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(source)),
		"could not write Collider group fixture");
	SCOPED_ENVIRONMENT_VARIABLE environment(L"LOSTARK_PROJECT_DATA_ROOT");

	Require(environment.Set(dataRoot), "could not select Collider group scratch root");
	CKoukuCompositionWorkbench workbenchHost;
	auto& workbench = workbenchHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

	RequireEditorStep(workbench.Reload(status), status, "load Collider group fixture");

	if (!duplicateOnly)
	{
		const auto before = workbench.Get_Composition();

		Require(
			!workbench.Set_ColliderSelectionGroup(patternId, {ids.front()}, true, status) &&
				workbench.Get_Composition() == before,
			"singleton Set Group did not preserve draft");
		Require(
			!workbench.Set_ColliderSelectionGroup(patternId, {ids.front(), "missing.collider"}, true, status) &&
				workbench.Get_Composition() == before,
			"missing member Set Group did not preserve draft");
		RequireEditorStep(
			workbench.Set_ColliderSelectionGroup(patternId, ids, true, status),
			status,
			"Set Group five Colliders");

		const auto grouped = EditorPattern(workbench, patternId).PresentationOccurrences;
		const auto groupId = grouped.front().strSelectionGroupId;

		Require(!groupId.empty(), "Set Group did not assign a stable group ID");

		for (size_t i = 0u; i < grouped.size(); ++i)
		{
			auto expected = pattern.PresentationOccurrences[i];
			expected.strSelectionGroupId = groupId;
			Require(grouped[i] == expected, "Set Group changed geometry, timing, scale or Logic");
		}

		RequireEditorRoundtrip(workbench);
		RequireEditorStep(
			workbench.Select_PresentationBoxById(patternId, ids[2], status),
			status,
			"click one saved group member");
		RequireEditorStep(
			workbench.Transform_SelectedColliders({10.0, 2.0, -5.0}, 90.0, status),
			status,
			"rotate group at its center");
		Require(workbench.Is_Dirty(), "group geometry preview was not dirty");
		Require(
			EditorPattern(workbench, patternId).PresentationOccurrences == grouped,
			"group drag bypassed staged geometry and mutated the saved draft");
		RequireEditorRoundtrip(workbench);

		const auto rotated = EditorPattern(workbench, patternId).PresentationOccurrences;
		const auto almostEqual = [](double a, double b)
		{
			return std::abs(a - b) < 1e-8;
		};

		for (size_t i = 0u; i < rotated.size(); ++i)
		{
			auto expected = grouped[i];
			expected.Transform.PositionOffset = {10.0, 3.0, -2.0 - grouped[i].Transform.PositionOffset[0]};
			expected.Transform.RotationDegrees[1] = 120.0;
			Require(
				almostEqual(rotated[i].Transform.PositionOffset[0], expected.Transform.PositionOffset[0]) &&
					almostEqual(rotated[i].Transform.PositionOffset[1], expected.Transform.PositionOffset[1]) &&
					almostEqual(rotated[i].Transform.PositionOffset[2], expected.Transform.PositionOffset[2]) &&
					almostEqual(rotated[i].Transform.RotationDegrees[1], expected.Transform.RotationDegrees[1]),
				"common pivot rotation/translation moved the wrong center or used the wrong yaw sign");
			expected.Transform.PositionOffset = rotated[i].Transform.PositionOffset;
			expected.Transform.RotationDegrees = rotated[i].Transform.RotationDegrees;
			Require(rotated[i] == expected, "group rotation changed timing, scale, anchor or Logic");
		}

		RequireEditorStep(
			workbench.Select_PresentationBoxById(patternId, ids.front(), status),
			status,
			"reselect saved group");

		const auto stable = workbench.Get_Composition();

		Require(
			!workbench.Transform_SelectedColliders({0.0, 0.0, 0.0}, numeric_limits<double>::quiet_NaN(), status) &&
				workbench.Get_Composition() == stable && !workbench.Is_Dirty(),
			"invalid group rotation partially changed state");
		RequireEditorStep(workbench.Duplicate_TimelineSelection(patternId, {}, ids, status), status, "duplicate group");

		const auto duplicated = EditorPattern(workbench, patternId).PresentationOccurrences;

		Require(duplicated.size() == 10u, "group duplicate count is wrong");
		vector<string> duplicateIds;
		string duplicateGroup;

		for (const auto& box : duplicated)
		{
			if (std::find(ids.begin(), ids.end(), box.strOccurrenceId) == ids.end())
			{
				duplicateIds.push_back(box.strOccurrenceId);

				if (duplicateGroup.empty())
				{
					duplicateGroup = box.strSelectionGroupId;
				}

				Require(
					!duplicateGroup.empty() && duplicateGroup != groupId && box.strSelectionGroupId == duplicateGroup,
					"duplicate group still selects the original or split its new members");
			}
		}

		RequireEditorRoundtrip(workbench);
		RequireEditorStep(
			workbench.Set_ColliderSelectionGroup(patternId, {duplicateIds.front()}, false, status),
			status,
			"Ungroup copied set");

		for (const auto& box : EditorPattern(workbench, patternId).PresentationOccurrences)
		{
			Require(
				std::find(ids.begin(), ids.end(), box.strOccurrenceId) != ids.end() ? box.strSelectionGroupId == groupId
																			   : box.strSelectionGroupId.empty(),
				"Ungroup changed the original group or left some copied members grouped");
		}

		RequireEditorStep(
			workbench.Delete_TimelineSelection(patternId, {}, {ids[0], ids[1], ids[2], ids[3]}, status),
			status,
			"delete four group members");

		for (const auto& box : EditorPattern(workbench, patternId).PresentationOccurrences)
		{
			Require(box.strSelectionGroupId.empty(), "deletion left an orphan singleton group");
		}

		RequireEditorRoundtrip(workbench);
		RequireEditorStep(
			workbench.Set_ColliderSelectionGroup(patternId, duplicateIds, true, status),
			status,
			"regroup copied rows");
		RequireEditorStep(
			workbench.Transform_SelectedColliders({1.0, 0.0, 0.0}, 15.0, status),
			status,
			"stage before Save conflict");

		const auto pending = workbench.Get_Composition();
		auto external = pending;
		external.iRevision += 100u;

		// 다른 필드는 현재 stable-ID 병합으로 보존된다. 실제 충돌은 같은 그룹원의
		// 위치를 외부 저장과 staged 편집이 서로 다르게 바꾼 경우로 구성해야 한다.
		for (auto& box : external.Patterns.front().PresentationOccurrences)
		{
			if (box.strOccurrenceId == duplicateIds.front())
			{
				box.Transform.PositionOffset[0] += 100.0;
			}
		}

		const auto externalBytes = CKoukuSaydonCompositionDocument::Serialize(external);

		Require(WriteText(sourcePath, externalBytes), "could not write external conflict fixture");
		Require(
			!workbench.Save(status) && !status.empty() && workbench.Is_Dirty() &&
				workbench.Get_Composition() == pending && ReadText(sourcePath) == externalBytes,
			"Save conflict lost group geometry, draft or external source");
	}

	// Same-time Collider copies own new contact windows while retaining the
	// authored flame-column motion and the original reusable definitions.
	auto colliderSource = source;
	auto& colliderPattern = colliderSource.Patterns.front();
	colliderPattern.PresentationOccurrences.clear();
	auto& cylinder = colliderSource.PresentationResources.front();
	cylinder.Collider.strShape = "CYLINDER";
	cylinder.Collider.fRadiusM = 2.25;
	cylinder.Collider.HalfExtents = {1.0, 0.75, 1.0};
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION contact;
	contact.strLogicId = "koukusaydon.g1.logic." + to_string(colliderSource.iNextLogicOrdinal++);
	contact.strDisplayName = "Flame column tick";
	contact.strLogicType = "TRIGGER";
	contact.strTriggerKind = "ENTER_AREA";
	contact.Contact.iRepeatIntervalMs = 200u;
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION damage;
	damage.strLogicId = "koukusaydon.g1.logic." + to_string(colliderSource.iNextLogicOrdinal++);
	damage.strDisplayName = "Flame column rise";
	damage.strLogicType = "RESULT";
	damage.strOutcomeKind = "MAX_HP_PERCENT_DAMAGE";
	damage.Outcome.iPercent = 7u;
	damage.Push.fPushHeightM = 4.0;
	damage.Push.iPushMs = 800u;
	damage.Push.bPushBallistic = true;
	colliderSource.Logics = {contact, damage};
	KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE contactBox;
	contactBox.strOccurrenceId = patternId + ".logic." + to_string(colliderPattern.iNextLogicOccurrenceOrdinal++);
	contactBox.strLogicId = contact.strLogicId;
	contactBox.iStartMs = 333u;
	contactBox.iDurationMs = 875u;
	contactBox.OnSuccessLogicIds = {damage.strLogicId};
	colliderPattern.LogicOccurrences = {contactBox};
	vector<string> cylinderIds;

	for (unsigned i = 0u; i < 3u; ++i)
	{
		auto box = pattern.PresentationOccurrences[i];
		box.iStartMs = i == 2u ? 777u : contactBox.iStartMs;
		box.iDurationMs = i == 2u ? 1250u : contactBox.iDurationMs;
		box.Transform.Scale = {1.25, .75, 1.25};
		box.ColliderMotion.strColliderMotion = "LINEAR";
		box.ColliderMotion.ColliderEndPositionOffset = {
			box.Transform.PositionOffset[0] + 2.0,
			8.5,
			box.Transform.PositionOffset[2] - 1.0};
		box.ColliderMotion.ColliderEndScale = {1.5, 4.0, 1.5};
		box.Anchor.bFollowBoss = false;
		box.Card.strRegionId = box.strOccurrenceId + ".region";

		if (i != 2u)
		{
			box.Anchor.strLogicOccurrenceId = contactBox.strOccurrenceId;
		}

		cylinderIds.push_back(box.strOccurrenceId);
		colliderPattern.PresentationOccurrences.push_back(box);
	}

	Require(
		WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(colliderSource)),
		"write same-time Cylinder fixture");
	CKoukuCompositionWorkbench cylinderEditorHost;
	auto& cylinderEditor = cylinderEditorHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

	RequireEditorStep(cylinderEditor.Reload(status), status, "load same-time Cylinder fixture");
	RequireEditorStep(
		EditorPattern(cylinderEditor, patternId).strLoadError.empty(),
		EditorPattern(cylinderEditor, patternId).strLoadError,
		"admit same-time Cylinder fixture");
	RequireEditorStep(
		cylinderEditor.Set_ColliderSelectionGroup(patternId, {cylinderIds[0], cylinderIds[1]}, true, status),
		status,
		"group two moving Cylinders");
	RequireEditorRoundtrip(cylinderEditor);

	const auto cylinderBefore = cylinderEditor.Get_Composition();
	const auto cylinderPatternBefore = EditorPattern(cylinderEditor, patternId);
	const auto sourceBytesBefore = ReadText(sourcePath);

	RequireEditorStep(
		cylinderEditor.Duplicate_TimelineSelection(patternId, {}, {cylinderIds[0]}, status, true),
		status,
		"duplicate one selected Cylinder group at its original times");

	const auto cylinderCopied = EditorPattern(cylinderEditor, patternId);

	Require(
		cylinderCopied.PresentationOccurrences.size() == 5u && cylinderCopied.LogicOccurrences.size() == 2u &&
			cylinderCopied.iDurationMs == cylinderPatternBefore.iDurationMs &&
			cylinderCopied.Stages == cylinderPatternBefore.Stages,
		"same-time Collider duplicate lost its group/Logic closure or extended the Pattern clock");
	Require(
		cylinderEditor.Get_Composition().PresentationResources == cylinderBefore.PresentationResources &&
			cylinderEditor.Get_Composition().Logics == cylinderBefore.Logics &&
			ReadText(sourcePath) == sourceBytesBefore,
		"same-time Collider duplicate changed Cylinder dimensions, shared damage/tick definitions or the saved source");
	Require(
		std::equal(
			cylinderPatternBefore.PresentationOccurrences.begin(),
			cylinderPatternBefore.PresentationOccurrences.end(),
			cylinderCopied.PresentationOccurrences.begin()) &&
			cylinderCopied.LogicOccurrences.front() == contactBox,
		"same-time Collider duplicate changed an original box or contact window");

	const auto& copiedContact = cylinderCopied.LogicOccurrences.back();
	auto expectedContact = contactBox;
	expectedContact.strOccurrenceId = copiedContact.strOccurrenceId;
	Require(
		copiedContact == expectedContact && copiedContact.strOccurrenceId != contactBox.strOccurrenceId,
		"same-time Collider duplicate shared its original contact ledger or lost damage outcomes/timing");

	const auto newGroup = cylinderCopied.PresentationOccurrences[3].strSelectionGroupId;

	Require(
		!newGroup.empty() && newGroup != cylinderPatternBefore.PresentationOccurrences.front().strSelectionGroupId,
		"same-time Collider duplicate reused the original selection group");
	vector<string> copiedCylinderIds;

	for (unsigned i = 0u; i < 2u; ++i)
	{
		const auto& copy = cylinderCopied.PresentationOccurrences[i + 3u];
		auto expected = cylinderPatternBefore.PresentationOccurrences[i];

		Require(
			std::find(cylinderIds.begin(), cylinderIds.end(), copy.strOccurrenceId) == cylinderIds.end() &&
				!copy.Card.strRegionId.empty() && copy.Card.strRegionId != expected.Card.strRegionId,
			"same-time Collider duplicate reused an occurrence or region identity");
		expected.strOccurrenceId = copy.strOccurrenceId;
		expected.Card.strRegionId = copy.Card.strRegionId;
		expected.Anchor.strLogicOccurrenceId = copiedContact.strOccurrenceId;
		expected.strSelectionGroupId = newGroup;
		Require(
			copy == expected,
			"same-time Collider duplicate lost timing, anchor, start/end transform or its owned Logic remap");
		copiedCylinderIds.push_back(copy.strOccurrenceId);
	}

	Require(
		copiedCylinderIds[0] != copiedCylinderIds[1] &&
			cylinderCopied.PresentationOccurrences[3].Card.strRegionId !=
				cylinderCopied.PresentationOccurrences[4].Card.strRegionId &&
			CKoukuSaydonWorkbenchTestAccess::SelectedBoxes(cylinderEditor) == copiedCylinderIds &&
			std::find(
				copiedCylinderIds.begin(),
				copiedCylinderIds.end(),
				cylinderEditor.Get_SelectedPresentationOccurrenceId()) != copiedCylinderIds.end(),
		"same-time Collider duplicate retained source/Logic selection or lost copied Collider detail focus");
	RequireEditorRoundtrip(cylinderEditor);

	const auto singletonBefore = EditorPattern(cylinderEditor, patternId);

	RequireEditorStep(
		cylinderEditor.Duplicate_TimelineSelection(patternId, {}, {cylinderIds[2]}, status, true),
		status,
		"duplicate one ungrouped moving Cylinder at its original time");

	const auto& singletonAfter = EditorPattern(cylinderEditor, patternId);

	Require(
		singletonAfter.PresentationOccurrences.size() == singletonBefore.PresentationOccurrences.size() + 1u &&
			singletonAfter.LogicOccurrences == singletonBefore.LogicOccurrences &&
			std::equal(
				singletonBefore.PresentationOccurrences.begin(),
				singletonBefore.PresentationOccurrences.end(),
				singletonAfter.PresentationOccurrences.begin()),
		"single Collider duplicate changed another box or copied an unrelated Logic");

	auto expectedSingleton = singletonBefore.PresentationOccurrences[2];
	const auto& singletonCopy = singletonAfter.PresentationOccurrences.back();
	expectedSingleton.strOccurrenceId = singletonCopy.strOccurrenceId;
	expectedSingleton.Card.strRegionId = singletonCopy.Card.strRegionId;
	Require(
		singletonCopy == expectedSingleton && singletonCopy.strOccurrenceId != cylinderIds[2] &&
			singletonCopy.Card.strRegionId != singletonBefore.PresentationOccurrences[2].Card.strRegionId &&
			CKoukuSaydonWorkbenchTestAccess::SelectedBoxes(cylinderEditor) ==
				vector<string>{singletonCopy.strOccurrenceId} &&
			cylinderEditor.Get_SelectedPresentationOccurrenceId() == singletonCopy.strOccurrenceId,
		"single Collider duplicate shifted motion/timing or failed to focus its copy");
	RequireEditorRoundtrip(cylinderEditor);

	// A member can expose its own damage knobs without deleting group metadata.
	// Independent contact windows retain independent Horizontal distance values.
	auto memberSource = cylinderBefore;
	auto& memberPattern = memberSource.Patterns.front();
	auto independentContact = contactBox;
	independentContact.strOccurrenceId = patternId + ".logic." + to_string(memberPattern.iNextLogicOccurrenceOrdinal++);
	memberPattern.LogicOccurrences.push_back(independentContact);
	memberPattern.PresentationOccurrences[1].Anchor.strLogicOccurrenceId = independentContact.strOccurrenceId;
	Require(
		WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(memberSource)),
		"write group-member editing fixture");
	CKoukuCompositionWorkbench memberEditorHost;
	auto& memberEditor = memberEditorHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

	RequireEditorStep(memberEditor.Reload(status), status, "load group-member editing fixture");
	RequireEditorStep(
		memberEditor.Select_PresentationBoxById(patternId, cylinderIds[0], status),
		status,
		"select saved Collider group");

	const auto memberBefore = memberEditor.Get_Composition();
	const auto memberBytes = ReadText(sourcePath);
	const auto memberGeneration = memberEditor.Get_DraftGeneration();
	const vector<string> originalMemberSelection = {cylinderIds[0], cylinderIds[1]};

	Require(
		CKoukuSaydonWorkbenchTestAccess::SelectedBoxes(memberEditor) == originalMemberSelection,
		"normal Collider selection did not expand its saved group");
	Require(
		!memberEditor.Select_ColliderGroupMemberById(patternId, "missing.collider", status) &&
			!memberEditor.Select_ColliderGroupMemberById(patternId, cylinderIds[2], status) &&
			memberEditor.Get_Composition() == memberBefore &&
			CKoukuSaydonWorkbenchTestAccess::SelectedBoxes(memberEditor) == originalMemberSelection,
		"invalid or ungrouped member focus changed the draft or selection");
	RequireEditorStep(
		memberEditor.Select_ColliderGroupMemberById(patternId, cylinderIds[0], status),
		status,
		"focus one Collider without Ungroup");
	Require(
		memberEditor.Get_SelectedPresentationOccurrenceId() == cylinderIds[0] &&
			CKoukuSaydonWorkbenchTestAccess::SelectedBoxes(memberEditor) == vector<string>{cylinderIds[0]} &&
			memberEditor.Get_Composition() == memberBefore && !memberEditor.Is_Dirty() &&
			memberEditor.Get_DraftGeneration() == memberGeneration && ReadText(sourcePath) == memberBytes,
		"individual Collider focus removed its group, dirtied data or kept the whole group selected");
	KOUKU_COLLIDER_DAMAGE_SETTINGS memberDamage;
	memberDamage.iPercent = 7;
	memberDamage.fPushRangeM = 6.5;
	memberDamage.fPushHeightM = 4.0;
	memberDamage.iPushMs = 800u;
	memberDamage.bPushBallistic = true;
	memberDamage.iRepeatIntervalMs = 200u;
	RequireEditorStep(
		memberEditor
			.Set_ColliderTriggerDamage(patternId, memberPattern.PresentationOccurrences[0], memberDamage, status),
		status,
		"tune one grouped Collider Horizontal distance");

	const auto memberAfter = EditorPattern(memberEditor, patternId);

	Require(
		memberAfter.PresentationOccurrences == memberPattern.PresentationOccurrences &&
			memberAfter.LogicOccurrences[1] == independentContact &&
			memberAfter.LogicOccurrences[0].OnSuccessLogicIds.front() != damage.strLogicId,
		"member damage tuning changed its group, another Collider or another contact window");

	const auto& memberLogics = memberEditor.Get_Composition().Logics;
	const auto changedDamage = std::find_if(
		memberLogics.begin(),
		memberLogics.end(),
		[&](const auto& row)
		{
			return row.strLogicId == memberAfter.LogicOccurrences[0].OnSuccessLogicIds.front();
		});
	const auto originalDamage =
		ranges::find(memberLogics, damage.strLogicId, &Client::KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION::strLogicId);

	Require(
		changedDamage != memberLogics.end() && changedDamage->Push.fPushRangeM == 6.5 &&
			changedDamage->Push.fPushHeightM == damage.Push.fPushHeightM && originalDamage != memberLogics.end() &&
			*originalDamage == damage && ReadText(sourcePath) == memberBytes && memberEditor.Is_Dirty(),
		"individual Horizontal distance tuning rewrote a shared Result or saved source");

	const auto tunedMemberDraft = memberEditor.Get_Composition();

	RequireEditorStep(
		memberEditor.Select_PresentationBoxById(patternId, cylinderIds[0], status),
		status,
		"Back to Group");
	Require(
		CKoukuSaydonWorkbenchTestAccess::SelectedBoxes(memberEditor) == originalMemberSelection &&
			memberEditor.Get_Composition() == tunedMemberDraft,
		"Back to Group discarded member tuning or changed group membership");
	RequireEditorStep(
		memberEditor.Select_ColliderGroupMemberById(patternId, cylinderIds[1], status),
		status,
		"focus the other Collider member");
	Require(
		CKoukuSaydonWorkbenchTestAccess::SelectedBoxes(memberEditor) == vector<string>{cylinderIds[1]} &&
			memberEditor.Get_SelectedPresentationOccurrenceId() == cylinderIds[1] &&
			memberEditor.Get_Composition() == tunedMemberDraft,
		"switching group members changed data or retained the wrong detail focus");
	RequireEditorRoundtrip(memberEditor);

	// Cross-Pattern copies need their fixed birth Effect, while same-Pattern
	// Collider duplication keeps sharing that existing capture frame.
	{
		const auto liveSourceBefore = ReadText(sourceRoot / relativeSource);
		auto anchorSource = colliderSource;
		auto& anchorPattern = anchorSource.Patterns.front();
		KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE anchorResource;
		anchorResource.strResourceId =
			"koukusaydon.g1.presentation." + to_string(anchorSource.iNextPresentationResourceOrdinal++);
		anchorResource.strDisplayName = "Clipboard birth Effect";
		anchorResource.eKind = KOUKU_SAYDON_PRESENTATION_KIND::EFFECT;
		anchorResource.strAssetId = "effect.clipboard.birth";
		anchorResource.strResourceKind = "V1_EFFECT";
		anchorResource.iDurationMs = 3000u;
		anchorSource.PresentationResources.push_back(anchorResource);
		KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE anchor;
		anchor.strOccurrenceId =
			patternId + ".presentation." + to_string(anchorPattern.iNextPresentationOccurrenceOrdinal++);
		anchor.strResourceId = anchorResource.strResourceId;
		anchor.iStartMs = 100u;
		anchor.iDurationMs = 3000u;
		anchor.Anchor.strAnchorKind = "BOSS";
		anchor.Anchor.bFollowBoss = false;
		anchor.Transform.PositionOffset = {2.0, 0.5, 3.0};

		for (unsigned i = 0u; i < 2u; ++i)
		{
			anchorPattern.PresentationOccurrences[i].Anchor.strAnchorPresentationOccurrenceId = anchor.strOccurrenceId;
		}

		anchorPattern.PresentationOccurrences.push_back(anchor);

		auto dependentEffect = anchor;
		dependentEffect.strOccurrenceId =
			patternId + ".presentation." + to_string(anchorPattern.iNextPresentationOccurrenceOrdinal++);
		dependentEffect.Anchor.strAnchorPresentationOccurrenceId = anchor.strOccurrenceId;
		dependentEffect.iStartMs = 1700u;
		dependentEffect.Transform.RotationDegrees[1] = 180.0;
		anchorPattern.PresentationOccurrences.push_back(dependentEffect);

		const auto sourcePatternBefore = anchorPattern;
		auto destination = anchorPattern;
		destination.strPatternId = "KOUKUSAYDON_G1_PATTERN_" + to_string(anchorSource.iNextPatternOrdinal++);
		destination.strDisplayName = "Clipboard birth destination";
		destination.PresentationOccurrences.clear();
		destination.LogicOccurrences.clear();
		destination.iNextPresentationOccurrenceOrdinal = 1u;
		destination.iNextLogicOccurrenceOrdinal = 1u;

		const auto destinationId = destination.strPatternId;
		anchorSource.Patterns.push_back(destination);

		const auto anchorBytes = CKoukuSaydonCompositionDocument::Serialize(anchorSource);

		Require(WriteText(sourcePath, anchorBytes), "write isolated birth-anchor clipboard fixture");
		CKoukuCompositionWorkbench duplicateEditorHost;
		auto& duplicateEditor = duplicateEditorHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

		RequireEditorStep(duplicateEditor.Reload(status), status, "load birth-anchor clipboard fixture");
		RequireEditorStep(
			EditorPattern(duplicateEditor, patternId).strLoadError.empty(),
			EditorPattern(duplicateEditor, patternId).strLoadError,
			"admit birth-anchor source");
		RequireEditorStep(
			duplicateEditor.Duplicate_TimelineSelection(patternId, {}, {cylinderIds[0]}, status, true),
			status,
			"same-time Collider duplicate retains existing birth Effect");

		const auto& samePattern = EditorPattern(duplicateEditor, patternId);

		Require(
			samePattern.PresentationOccurrences.size() == sourcePatternBefore.PresentationOccurrences.size() + 2u &&
				samePattern.PresentationOccurrences.back().Anchor.strAnchorPresentationOccurrenceId ==
					anchor.strOccurrenceId &&
				ranges::count(
					samePattern.PresentationOccurrences,
					anchorResource.strResourceId,
					&Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE::strResourceId) == 2,
			"same-time Collider duplicate copied its birth Effect or lost the shared capture frame");
		CKoukuCompositionWorkbench anchorEditorHost;
		auto& anchorEditor = anchorEditorHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

		RequireEditorStep(
			anchorEditor.Reload(status),
			status,
			"load a fresh clipboard owner from the unchanged fixture");
		RequireEditorStep(
			anchorEditor.Copy_TimelineSelection(patternId, {}, {cylinderIds[0], cylinderIds[1]}, status),
			status,
			"copy only Colliders sharing an earlier birth Effect");

		for (unsigned repetition = 0u; repetition < 2u; ++repetition)
		{
			const auto beforePaste = EditorPattern(anchorEditor, destinationId);

			RequireEditorStep(
				anchorEditor.Paste_TimelineClipboard(destinationId, status),
				status,
				"paste birth-anchored Colliders into another Pattern");

			const auto& pasted = EditorPattern(anchorEditor, destinationId);
			const auto first = beforePaste.PresentationOccurrences.size();

			Require(
				pasted.PresentationOccurrences.size() == first + 3u &&
					pasted.LogicOccurrences.size() == beforePaste.LogicOccurrences.size() + 1u,
				"Collider-only Paste omitted or duplicated its shared birth Effect or judging Logic");
			Require(
				std::equal(
					beforePaste.PresentationOccurrences.begin(),
					beforePaste.PresentationOccurrences.end(),
					pasted.PresentationOccurrences.begin()) &&
					std::equal(
						beforePaste.LogicOccurrences.begin(),
						beforePaste.LogicOccurrences.end(),
						pasted.LogicOccurrences.begin()),
				"repeated birth-anchor Paste changed existing destination rows");

			const auto& copiedAnchor = pasted.PresentationOccurrences[first + 2u];
			const auto& copiedLogic = pasted.LogicOccurrences.back();

			Require(
				pasted.iDurationMs >= copiedAnchor.iStartMs + copiedAnchor.iDurationMs,
				"Paste clipped the birth Effect tail beyond the selected Collider windows");

			const auto delta = int64_t(copiedAnchor.iStartMs) - anchor.iStartMs;
			auto expectedAnchor = anchor;
			expectedAnchor.strOccurrenceId = copiedAnchor.strOccurrenceId;
			expectedAnchor.iStartMs = copiedAnchor.iStartMs;
			Require(
				copiedAnchor == expectedAnchor &&
					copiedAnchor.strOccurrenceId.starts_with(destinationId + ".presentation.") &&
					(ranges::find(
						 beforePaste.PresentationOccurrences,
						 copiedAnchor.strOccurrenceId,
						 &Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE::strOccurrenceId) ==
					 beforePaste.PresentationOccurrences.end()),
				"Paste changed the birth Effect or reused its source/previous-copy identity");

			for (unsigned i = 0u; i < 2u; ++i)
			{
				const auto& copy = pasted.PresentationOccurrences[first + i];
				auto expected = sourcePatternBefore.PresentationOccurrences[i];
				expected.strOccurrenceId = copy.strOccurrenceId;
				expected.Card.strRegionId = copy.Card.strRegionId;
				expected.Anchor.strLogicOccurrenceId = copiedLogic.strOccurrenceId;
				expected.Anchor.strAnchorPresentationOccurrenceId = copiedAnchor.strOccurrenceId;
				expected.iStartMs = static_cast<uint32_t>(int64_t(expected.iStartMs) + delta);
				Require(
					copy == expected && copy.strOccurrenceId.starts_with(destinationId + ".presentation.") &&
						copy.Card.strRegionId == copy.strOccurrenceId + ".region",
					"Paste lost the shared new anchor, relative clock, Collider motion or owned Logic mapping");
			}

			auto expectedLogic = contactBox;
			expectedLogic.strOccurrenceId = copiedLogic.strOccurrenceId;
			expectedLogic.iStartMs = static_cast<uint32_t>(int64_t(expectedLogic.iStartMs) + delta);
			Require(
				copiedLogic == expectedLogic && EditorPattern(anchorEditor, patternId) == sourcePatternBefore &&
					anchorEditor.Get_Composition().PresentationResources == anchorSource.PresentationResources &&
					anchorEditor.Get_Composition().Logics == anchorSource.Logics && ReadText(sourcePath) == anchorBytes,
				"birth-anchor Paste changed its source, reusable definitions or saved fixture");
		}

		const auto beforeFailedPaste = anchorEditor.Get_Composition();
		const auto selectedBeforeFailure = CKoukuSaydonWorkbenchTestAccess::SelectedBoxes(anchorEditor);
		const auto generationBeforeFailure = anchorEditor.Get_DraftGeneration();

		Require(
			!anchorEditor.Paste_TimelineClipboard("missing.pattern", status) && anchorEditor.Has_TimelineClipboard() &&
				anchorEditor.Get_Composition() == beforeFailedPaste &&
				anchorEditor.Get_DraftGeneration() == generationBeforeFailure &&
				CKoukuSaydonWorkbenchTestAccess::SelectedBoxes(anchorEditor) == selectedBeforeFailure,
			"failed birth-anchor Paste changed its draft, selection, generation or clipboard");
		RequireEditorStep(
			anchorEditor.Copy_TimelineSelection(patternId, {}, {dependentEffect.strOccurrenceId}, status),
			status,
			"copy only an Effect dependent on another birth Effect");

		const auto beforeEffectPaste = EditorPattern(anchorEditor, destinationId);

		RequireEditorStep(
			anchorEditor.Paste_TimelineClipboard(destinationId, status),
			status,
			"paste dependent Effect with its birth Effect");

		const auto& effectsPasted = EditorPattern(anchorEditor, destinationId);
		const auto effectFirst = beforeEffectPaste.PresentationOccurrences.size();

		Require(
			effectsPasted.PresentationOccurrences.size() == effectFirst + 2u &&
				effectsPasted.LogicOccurrences == beforeEffectPaste.LogicOccurrences,
			"dependent Effect Paste pulled unrelated Colliders/Logic or omitted its birth Effect");

		const auto& effectAnchor = effectsPasted.PresentationOccurrences[effectFirst];
		const auto& effectCopy = effectsPasted.PresentationOccurrences[effectFirst + 1u];
		auto expectedEffect = dependentEffect;
		expectedEffect.strOccurrenceId = effectCopy.strOccurrenceId;
		expectedEffect.Anchor.strAnchorPresentationOccurrenceId = effectAnchor.strOccurrenceId;
		expectedEffect.iStartMs = effectAnchor.iStartMs + dependentEffect.iStartMs - anchor.iStartMs;
		Require(
			effectCopy == expectedEffect &&
				effectAnchor.strOccurrenceId.starts_with(destinationId + ".presentation.") &&
				EditorPattern(anchorEditor, patternId) == sourcePatternBefore,
			"dependent Effect Paste lost its remapped birth frame, clock, basis or source preservation");

		// Only directly selected (or group-selected) Effects bring their linked
		// Colliders; the dependent-only copy above must remain presentation-only.
		for (const bool grouped : {false, true})
		{
			if (grouped)
			{
				RequireEditorStep(
					anchorEditor.Set_EffectSelectionGroup(
						patternId,
						{anchor.strOccurrenceId, dependentEffect.strOccurrenceId},
						true,
						status),
					status,
					"group the birth and dependent Effects");
			}

			const auto selectedSource = EditorPattern(anchorEditor, patternId);

			RequireEditorStep(
				anchorEditor.Copy_TimelineSelection(
					patternId,
					{},
					{grouped ? dependentEffect.strOccurrenceId : anchor.strOccurrenceId},
					status),
				status,
				grouped ? "copy one Effect group member with linked Colliders"
						: "copy a birth Effect with linked Colliders");

			const auto beforeLinkedPaste = EditorPattern(anchorEditor, destinationId);

			RequireEditorStep(
				anchorEditor.Paste_TimelineClipboard(destinationId, status),
				status,
				"paste selected Effects and their Collider/Logic closure");

			const auto& linkedPaste = EditorPattern(anchorEditor, destinationId);
			const auto first = beforeLinkedPaste.PresentationOccurrences.size();

			Require(
				linkedPaste.PresentationOccurrences.size() == first + (grouped ? 4u : 3u) &&
					linkedPaste.LogicOccurrences.size() == beforeLinkedPaste.LogicOccurrences.size() + 1u,
				"Effect Copy omitted linked Colliders/Logic or pulled unrelated rows");
			Require(
				std::equal(
					beforeLinkedPaste.PresentationOccurrences.begin(),
					beforeLinkedPaste.PresentationOccurrences.end(),
					linkedPaste.PresentationOccurrences.begin()) &&
					EditorPattern(anchorEditor, patternId) == selectedSource,
				"Effect Copy/Paste changed its source or existing destination rows");

			const auto& linkedAnchor = linkedPaste.PresentationOccurrences[first + 2u];
			const auto& linkedLogic = linkedPaste.LogicOccurrences.back();
			const auto delta = int64_t(linkedAnchor.iStartMs) - anchor.iStartMs;

			for (unsigned i = 0u; i < 2u; ++i)
			{
				const auto& copy = linkedPaste.PresentationOccurrences[first + i];
				auto expected = sourcePatternBefore.PresentationOccurrences[i];
				expected.strOccurrenceId = copy.strOccurrenceId;
				expected.Card.strRegionId = copy.Card.strRegionId;
				expected.Anchor.strLogicOccurrenceId = linkedLogic.strOccurrenceId;
				expected.Anchor.strAnchorPresentationOccurrenceId = linkedAnchor.strOccurrenceId;
				expected.iStartMs = static_cast<uint32_t>(int64_t(expected.iStartMs) + delta);
				Require(
					copy == expected && copy.strOccurrenceId.starts_with(destinationId + ".presentation."),
					"Effect group Paste lost Collider anchor/Logic remapping, clock or geometry");
			}

			auto expectedLogic = contactBox;
			expectedLogic.strOccurrenceId = linkedLogic.strOccurrenceId;
			expectedLogic.iStartMs = static_cast<uint32_t>(int64_t(expectedLogic.iStartMs) + delta);
			Require(
				linkedLogic == expectedLogic &&
					linkedPaste.iDurationMs >= linkedAnchor.iStartMs + linkedAnchor.iDurationMs,
				"Effect group Paste lost judging Logic timing or the long Effect tail");

			if (grouped)
			{
				const auto& linkedEffect = linkedPaste.PresentationOccurrences[first + 3u];

				Require(
					!linkedAnchor.strSelectionGroupId.empty() &&
						linkedEffect.strSelectionGroupId == linkedAnchor.strSelectionGroupId &&
						linkedEffect.Anchor.strAnchorPresentationOccurrenceId == linkedAnchor.strOccurrenceId &&
						linkedEffect.iStartMs - linkedAnchor.iStartMs == dependentEffect.iStartMs - anchor.iStartMs &&
						linkedAnchor.strSelectionGroupId !=
							selectedSource.PresentationOccurrences[3].strSelectionGroupId,
					"Effect group Paste shared the source group or lost its dependent Effect frame");
			}
		}

		RequireEditorRoundtrip(anchorEditor);
		Require(
			ReadText(sourceRoot / relativeSource) == liveSourceBefore,
			"birth-anchor clipboard fixture changed live authoring data");
	}

	if (duplicateOnly)
	{
		return;
	}

	// Effect groups retain independent gun frames and duplicate their own boxes only.
	source.Patterns.front() = pattern;
	auto& effectPattern = source.Patterns.front();
	effectPattern.PresentationOccurrences.clear();
	resource.eKind = KOUKU_SAYDON_PRESENTATION_KIND::EFFECT;
	resource.strAssetId = "effect.group.fixture";
	source.PresentationResources = {resource};
	vector<string> effectIds;

	for (unsigned i = 0u; i < 2u; ++i)
	{
		KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION world;
		world.strWorldId = "koukusaydon.g1.world." + to_string(source.iNextWorldOrdinal++);
		world.strDisplayName = i ? "Right gun" : "Left gun";
		world.strSequenceInstanceId = "sequence.gun." + to_string(i);
		source.Worlds.push_back(world);
		KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE worldBox;
		worldBox.strOccurrenceId = patternId + ".world." + to_string(effectPattern.iNextWorldOccurrenceOrdinal++);
		worldBox.strWorldId = world.strWorldId;
		worldBox.iDurationMs = 10000u;
		effectPattern.WorldOccurrences.push_back(worldBox);

		auto box = pattern.PresentationOccurrences[i];
		box.strResourceId = resource.strResourceId;
		box.Anchor.strAnchorKind = "WORLD";
		box.Anchor.strWorldId = world.strWorldId;
		box.Anchor.strWorldOccurrenceId = worldBox.strOccurrenceId;
		box.Transform.RotationDegrees = {11. * i, -89. + i, -0.8};
		box.Anchor.bFollowBoss = i != 0u;
		effectPattern.PresentationOccurrences.push_back(box);
		effectIds.push_back(box.strOccurrenceId);
	}

	Require(WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(source)), "write Effect group fixture");
	CKoukuCompositionWorkbench effectEditorHost;
	auto& effectEditor = effectEditorHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

	RequireEditorStep(effectEditor.Reload(status), status, "load Effect group fixture");

	const auto effectBefore = effectEditor.Get_Composition();

	Require(
		!effectEditor.Set_EffectSelectionGroup(patternId, {}, true, status) &&
			effectEditor.Get_Composition() == effectBefore,
		"Empty Effect selection changed the draft");
	Require(
		!effectEditor.Set_ColliderSelectionGroup(patternId, effectIds, true, status) &&
			effectEditor.Get_Composition() == effectBefore,
		"Collider command accepted Effect selection");
	RequireEditorStep(
		effectEditor.Set_EffectSelectionGroup(patternId, {effectIds.front()}, true, status),
		status,
		"group one compound Effect");

	// 복합 Effect 한 행도 사용자가 저장한 독립 그룹이므로 Commit과 Save가 ID를 지우면 안 된다.
	const auto singletonEffectGroup =
		EditorPattern(effectEditor, patternId).PresentationOccurrences.front().strSelectionGroupId;

	Require(!singletonEffectGroup.empty(), "Set Group immediately dissolved a valid one-row Effect group");
	RequireEditorRoundtrip(effectEditor);
	Require(
		EditorPattern(effectEditor, patternId).PresentationOccurrences.front().strSelectionGroupId ==
			singletonEffectGroup,
		"Save/Reopen dissolved a valid one-row Effect group");
	RequireEditorStep(
		effectEditor.Set_EffectSelectionGroup(patternId, effectIds, true, status),
		status,
		"group left and right gun Effects");

	const auto effectGrouped = EditorPattern(effectEditor, patternId);
	const auto effectGroup = effectGrouped.PresentationOccurrences.front().strSelectionGroupId;

	Require(!effectGroup.empty(), "Effect group ID missing");

	for (unsigned i = 0u; i < 2u; ++i)
	{
		auto expected = effectPattern.PresentationOccurrences[i];
		expected.strSelectionGroupId = effectGroup;
		Require(
			effectGrouped.PresentationOccurrences[i] == expected,
			"Effect grouping changed timing or gun anchor/TRS");
	}

	RequireEditorRoundtrip(effectEditor);
	RequireEditorStep(
		effectEditor.Select_PresentationBoxById(patternId, effectIds.front(), status),
		status,
		"select one Effect group member");
	RequireEditorStep(
		effectEditor.Duplicate_TimelineSelection(patternId, {}, {effectIds.front()}, status),
		status,
		"duplicate selected Effect group");

	const auto effectCopied = EditorPattern(effectEditor, patternId);

	Require(
		effectCopied.WorldOccurrences == effectGrouped.WorldOccurrences &&
			effectCopied.PresentationOccurrences.size() == 4u,
		"Effect repeat duplicated a gun or omitted its selected group");

	const auto copiedEffectGroup = effectCopied.PresentationOccurrences[2].strSelectionGroupId;

	Require(
		!copiedEffectGroup.empty() && copiedEffectGroup != effectGroup,
		"Effect copy kept the original selection group");

	for (unsigned i = 0u; i < 2u; ++i)
	{
		auto expected = effectGrouped.PresentationOccurrences[i];
		expected.strOccurrenceId = effectCopied.PresentationOccurrences[i + 2u].strOccurrenceId;
		expected.iStartMs = effectCopied.PresentationOccurrences[i + 2u].iStartMs;
		expected.strSelectionGroupId = copiedEffectGroup;
		Require(
			effectCopied.PresentationOccurrences[i + 2u] == expected,
			"Effect repeat changed its original gun anchor/TRS or lifetime");
	}

	RequireEditorRoundtrip(effectEditor);
	{
		// 여러 완전한 Effect 그룹을 같은 시각에 복제해도 원본별 선택 ID와 시간을 따로 보존한다.
		const auto beforeMultiCopyBytes = ReadText(sourcePath);
		CKoukuCompositionWorkbench multiEditorHost;
		auto& multiEditor = multiEditorHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

		RequireEditorStep(multiEditor.Reload(status), status, "load two saved Effect groups");
		vector<string> bothGroupIds;

		for (const auto& row : effectCopied.PresentationOccurrences)
		{
			bothGroupIds.push_back(row.strOccurrenceId);
		}

		RequireEditorStep(
			multiEditor.Duplicate_TimelineSelection(patternId, {}, bothGroupIds, status, true),
			status,
			"duplicate two Effect groups at the original time");

		const auto repeated = EditorPattern(multiEditor, patternId);

		Require(
			repeated.PresentationOccurrences.size() == 8u && repeated.WorldOccurrences == effectCopied.WorldOccurrences,
			"same-time multi-group copy duplicated World ownership or missed Effect rows");

		const string firstNewGroup = repeated.PresentationOccurrences[4].strSelectionGroupId;
		const string secondNewGroup = repeated.PresentationOccurrences[6].strSelectionGroupId;

		Require(
			!firstNewGroup.empty() && !secondNewGroup.empty() && firstNewGroup != secondNewGroup &&
				firstNewGroup != effectGroup && firstNewGroup != copiedEffectGroup && secondNewGroup != effectGroup &&
				secondNewGroup != copiedEffectGroup,
			"same-time copy merged groups or reused a source group ID");

		for (size_t i = 0u; i < 4u; ++i)
		{
			auto expected = effectCopied.PresentationOccurrences[i];
			const auto& actual = repeated.PresentationOccurrences[4u + i];
			expected.strOccurrenceId = actual.strOccurrenceId;
			expected.strSelectionGroupId = i < 2u ? firstNewGroup : secondNewGroup;
			Require(
				actual == expected && actual.strOccurrenceId != effectCopied.PresentationOccurrences[i].strOccurrenceId,
				"same-time copy changed the source clock, gun frame or group membership");
		}

		RequireEditorRoundtrip(multiEditor);
		Require(WriteText(sourcePath, beforeMultiCopyBytes), "restore isolated Effect grouping fixture");
		RequireEditorStep(
			effectEditor.Reload(status),
			status,
			"restore original grouping editor after multi-copy test");
	}
	RequireEditorStep(
		effectEditor.Set_EffectSelectionGroup(
			patternId,
			{effectCopied.PresentationOccurrences[2].strOccurrenceId},
			false,
			status),
		status,
		"ungroup repeated Effects");

	for (unsigned i = 2u; i < 4u; ++i)
	{
		Require(
			EditorPattern(effectEditor, patternId).PresentationOccurrences[i].strSelectionGroupId.empty(),
			"Effect ungroup missed a copied member");
	}

	RequireEditorStep(
		effectEditor.Delete_TimelineSelection(patternId, {}, {effectIds.front()}, status),
		status,
		"delete one original Effect group member");

	for (const auto& box : EditorPattern(effectEditor, patternId).PresentationOccurrences)
	{
		Require(
			box.strSelectionGroupId == (box.strOccurrenceId == effectIds[1] ? effectGroup : string{}),
			"Effect deletion dissolved the remaining valid group or regrouped an unrelated copy");
	}

	RequireEditorRoundtrip(effectEditor);
	Require(
		EditorPattern(effectEditor, patternId).PresentationOccurrences.front().strSelectionGroupId == effectGroup,
		"Save/Reopen lost the remaining one-row Effect group");

	const auto beforeWorldCopy = EditorPattern(effectEditor, patternId);
	const auto leftWorldId = beforeWorldCopy.WorldOccurrences.front().strOccurrenceId;

	RequireEditorStep(
		effectEditor.Duplicate_TimelineSelection(patternId, {}, {leftWorldId}, status),
		status,
		"explicit World copy keeps attached Effect ownership");

	const auto afterWorldCopy = EditorPattern(effectEditor, patternId);

	Require(
		afterWorldCopy.WorldOccurrences.size() == beforeWorldCopy.WorldOccurrences.size() + 1u &&
			afterWorldCopy.PresentationOccurrences.size() == beforeWorldCopy.PresentationOccurrences.size() + 1u,
		"explicit gun copy failed to duplicate its attached Effect");
	Require(
		afterWorldCopy.PresentationOccurrences.back().Anchor.strWorldOccurrenceId ==
			afterWorldCopy.WorldOccurrences.back().strOccurrenceId,
		"explicit gun copy did not remap the attached Effect to its new gun");
	RequireEditorRoundtrip(effectEditor);

	// V1 resource WORLD defaults have no occurrence identity until the user selects a gun.
	WORLD_GAMEPLAY_PLACEMENT spawnFixture;
	spawnFixture.placementId = effectPattern.strTargetBossPlacementId;
	spawnFixture.archetypeId = CKoukuSaydonCompositionDocument::Resolve_BossArchetypeId(spawnFixture.placementId);
	spawnFixture.eKind = WORLD_PLACEMENT_KIND::BOSS;
	spawnFixture.position = float3_t(12.f, 3.f, -8.f);

	// 이 하네스가 사용하는 APPEND_WORLD_FIXTURE_SCOPE의 테스트 동작을 묶는다. APPEND_WORLD_FIXTURE_SCOPE, ~APPEND_WORLD_FIXTURE_SCOPE에서 접근할 수 있다.
	struct APPEND_WORLD_FIXTURE_SCOPE
	{
		// 지정한 배치와 영역 정보를 테스트용 세계 조회 경로에 연결한다. 연결은 이 객체의 수명 동안만 유효하다.
		APPEND_WORLD_FIXTURE_SCOPE(WORLD_GAMEPLAY_PLACEMENT& spawn, const filesystem::path& path, const string& area)
		{
			g_AppendWorldFixture = &spawn;
			g_AppendWorldFixturePath = path;
			g_AppendWorldFixtureArea = area;
		}
		// 이 단계에서 g_AppendWorldFixturePath의 기존 원소를 비운다.
		~APPEND_WORLD_FIXTURE_SCOPE()
		{
			g_AppendWorldFixture = nullptr;
			g_AppendWorldFixturePath.clear();
			g_AppendWorldFixtureArea.clear();
		}
	} appendWorldFixture(
		spawnFixture,
		dataRoot / "Worlds" / source.strAreaId / "Gameplay.world.json",
		source.strAreaId);

	for (const auto* kind : {"V1_EFFECT", "V1_ELEMENT"})
	{
		RequireEditorStep(
			effectEditor.Select_PatternById(patternId, status),
			status,
			"select Boss pattern for WORLD-default V1 Append");
		KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE v1;
		v1.eKind = KOUKU_SAYDON_PRESENTATION_KIND::EFFECT;
		v1.strResourceKind = kind;
		v1.strAssetId = string("effect.world.append.") + kind;
		v1.strDisplayName = string("World-default ") + kind;
		v1.strDefaultAnchorKind = "WORLD";

		if (v1.strResourceKind == "V1_ELEMENT")
		{
			v1.strElementId = "gun.flash.element";
		}

		v1.iDurationMs = 120u;

		// 현재 Append는 저장된 길이 대신 catalog element의 최신 길이를 사용한다.
		// 브라우저/GPU를 열지 않고 이 정확한 asset에만 332.5ms metadata를 제공한다.
		auto effectDocument = std::make_shared<EFFECT_DOCUMENT_DESC>();
		effectDocument->Elements.emplace_back();
		effectDocument->Elements.back().strElementId = "gun.flash.element";
		effectDocument->Elements.back().bVisible = true;

		// 이 하네스가 사용하는 APPEND_EFFECT_FIXTURE_SCOPE의 테스트 동작을 묶는다. APPEND_EFFECT_FIXTURE_SCOPE, ~APPEND_EFFECT_FIXTURE_SCOPE에서 접근할 수 있다.
		struct APPEND_EFFECT_FIXTURE_SCOPE
		{
			// 합성 추가 검사가 조회할 이펙트 ID와 문서를 테스트 범위 동안 등록한다.
			APPEND_EFFECT_FIXTURE_SCOPE(const string& id, shared_ptr<const EFFECT_DOCUMENT_DESC> document)
			{
				g_AppendEffectFixtureId = id;
				g_AppendEffectFixture = std::move(document);
			}
			// 이 단계에서 g_AppendEffectFixture이 보관하던 자원 참조를 교체하거나 해제한다.
			~APPEND_EFFECT_FIXTURE_SCOPE()
			{
				g_AppendEffectFixture.reset();
				g_AppendEffectFixtureId.clear();
			}
		} effectFixture(v1.strAssetId, effectDocument);
		const auto beforeAppend = effectEditor.Get_Composition();

		RequireEditorStep(
			CKoukuSaydonWorkbenchTestAccess::Append(effectEditor, v1, status),
			status,
			"Append WORLD-default V1 into Boss workbench");

		const auto appendedPattern = EditorPattern(effectEditor, patternId);

		Require(
			appendedPattern.PresentationOccurrences.size() ==
				beforeAppend.Patterns.front().PresentationOccurrences.size() + 1u,
			"V1 Append added the wrong number of Effect boxes");

		const auto appended = appendedPattern.PresentationOccurrences.back();

		Require(
			appended.Anchor.strAnchorKind == "MAP" && !appended.Anchor.bFollowBoss &&
				appended.Anchor.strWorldId.empty() && appended.Anchor.strWorldOccurrenceId.empty() &&
				appended.Anchor.strBone.empty() && appended.Anchor.strBoneTarget == "BODY" &&
				appended.Transform.PositionOffset == array<double, 3u>{12., 3., -8.} && appended.iDurationMs == 333u,
			"WORLD-default Append did not create a valid fixed placement at this Pattern's boss spawn");
		Require(
			effectEditor.Get_Composition().PresentationResources.size() ==
					beforeAppend.PresentationResources.size() + 1u &&
				appendedPattern.WorldOccurrences == beforeAppend.Patterns.front().WorldOccurrences,
			"V1 Append failed to stage one resource or created a gun implicitly");
		RequireEditorRoundtrip(effectEditor);

		const auto savedAppend = effectEditor.Get_Composition();
		auto invalid = appended;
		invalid.Anchor.strAnchorKind = "WORLD";
		invalid.Anchor.bFollowBoss = true;
		Require(
			!effectEditor.Set_PresentationBox(patternId, invalid, status) && status.find("worldId") != string::npos &&
				effectEditor.Get_Composition() == savedAppend,
			"manual WORLD-without-worldId stopped rejecting or changed the saved draft");

		auto attached = appended;
		attached.Anchor.strAnchorKind = "WORLD";
		attached.Anchor.bFollowBoss = true;
		attached.Anchor.strWorldId = appendedPattern.WorldOccurrences.front().strWorldId;
		attached.Anchor.strWorldOccurrenceId = appendedPattern.WorldOccurrences.front().strOccurrenceId;
		attached.Transform.PositionOffset = {0.02, -0.03, 0.98};
		attached.Transform.RotationDegrees = {0., -89.3, -0.8};
		RequireEditorStep(
			effectEditor.Set_PresentationBox(patternId, attached, status),
			status,
			"attach appended V1 to exact gun in Box Detail");
		RequireEditorRoundtrip(effectEditor);

		const auto beforeRepeat = EditorPattern(effectEditor, patternId);

		RequireEditorStep(
			effectEditor.Duplicate_TimelineSelection(patternId, {}, {attached.strOccurrenceId}, status),
			status,
			"repeat appended gun V1");

		const auto afterRepeat = EditorPattern(effectEditor, patternId);

		Require(
			afterRepeat.WorldOccurrences == beforeRepeat.WorldOccurrences &&
				afterRepeat.PresentationOccurrences.size() == beforeRepeat.PresentationOccurrences.size() + 1u,
			"repeating appended V1 copied the gun or failed to copy the Effect");

		auto expected = attached;
		expected.strOccurrenceId = afterRepeat.PresentationOccurrences.back().strOccurrenceId;
		expected.iStartMs = afterRepeat.PresentationOccurrences.back().iStartMs;
		Require(
			afterRepeat.PresentationOccurrences.back() == expected,
			"V1 repeat lost its exact gun anchor or local transform");
		RequireEditorRoundtrip(effectEditor);
	}
}

// 호출 위치 · Run_KoukuPreviewTransportContractTests
// 검사 조건 중 effectResource != source.PresentationResources.end()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyKoukuPreviewTransportContracts()
{
	using namespace Client;
	const auto sourceRoot = CProjectDataRoot::Get();

	const auto scratchRoot =
		filesystem::temp_directory_path() /
		("LostArkKoukuPreviewTransport-" + to_string(GetCurrentProcessId()) + "-" + to_string(GetTickCount64()));
	SCOPED_TEST_DIRECTORY cleanup(scratchRoot);
	const auto dataRoot = scratchRoot / "Data";
	const auto relativeSource = filesystem::path("KoukuSaydon/KoukuSaydonComposition.json");
	const auto sourcePath = dataRoot / relativeSource;

	for (const char* profile : {"MN_RPCT_05", "MN_RPCT_06", "MN_RPCT_07", "MN_RPCZ_00"})
	{
		const auto relative =
			filesystem::path("Animation/Reference/KoukuSaydon") / (string(profile) + ".actionreference.json");

		Require(
			CopyFixture(sourceRoot / relative, dataRoot / relative),
			"could not copy preview transport action reference");
	}

	KOUKU_SAYDON_COMPOSITION_DOCUMENT source;
	string status;

	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Parse_Text(ReadText(sourceRoot / relativeSource), source, status),
		status,
		"parse preview transport source");

	const auto owner = std::find_if(source.Patterns.begin(), source.Patterns.end(), Has_AnimatedMnRpct06Opening);
	const auto resource =
		std::find_if(source.PresentationResources.begin(), source.PresentationResources.end(), Is_GeometryCollider);

	Require(
		owner != source.Patterns.end() && resource != source.PresentationResources.end(),
		"preview transport fixture needs a real hammer actor and Collider resource");

	const auto patternId = owner->strPatternId;
	// Use a finite real animation, with no unrelated lanes extending the endpoint.
	owner->Stages.resize(1u);
	// 실제 편집 원본은 별도 Pattern 수명을 가질 수 있다. 이 검사는 한 Stage의 끝을 재생 경계로 사용한다.
	owner->iDurationMs = 0u;
	owner->Stages.front().bRetargetOnEnter = false;
	owner->Stages.front().RetargetTarget.reset();
	owner->BossMotion.reset();

	for (auto& pattern : source.Patterns)
	{
		pattern.strAuthoringStatus = "DRAFT";
	}

	for (auto& existingBundle : source.Bundles)
	{
		existingBundle.strAuthoringStatus = "DRAFT";
	}

	source.PlayAllPatternIds.clear();
	owner->PresentationOccurrences.clear();
	owner->WorldOccurrences.clear();
	owner->SceneProfileOccurrences.clear();
	owner->LogicOccurrences.clear();
	owner->SummonOccurrences.clear();

	const auto duration = owner->Stages.front().iDurationMs;
	KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE collider;
	collider.strOccurrenceId = patternId + ".presentation." + to_string(owner->iNextPresentationOccurrenceOrdinal++);
	collider.strResourceId = resource->strResourceId;
	collider.iStartMs = 100u;
	collider.iDurationMs = 600u;
	collider.Anchor.strBoneTarget = "WEAPON";
	collider.Anchor.strBone = "b_rpct_01";
	collider.Anchor.bFollowBoss = true;
	owner->PresentationOccurrences.push_back(collider);

	auto laterCollider = collider;
	laterCollider.strOccurrenceId =
		patternId + ".presentation." + to_string(owner->iNextPresentationOccurrenceOrdinal++);
	laterCollider.iStartMs = 800u;
	laterCollider.iDurationMs = 200u;
	owner->PresentationOccurrences.push_back(laterCollider);

	auto sharedCollider = collider;
	sharedCollider.strOccurrenceId =
		patternId + ".presentation." + to_string(owner->iNextPresentationOccurrenceOrdinal++);
	owner->PresentationOccurrences.push_back(sharedCollider);
	array<KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE, 2u> effects;

	// 판단 1. 여러 이펙트에 서로 다른 미리보기 상태를 마련해 일시정지·재시도 뒤에도 어느 occurrence의 transport가 유지됐는지 구별한다.
	for (size_t i = 0u; i < effects.size(); ++i)
	{
		const auto effectResource = std::find_if(
			source.PresentationResources.begin(),
			source.PresentationResources.end(),
			[&](const auto& row)
			{
				return row.eKind == KOUKU_SAYDON_PRESENTATION_KIND::EFFECT &&
					   row.strResourceKind == (i == 0u ? "LEAF" : "GROUP");
			});

		Require(
			effectResource != source.PresentationResources.end(),
			"geometry fixture needs V2 LEAF and GROUP resources");
		auto& effect = effects[i];
		effect.strOccurrenceId = patternId + ".presentation." + to_string(owner->iNextPresentationOccurrenceOrdinal++);
		effect.strResourceId = effectResource->strResourceId;
		effect.iStartMs = 100u;
		effect.iDurationMs = 600u;
		effect.Anchor.bFollowBoss = true;
		owner->PresentationOccurrences.push_back(effect);
	}

	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION contact;
	contact.strLogicId = "koukusaydon.g1.logic." + to_string(source.iNextLogicOrdinal++);
	contact.strDisplayName = "Native Collider Apply contact";
	contact.strLogicType = "TRIGGER";
	source.Logics.push_back(contact);
	KOUKU_SAYDON_COMPOSITION_FOLDER folder;
	folder.strFolderId = "koukusaydon.folder." + to_string(source.iNextFolderOrdinal++);
	folder.strGateId = owner->strGateId;
	folder.strDisplayName = "Preview transport fixture";
	source.Folders.push_back(folder);
	KOUKU_SAYDON_COMPOSITION_BUNDLE bundle;
	bundle.strBundleId = "koukusaydon.bundle." + to_string(source.iNextBundleOrdinal++);
	bundle.strGateId = folder.strGateId;
	bundle.strFolderId = folder.strFolderId;
	bundle.strDisplayName = "Preview transport fixture";
	bundle.Members.push_back(
		{bundle.strBundleId + ".member." + to_string(bundle.iNextMemberOrdinal++), patternId, 100u});
	source.Bundles.push_back(bundle);
	Require(
		WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(source)),
		"could not write preview transport fixture");
	SCOPED_ENVIRONMENT_VARIABLE environment(L"LOSTARK_PROJECT_DATA_ROOT");

	Require(environment.Set(dataRoot), "could not select preview transport scratch root");
	CKoukuCompositionWorkbench workbenchHost;
	auto& workbench = workbenchHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

	RequireEditorStep(workbench.Reload(status), status, "load preview transport fixture");

	const auto baseline = workbench.Get_Composition();
	const auto bytes = ReadText(sourcePath);
	const auto generation = workbench.Get_DraftGeneration();
	const auto expectPattern =
		[&](const uint32_t expectedClock, const bool_t expectedPaused, const KOUKU_SAYDON_COMPOSITION_PATTERN& expected)
	{
		KOUKU_SAYDON_COMPOSITION_PATTERN actual;
		uint32_t clock = 0u;
		bool_t paused = false;
		string target;

		Require(
			workbench.Consume_PatternPreviewRequest(actual, clock, paused, target),
			"Pattern preview request was missing");
		Require(actual == expected, "Pattern preview changed the authored content");
		RequireEditorStep(
			clock == expectedClock,
			"expected " + to_string(expectedClock) + " ms, received " + to_string(clock),
			"Pattern transport clock");
		Require(
			paused == expectedPaused && target.empty(),
			"Pattern preview changed the pause flag or target override");
		Require(
			!workbench.Consume_PatternPreviewRequest(actual, clock, paused, target),
			"Pattern preview request was not one-shot");
	};
	const auto expectTransport = [&](const KOUKU_PREVIEW_TRANSPORT expected, const uint32_t expectedClock)
	{
		KOUKU_PREVIEW_TRANSPORT command = KOUKU_PREVIEW_TRANSPORT::NONE;
		uint32_t clock = 0u;

		Require(
			workbench.Consume_PreviewTransportRequest(command, clock) && command == expected && clock == expectedClock,
			"Preview transport changed the requested operation or clock");
		Require(
			!workbench.Consume_PreviewTransportRequest(command, clock),
			"Preview transport request was not one-shot");
	};
	const auto expected = EditorPattern(workbench, patternId);
	KOUKU_PREVIEW_STATE repeatedFailure;
	repeatedFailure.strStatus = "Actor preview could not stage its selected model.";

	for (unsigned retry = 0u; retry < 2u; ++retry)
	{
		RequireEditorStep(
			workbench.Request_PatternPreview(patternId, 0u, status),
			status,
			"request Pattern after the same staging failure");
		expectPattern(0u, false, expected);
		workbench.Set_PreviewState(repeatedFailure);
		Require(
			workbench.Get_Status() == repeatedFailure.strStatus,
			"repeated Pattern failure left the request acknowledgement visible");
	}

	KOUKU_PREVIEW_STATE steadyState;
	steadyState.strStatus = "Pattern preview ready.";
	workbench.Set_PreviewState(steadyState);
	Require(
		!workbench.Set_PatternDuration("absent.pattern", 1000u, status),
		"invalid edit fixture unexpectedly succeeded");

	const auto editStatus = workbench.Get_Status();

	for (unsigned frame = 0u; frame < 3u; ++frame)
	{
		workbench.Set_PreviewState(steadyState);
	}

	Require(workbench.Get_Status() == editStatus, "unchanged frame status erased the unrelated edit diagnostic");
	workbench.Set_PreviewState({});
	workbench.Set_ServerPlayPreparationPending(true);
	Require(
		!workbench.Request_PatternPreview(patternId, 321u, status),
		"pending Server preparation accepted a cold local Pattern Play");
	Require(
		!workbench.Request_PatternScrub(patternId, 321u, status),
		"pending Server preparation accepted a cold local Pattern scrub");
	{
		KOUKU_SAYDON_COMPOSITION_PATTERN pending;
		uint32_t clock = 0u;
		bool_t paused = false;
		string target;

		Require(
			!workbench.Consume_PatternPreviewRequest(pending, clock, paused, target),
			"rejected cold local transport queued a Pattern preview");
	}
	Require(
		workbench.Get_Composition() == baseline && workbench.Get_DraftGeneration() == generation &&
			ReadText(sourcePath) == bytes,
		"pending Server transport rejection changed draft or saved source");
	workbench.Set_ServerPlayPreparationPending(false);
	Require(!workbench.Request_PreviewPause(), "inactive preview accepted Pause");
	RequireEditorStep(workbench.Request_PatternScrub(patternId, 321u, status), status, "cold Pattern ruler seek");
	expectPattern(321u, true, expected);
	RequireEditorStep(workbench.Request_PatternScrub(patternId, 600000u, status), status, "cold Pattern endpoint seek");
	expectPattern(duration, true, expected);
	RequireEditorStep(
		workbench.Request_PatternPreview(patternId, duration, status),
		status,
		"Play from Pattern endpoint");
	expectPattern(0u, false, expected);
	RequireEditorStep(
		workbench.Request_PatternPreview(patternId, 250u, status, true),
		status,
		"explicit paused Pattern start");
	expectPattern(250u, true, expected);
	RequireEditorStep(
		workbench.Request_PatternPreview(patternId, 654u, status),
		status,
		"queue Pattern before its first frame");
	Require(workbench.Request_PreviewPause(), "pending Pattern refused Pause before its first frame");
	expectPattern(654u, true, expected);

	KOUKU_PREVIEW_STATE state;
	state.bPlaying = true;
	state.strPatternId = patternId;
	state.iDurationMs = duration;
	state.iClockMs = 432u;
	workbench.Set_PreviewState(state);
	workbench.Set_ServerPlayPreparationPending(true);
	Require(
		!workbench.Request_PatternPreview(patternId, 777u, status) &&
			!workbench.Request_PatternScrub(patternId, 777u, status) && !workbench.Request_PreviewResume(),
		"pending Server preparation accepted live local Pattern transport");
	{
		KOUKU_PREVIEW_TRANSPORT command = KOUKU_PREVIEW_TRANSPORT::NONE;
		uint32_t clock = 0u;

		Require(
			!workbench.Consume_PreviewTransportRequest(command, clock),
			"rejected live local transport queued a resume or seek");
	}
	Require(workbench.Request_PreviewPause(), "pending Server preparation blocked a local pause");
	expectTransport(KOUKU_PREVIEW_TRANSPORT::PAUSE, 432u);
	workbench.Set_ServerPlayPreparationPending(false);
	auto& test = const_cast<KOUKU_SAYDON_PATTERN_TEST_SNAPSHOT&>(CKoukuSaydonPatternTestService::Get().Get_Snapshot());

	for (const auto serverState :
		 {KOUKU_SAYDON_PATTERN_TEST_STATE::REQUEST_PENDING,
		  KOUKU_SAYDON_PATTERN_TEST_STATE::QUEUED,
		  KOUKU_SAYDON_PATTERN_TEST_STATE::ACTIVE})
	{
		test.eState = serverState;
		Require(
			!workbench.Request_PatternPreview(patternId, 777u, status) &&
				!workbench.Request_PatternScrub(patternId, 777u, status) && !workbench.Request_PreviewResume(),
			"in-flight Server playback accepted local Pattern transport");
	}

	test = {};
	Require(workbench.Request_PreviewPause(), "running Pattern refused Pause");
	expectTransport(KOUKU_PREVIEW_TRANSPORT::PAUSE, 432u);

	for (const bool_t paused : {false, true})
	{
		state.bPaused = paused;
		workbench.Set_PreviewState(state);
		RequireEditorStep(workbench.Request_PatternScrub(patternId, 543u, status), status, "live Pattern ruler seek");
		expectTransport(KOUKU_PREVIEW_TRANSPORT::SEEK, 543u);
		RequireEditorStep(
			workbench.Request_PatternScrub(patternId, 600000u, status),
			status,
			"live Pattern endpoint seek");
		expectTransport(KOUKU_PREVIEW_TRANSPORT::SEEK, duration);
	}

	state.bPaused = true;
	state.iClockMs = 543u;
	workbench.Set_PreviewState(state);

	auto edited = collider;
	edited.Transform.PositionOffset = {0.25, -0.5, 1.5};
	edited.Transform.Scale = {0.5, 0.75, 1.25};

	auto editedPattern = expected;

	for (auto& row : editedPattern.PresentationOccurrences)
	{
		if (row.strOccurrenceId == edited.strOccurrenceId)
		{
			row = edited;
		}
	}

	RequireEditorStep(
		workbench.Request_ColliderBoxPreview(patternId, edited, status),
		status,
		"paused Collider Detail refresh");
	expectPattern(543u, true, editedPattern);
	state.iClockMs = duration;
	workbench.Set_PreviewState(state);
	RequireEditorStep(
		workbench.Request_ColliderBoxPreview(patternId, edited, status),
		status,
		"paused endpoint Collider Detail refresh");
	expectPattern(duration, true, editedPattern);
	state.strPatternId = "other.preview";
	workbench.Set_PreviewState(state);
	RequireEditorStep(
		workbench.Request_ColliderBoxPreview(patternId, edited, status),
		status,
		"Collider preview from another paused owner");
	expectPattern(collider.iStartMs, false, editedPattern);
	workbench.Set_PreviewState({});
	RequireEditorStep(workbench.Request_PatternScrub(patternId, 321u, status), status, "retain valid pending scrub");
	Require(!workbench.Request_PatternScrub("absent.pattern", 654u, status), "unknown Pattern scrub was accepted");
	expectPattern(321u, true, expected);

	RequireEditorStep(
		workbench.Select_BundleById(bundle.strBundleId, status),
		status,
		"select preview transport bundle");

	const auto bundleDuration = duration + 100u;
	const auto expectBundle = [&](const uint32_t expectedClock)
	{
		string id;
		uint32_t clock = 0u;
		bool_t paused = false;

		Require(
			workbench.Consume_BundlePreviewRequest(id, clock, paused) && id == bundle.strBundleId &&
				clock == expectedClock && paused,
			"Bundle scrub lost its identity, endpoint or paused state");
		Require(!workbench.Consume_BundlePreviewRequest(id, clock, paused), "Bundle scrub request was not one-shot");
	};

	workbench.Set_ServerPlayPreparationPending(true);
	Require(!workbench.Request_BundleScrub(321u), "pending Server preparation accepted a cold local Bundle scrub");
	{
		string id;
		uint32_t clock = 0u;
		bool_t paused = false;

		Require(
			!workbench.Consume_BundlePreviewRequest(id, clock, paused),
			"rejected cold local transport queued a Bundle preview");
	}
	workbench.Set_ServerPlayPreparationPending(false);

	for (unsigned retry = 0u; retry < 2u; ++retry)
	{
		Require(workbench.Request_BundleScrub(0u), "request Bundle after the same staging failure");
		expectBundle(0u);
		workbench.Set_PreviewState(repeatedFailure);
		Require(
			workbench.Get_Status() == repeatedFailure.strStatus,
			"repeated Bundle failure left the request acknowledgement visible");
	}

	Require(workbench.Request_BundleScrub(321u), "cold Bundle ruler seek failed");
	expectBundle(321u);
	Require(workbench.Request_BundleScrub(600000u), "cold Bundle endpoint seek failed");
	expectBundle(bundleDuration);
	state.strPatternId = bundle.strBundleId;
	state.iDurationMs = bundleDuration;
	state.iClockMs = 432u;

	for (const bool_t paused : {false, true})
	{
		state.bPlaying = true;
		state.bPaused = paused;
		workbench.Set_PreviewState(state);
		workbench.Set_ServerPlayPreparationPending(true);
		Require(
			!workbench.Request_BundleScrub(777u) && !workbench.Request_PreviewResume(),
			"pending Server preparation accepted live local Bundle transport");
		workbench.Set_ServerPlayPreparationPending(false);
		test.eState = KOUKU_SAYDON_PATTERN_TEST_STATE::ACTIVE;
		Require(
			!workbench.Request_BundleScrub(777u) && !workbench.Request_PreviewResume(),
			"active Server playback accepted live local Bundle transport");
		test = {};
		Require(workbench.Request_PreviewPause(), "Bundle refused Pause");
		expectTransport(KOUKU_PREVIEW_TRANSPORT::PAUSE, 432u);
		Require(workbench.Request_BundleScrub(543u), "live Bundle ruler seek failed");
		expectTransport(KOUKU_PREVIEW_TRANSPORT::SEEK, 543u);
		Require(workbench.Request_BundleScrub(600000u), "live Bundle endpoint seek failed");
		expectTransport(KOUKU_PREVIEW_TRANSPORT::SEEK, bundleDuration);
	}

	// Live Detail geometry uses an overlay, preserving the existing playback session and authored data.
	uint32_t geometryCheck = 0u;
	const auto expectGeometry = [&](const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& expectedBox)
	{
		const auto authored = ranges::find(
			expected.PresentationOccurrences,
			expectedBox.strOccurrenceId,
			&Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE::strOccurrenceId);

		Require(authored != expected.PresentationOccurrences.end(), "geometry fixture occurrence is missing");

		auto expectedOverlay = *authored;
		expectedOverlay.Transform.PositionOffset = expectedBox.Transform.PositionOffset;
		expectedOverlay.Transform.RotationDegrees = expectedBox.Transform.RotationDegrees;
		expectedOverlay.Transform.Scale = expectedBox.Transform.Scale;

		const auto kind = ranges::find(
			source.PresentationResources,
			expectedBox.strResourceId,
			&Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE::strResourceId);

		if (kind != source.PresentationResources.end() && (kind->eKind == KOUKU_SAYDON_PRESENTATION_KIND::EFFECT ||
														   kind->eKind == KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER))
		{
			expectedOverlay.Anchor.strAnchorKind = expectedBox.Anchor.strAnchorKind;
			expectedOverlay.Anchor.bFollowBoss = expectedBox.Anchor.bFollowBoss;
			expectedOverlay.Anchor.strBone = expectedBox.Anchor.strBone;
			expectedOverlay.Anchor.strBoneTarget = expectedBox.Anchor.strBoneTarget;
			expectedOverlay.Anchor.strBoneRotation = expectedBox.Anchor.strBoneRotation;
			expectedOverlay.Anchor.strWorldId = expectedBox.Anchor.strWorldId;
			expectedOverlay.Anchor.strWorldOccurrenceId = expectedBox.Anchor.strWorldOccurrenceId;
			expectedOverlay.Anchor.iWorldEmissionIndex = expectedBox.Anchor.iWorldEmissionIndex;
		}

		KOUKU_PRESENTATION_GEOMETRY_PREVIEW_REQUEST request;

		Require(
			workbench.Consume_PresentationGeometryPreviewRequest(request) && request.strPatternId == patternId &&
				request.Occurrence == expectedOverlay,
			("live Collider geometry lost its identity or changed unrelated fields at check " +
			 to_string(++geometryCheck))
				.c_str());
	};
	const auto expectNoRestart = [&]()
	{
		KOUKU_SAYDON_COMPOSITION_PATTERN pending;
		KOUKU_PREVIEW_TRANSPORT command;
		string id, target;
		uint32_t clock = 0u;
		bool_t paused = false;

		Require(
			!workbench.Consume_PatternPreviewRequest(pending, clock, paused, target) &&
				!workbench.Consume_BundlePreviewRequest(id, clock, paused) &&
				!workbench.Consume_PreviewTransportRequest(command, clock),
			"live Collider edit restarted, sought or stopped its preview");
	};
	KOUKU_PRESENTATION_GEOMETRY_PREVIEW_REQUEST noGeometry;
	auto latestGeometry = edited;
	latestGeometry.Transform.RotationDegrees = {12.0, 34.0, -56.0};
	latestGeometry.Anchor.strBone = "fixture_preview_bone";

	for (const bool_t paused : {false, true})
	{
		state.strPatternId = patternId;
		state.iDurationMs = duration;
		state.iClockMs = 543u;
		state.bPaused = paused;
		workbench.Set_PreviewState(state);
		RequireEditorStep(
			workbench.Request_PresentationGeometryPreview(patternId, edited, status),
			status,
			"first live Collider drag");

		auto detail = latestGeometry;
		detail.iStartMs = 999999u;
		detail.iDurationMs = 0u;
		detail.Anchor.strLogicOccurrenceId = "unapplied.logic";
		RequireEditorStep(
			workbench.Request_PresentationGeometryPreview(patternId, detail, status),
			status,
			"coalesced live Collider drag");

		auto invalid = edited;
		invalid.Transform.Scale[0] = 0.0;
		Require(
			!workbench.Request_PresentationGeometryPreview(patternId, invalid, status),
			"invalid live Collider scale was accepted");
		invalid = edited;
		invalid.Transform.PositionOffset[0] = numeric_limits<double>::quiet_NaN();
		Require(
			!workbench.Request_PresentationGeometryPreview(patternId, invalid, status),
			"nonfinite live Collider position was accepted");
		invalid = edited;
		invalid.strResourceId = "missing.resource";
		Require(
			!workbench.Request_PresentationGeometryPreview(patternId, invalid, status),
			"wrong live Collider resource was accepted");
		expectGeometry(latestGeometry);
		Require(!workbench.Consume_PresentationGeometryPreviewRequest(noGeometry), "live drag was not coalesced");
		expectNoRestart();
		Require(workbench.Request_PreviewPause(), "live Collider edit lost its active preview");
		expectTransport(KOUKU_PREVIEW_TRANSPORT::PAUSE, 543u);
		workbench.Cancel_PresentationGeometryPreview();
		expectGeometry(collider);
		expectNoRestart();
	}

	state.strPatternId = bundle.strBundleId;
	state.iDurationMs = bundleDuration;
	state.iClockMs = bundleDuration;
	state.bPaused = true;
	workbench.Set_PreviewState(state);
	RequireEditorStep(
		workbench.Request_PresentationGeometryPreview(patternId, edited, status),
		status,
		"Bundle member geometry at endpoint");
	expectGeometry(edited);
	expectNoRestart();
	Require(workbench.Request_PreviewPause(), "member geometry lost its Bundle preview");
	expectTransport(KOUKU_PREVIEW_TRANSPORT::PAUSE, bundleDuration);

	auto laterGeometry = laterCollider;
	laterGeometry.Transform.Scale = {2.0, 3.0, 4.0};
	RequireEditorStep(
		workbench.Request_PresentationGeometryPreview(patternId, laterGeometry, status),
		status,
		"switch live Collider selection");
	expectGeometry(laterGeometry);
	expectNoRestart();
	RequireEditorStep(workbench.Select_PatternById(patternId, status), status, "switch Bundle hierarchy to Pattern");
	Require(
		!workbench.Consume_PresentationGeometryPreviewRequest(noGeometry),
		"hierarchy Reset kept a stale geometry request");
	expectTransport(KOUKU_PREVIEW_TRANSPORT::STOP, 0u);
	state.strPatternId = patternId;
	state.iDurationMs = duration;
	state.iClockMs = 543u;
	workbench.Set_PreviewState(state);
	RequireEditorStep(
		workbench.Request_PresentationGeometryPreview(patternId, laterGeometry, status),
		status,
		"geometry before Detail selection sync");
	expectGeometry(laterGeometry);
	RequireEditorStep(
		workbench.Select_PatternById(patternId, status),
		status,
		"selection synchronization preserves pending Collider geometry");
	expectNoRestart();
	Require(
		workbench.Is_Dirty() && !workbench.Consume_PresentationGeometryPreviewRequest(noGeometry),
		"selection discarded pending Collider geometry or queued a revert");
	RequireEditorStep(
		workbench.Request_PresentationGeometryPreview(patternId, laterGeometry, status),
		status,
		"select later Collider before explicit Revert");
	expectGeometry(laterGeometry);
	workbench.Cancel_PresentationGeometryPreview();
	expectGeometry(laterCollider);
	RequireEditorStep(
		workbench.Request_PresentationGeometryPreview(patternId, edited, status),
		status,
		"select first Collider before explicit Revert");
	expectGeometry(edited);
	workbench.Cancel_PresentationGeometryPreview();
	expectGeometry(collider);
	Require(!workbench.Is_Dirty(), "explicit Collider Revert left pending geometry");

	workbench.Set_PreviewState({});
	RequireEditorStep(workbench.Request_PatternScrub(patternId, 321u, status), status, "set inactive geometry cursor");
	expectPattern(321u, true, expected);
	RequireEditorStep(
		workbench.Request_PresentationGeometryPreview(patternId, edited, status),
		status,
		"cold geometry preview at cursor");
	RequireEditorStep(
		workbench.Request_PresentationGeometryPreview(patternId, latestGeometry, status),
		status,
		"update pending cold geometry preview");

	auto coldGeometryPattern = expected;

	for (auto& row : coldGeometryPattern.PresentationOccurrences)
	{
		if (row.strOccurrenceId == latestGeometry.strOccurrenceId)
		{
			row.Transform.PositionOffset = latestGeometry.Transform.PositionOffset;
			row.Transform.RotationDegrees = latestGeometry.Transform.RotationDegrees;
			row.Transform.Scale = latestGeometry.Transform.Scale;
			row.Anchor.strBone = latestGeometry.Anchor.strBone;
		}
	}

	expectPattern(321u, true, coldGeometryPattern);
	expectGeometry(latestGeometry);
	workbench.Cancel_PresentationGeometryPreview();
	expectGeometry(collider);
	RequireEditorStep(
		workbench.Request_PatternScrub(patternId, duration, status),
		status,
		"set inactive geometry endpoint");
	expectPattern(duration, true, expected);
	RequireEditorStep(
		workbench.Request_PresentationGeometryPreview(patternId, edited, status),
		status,
		"cold endpoint geometry preview");
	workbench.Cancel_PresentationGeometryPreview();
	expectPattern(duration, true, expected);
	expectGeometry(collider);
	Require(!workbench.Consume_PresentationGeometryPreviewRequest(noGeometry), "cancel left stale live geometry");
	expectNoRestart();
	// V2 LEAF/GROUP geometry stays on the actor timeline and is staged for Save.
	state.strPatternId = patternId;
	state.bPlaying = true;
	state.iClockMs = 543u;
	state.iDurationMs = duration;

	for (const auto& effect : effects)
	{
		for (const bool_t paused : {false, true})
		{
			state.bPaused = paused;
			workbench.Set_PreviewState(state);

			auto live = effect;
			live.Transform.PositionOffset = {1.25, -2.5, 3.75};
			live.Transform.RotationDegrees = {15.0, 90.0, -10.0};
			live.Transform.Scale = {2.0, 0.5, 1.5};
			RequireEditorStep(
				workbench.Request_PresentationGeometryPreview(patternId, live, status),
				status,
				"live V2 geometry on Pattern actor");
			expectGeometry(live);
			expectNoRestart();
			Require(
				workbench.Is_Dirty() && workbench.Get_Composition() == baseline &&
					workbench.Get_DraftGeneration() == generation && ReadText(sourcePath) == bytes,
				"Effect geometry did not enable Save or prematurely committed authored data");
			Require(workbench.Request_PreviewPause(), "Effect geometry lost actor playback");
			expectTransport(KOUKU_PREVIEW_TRANSPORT::PAUSE, 543u);
			workbench.Cancel_PresentationGeometryPreview();
			expectGeometry(effect);
			expectNoRestart();
			Require(!workbench.Is_Dirty(), "Effect Revert left a geometry save candidate");
		}
	}

	state.strPatternId = bundle.strBundleId;
	state.iClockMs = bundleDuration;
	state.bPaused = true;
	workbench.Set_PreviewState(state);

	auto liveEffect = effects.front();
	liveEffect.Transform.PositionOffset = {2.0, 3.0, 4.0};
	liveEffect.Transform.RotationDegrees = {0.0, 35.0, 0.0};
	liveEffect.Transform.Scale = {1.5, 2.5, 3.5};
	RequireEditorStep(
		workbench.Request_PresentationGeometryPreview(patternId, liveEffect, status),
		status,
		"V2 Bundle member endpoint geometry");
	expectGeometry(liveEffect);
	expectNoRestart();
	workbench.Cancel_PresentationGeometryPreview();
	expectGeometry(effects.front());
	workbench.Set_PreviewState({});
	RequireEditorStep(workbench.Request_PatternScrub(patternId, 321u, status), status, "V2 inactive cursor");
	expectPattern(321u, true, expected);
	RequireEditorStep(
		workbench.Request_PresentationGeometryPreview(patternId, liveEffect, status),
		status,
		"V2 cold geometry actor Preview");

	auto coldEffectPattern = expected;

	for (auto& row : coldEffectPattern.PresentationOccurrences)
	{
		if (row.strOccurrenceId == liveEffect.strOccurrenceId)
		{
			row.Transform.PositionOffset = liveEffect.Transform.PositionOffset;
			row.Transform.RotationDegrees = liveEffect.Transform.RotationDegrees;
			row.Transform.Scale = liveEffect.Transform.Scale;
		}
	}

	expectPattern(321u, true, coldEffectPattern);
	expectGeometry(liveEffect);
	workbench.Cancel_PresentationGeometryPreview();
	expectGeometry(effects.front());
	Require(!workbench.Is_Dirty(), "cold V2 Revert left pending geometry");
	KOUKU_PRESENTATION_PREVIEW_REQUEST standalone;

	Require(
		!workbench.Consume_PresentationPreviewRequest(standalone),
		"transport unexpectedly queued standalone presentation");
	Require(
		workbench.Get_Composition() == baseline && !workbench.Is_Dirty() &&
			workbench.Get_DraftGeneration() == generation && ReadText(sourcePath) == bytes,
		"Preview transport mutated or saved authored data");

	// Collider Detail must commit the selected definition and its link together.
	workbench.Set_PreviewState({});
	Require(
		!workbench.Connect_ColliderLogic(patternId, collider, contact.strLogicId, status) && !status.empty(),
		"name-only Trigger silently created a Collider link");
	contact.strTriggerKind = "OBJECT_CONTACT";
	contact.Attachment.fTargetRadiusM = 1.0;
	Require(
		!workbench.Set_ColliderLogicValues(patternId, collider, contact, status) && !status.empty(),
		"contact without target cards was accepted");
	Require(
		workbench.Get_Composition() == baseline && !workbench.Is_Dirty() &&
			workbench.Get_DraftGeneration() == generation && ReadText(sourcePath) == bytes,
		"failed Collider Apply consumed a window ID, changed the definition, draft or saved source");
	string worldId, targetId;

	RequireEditorStep(
		workbench.Create_World("Native contact target", "world.object.instance.kouku.card", worldId, status),
		status,
		"create contact target definition");
	RequireEditorStep(
		workbench.Append_WorldBox(patternId, worldId, 0u, duration, targetId, status),
		status,
		"place a contact target covering both strikes");
	contact.BossMovement.TargetWorldOccurrenceIds = {targetId};

	const auto findCollider = [&](const string& id)
	{
		const auto& rows = EditorPattern(workbench, patternId).PresentationOccurrences;
		const auto found =
			ranges::find(rows, id, &Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE::strOccurrenceId);

		Require(found != rows.end(), "Collider Apply lost its occurrence");
		return *found;
	};
	const auto initialOrdinal = EditorPattern(workbench, patternId).iNextLogicOccurrenceOrdinal;

	RequireEditorStep(
		workbench.Set_ColliderLogicValues(patternId, edited, contact, status),
		status,
		"apply typed Trigger, Collider values and window link atomically");

	const auto firstWindow = findCollider(collider.strOccurrenceId).Anchor.strLogicOccurrenceId;
	auto expectedCollider = edited;
	expectedCollider.Anchor.strLogicOccurrenceId = firstWindow;
	Require(
		!firstWindow.empty() && findCollider(collider.strOccurrenceId) == expectedCollider &&
			EditorPattern(workbench, patternId).iNextLogicOccurrenceOrdinal == initialOrdinal + 1u,
		"Apply Values failed to preserve the Collider pose, timing or one new link");
	RequireEditorStep(
		workbench.Connect_ColliderLogic(patternId, laterCollider, contact.strLogicId, status),
		status,
		"connect a later strike without reusing the first strike clock");

	const auto secondWindow = findCollider(laterCollider.strOccurrenceId).Anchor.strLogicOccurrenceId;

	Require(
		secondWindow != firstWindow && findCollider(laterCollider.strOccurrenceId).iStartMs == 800u &&
			findCollider(laterCollider.strOccurrenceId).iDurationMs == 200u &&
			EditorPattern(workbench, patternId).iNextLogicOccurrenceOrdinal == initialOrdinal + 2u,
		"later Collider connection moved to the first window or reused its link");
	RequireEditorStep(
		workbench.Connect_ColliderLogic(patternId, sharedCollider, contact.strLogicId, status),
		status,
		"reuse the exact same contact interval");
	Require(
		findCollider(sharedCollider.strOccurrenceId).Anchor.strLogicOccurrenceId == firstWindow &&
			EditorPattern(workbench, patternId).iNextLogicOccurrenceOrdinal == initialOrdinal + 2u,
		"matching contact interval duplicated its window");
	sharedCollider.Anchor.strLogicOccurrenceId = secondWindow;
	RequireEditorStep(
		workbench.Connect_ColliderLogic(patternId, sharedCollider, contact.strLogicId, status),
		status,
		"explicit Shared selection uses the selected later window");
	Require(
		findCollider(sharedCollider.strOccurrenceId).Anchor.strLogicOccurrenceId == secondWindow &&
			findCollider(sharedCollider.strOccurrenceId).iStartMs == 800u &&
			findCollider(sharedCollider.strOccurrenceId).iDurationMs == 200u,
		"explicit Shared selection failed to preserve the selected window clock");

	auto resizedTrigger = findCollider(laterCollider.strOccurrenceId);
	resizedTrigger.iStartMs = 700u;
	resizedTrigger.iDurationMs = 300u;
	resizedTrigger.Transform.Scale = {2.0, 3.0, 2.0};

	auto expectedShared = findCollider(sharedCollider.strOccurrenceId);
	expectedShared.iStartMs = resizedTrigger.iStartMs;
	expectedShared.iDurationMs = resizedTrigger.iDurationMs;
	RequireEditorStep(
		workbench.Set_ColliderLogicValues(patternId, resizedTrigger, contact, status),
		status,
		"resize an already linked Trigger from Collider Apply Values");

	const auto& resizedWindows = EditorPattern(workbench, patternId).LogicOccurrences;
	const auto resizedWindow =
		ranges::find(resizedWindows, secondWindow, &Client::KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE::strOccurrenceId);

	Require(
		resizedWindow != resizedWindows.end() && resizedWindow->iStartMs == 700u &&
			resizedWindow->iDurationMs == 300u && findCollider(laterCollider.strOccurrenceId) == resizedTrigger &&
			findCollider(sharedCollider.strOccurrenceId) == expectedShared &&
			findCollider(collider.strOccurrenceId) == expectedCollider &&
			EditorPattern(workbench, patternId).iNextLogicOccurrenceOrdinal == initialOrdinal + 2u,
		"Trigger Apply Values discarded Collider timing/size, failed to synchronize its shared window, or moved another strike");

	const auto beforeRejectedResize = workbench.Get_Composition();
	auto invalidResize = resizedTrigger;
	invalidResize.iDurationMs = duration + 1u;
	Require(
		!workbench.Set_ColliderLogicValues(patternId, invalidResize, contact, status) &&
			workbench.Get_Composition() == beforeRejectedResize,
		"invalid Trigger resize changed the linked window or another Collider");

	const auto stageId = EditorPattern(workbench, patternId).Stages.front().strStageId;

	Require(
		!EditorPattern(workbench, patternId).Stages.front().bRetargetOnEnter,
		"absent retargetOnEnter did not default to false");
	RequireEditorStep(
		workbench.Set_StageRetargetOnEnter(patternId, stageId, true, status),
		status,
		"enable player retarget at Stage entry");
	Require(
		EditorPattern(workbench, patternId).Stages.front().bRetargetOnEnter,
		"stage retarget edit was ignored by the authoring document");
	RequireEditorRoundtrip(workbench);
	Require(
		EditorPattern(workbench, patternId).Stages.front().bRetargetOnEnter &&
			findCollider(collider.strOccurrenceId) == expectedCollider &&
			findCollider(laterCollider.strOccurrenceId) == resizedTrigger &&
			findCollider(sharedCollider.strOccurrenceId) == expectedShared,
		"Save/Reload dropped Stage retarget or the Collider definition/window timing and geometry");

	for (const auto& previous : baseline.Patterns)
	{
		if (previous.strPatternId != patternId)
		{
			Require(
				EditorPattern(workbench, previous.strPatternId) == previous,
				"Collider Apply changed an unrelated Pattern");
		}
	}

	// Malformed optional flags are isolated with their original JSON; never silently false.
	auto schemaFixture = workbench.Get_Composition();

	// 다른 패턴의 retargetTarget과 플래그를 보존하고 대상 action의 Stage 한 곳만 손상시킨다.
	const auto schemaText = CKoukuSaydonCompositionDocument::Serialize(schemaFixture);
	const auto& stage = EditorPattern(workbench, patternId).Stages.front();
	const auto action = schemaText.find("\"actionId\": \"" + stage.strActionId + "\"");
	constexpr string_view retargetFlag = "\"retargetOnEnter\": true";
	const auto flag = schemaText.find(retargetFlag, action);
	const auto animations = schemaText.find("\"animationOccurrences\"", action);

	Require(
		action != string::npos && flag < animations && animations != string::npos,
		"retarget flag missing from target Stage");

	const auto assertQuarantined = [&](const string& invalidText, const char* message)
	{
		KOUKU_SAYDON_COMPOSITION_DOCUMENT parsed;

		RequireEditorStep(CKoukuSaydonCompositionDocument::Parse_Text(invalidText, parsed, status), status, message);

		const auto found =
			ranges::find(parsed.Patterns, patternId, &Client::KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);

		Require(
			found != parsed.Patterns.end() && !found->strLoadError.empty() && found->Stages.empty() &&
				!found->strPreservedJson.empty(),
			message);

		for (const auto& previous : schemaFixture.Patterns)
		{
			if (previous.strPatternId != patternId)
			{
				const auto intact = ranges::find(
					parsed.Patterns,
					previous.strPatternId,
					&Client::KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);

				Require(
					intact != parsed.Patterns.end() && *intact == previous,
					"invalid Stage flag damaged another Pattern");
			}
		}
	};

	for (const auto* invalid : {"1", "\"true\"", "null"})
	{
		auto invalidText = schemaText;
		invalidText.replace(flag, retargetFlag.size(), string("\"retargetOnEnter\": ") + invalid);
		assertQuarantined(invalidText, "non-boolean Stage retarget silently fell back to false");
	}

	for (auto& pattern : schemaFixture.Patterns)
	{
		if (pattern.strPatternId == patternId)
		{
			pattern.bResetBossToSpawn = false;
			pattern.ResetBossYawDegrees.reset();
			pattern.BossMotion = KOUKU_SAYDON_BOSS_MOTION{};
			pattern.BossMotion->iEndMs = duration;
		}
	}

	assertQuarantined(
		CKoukuSaydonCompositionDocument::Serialize(schemaFixture),
		"retarget plus fixed-yaw Boss Motion admitted competing yaw writers");
	RequireEditorStep(
		workbench.Set_StageRetargetOnEnter(patternId, stageId, false, status),
		status,
		"disable Stage entry retarget");
	RequireEditorRoundtrip(workbench);
	Require(
		!EditorPattern(workbench, patternId).Stages.front().bRetargetOnEnter &&
			findCollider(collider.strOccurrenceId).Anchor.strLogicOccurrenceId == firstWindow,
		"false retarget roundtrip dropped a saved Collider connection");

	// Collider P/R/S survives selection and another committed edit, then Save without Apply.
	const auto beforeColliderSave = workbench.Get_Composition();
	const auto beforeColliderBytes = ReadText(sourcePath);
	const auto beforeColliderGeneration = workbench.Get_DraftGeneration();
	state.strPatternId = patternId;
	state.bPlaying = true;
	state.bPaused = true;
	state.iClockMs = 543u;
	workbench.Set_PreviewState(state);

	auto firstColliderEdit = findCollider(collider.strOccurrenceId);
	firstColliderEdit.Transform.PositionOffset = {1.25, -2.5, 3.75};
	firstColliderEdit.Anchor.strBone = "fixture_saved_bone";
	firstColliderEdit.Transform.RotationDegrees = {0.0, 45.0, 0.0};
	firstColliderEdit.Transform.Scale = {2.0, 3.0, 2.0};

	auto secondColliderEdit = findCollider(laterCollider.strOccurrenceId);
	secondColliderEdit.Transform.PositionOffset = {-4.0, 5.0, 6.0};
	secondColliderEdit.Transform.RotationDegrees = {0.0, -30.0, 0.0};
	secondColliderEdit.Transform.Scale = {4.0, 5.0, 4.0};

	auto colliderDetail = firstColliderEdit;
	colliderDetail.iStartMs = 999999u;
	colliderDetail.iDurationMs = 0u;
	colliderDetail.Anchor.strLogicOccurrenceId = "unapplied.logic";
	RequireEditorStep(
		workbench.Request_PresentationGeometryPreview(patternId, colliderDetail, status),
		status,
		"stage Collider geometry without applying unrelated Detail fields");
	Require(
		workbench.Is_Dirty() && workbench.Get_Composition() == beforeColliderSave &&
			workbench.Get_DraftGeneration() == beforeColliderGeneration && ReadText(sourcePath) == beforeColliderBytes,
		"Collider geometry failed to enable Save or prematurely changed applied source");
	RequireEditorStep(
		workbench.Request_PresentationGeometryPreview(patternId, secondColliderEdit, status),
		status,
		"stage a second Collider geometry without Apply");
	RequireEditorStep(
		workbench.Select_BundleById(bundle.strBundleId, status),
		status,
		"switch hierarchy with pending Collider geometry");
	RequireEditorStep(workbench.Select_PatternById(patternId, status), status, "return to edited Collider Pattern");
	RequireEditorStep(
		workbench.Set_StageRetargetOnEnter(patternId, stageId, true, status),
		status,
		"commit a separate Stage edit while both Collider geometries are pending");
	Require(
		ReadText(sourcePath) == beforeColliderBytes,
		"a separate Stage edit wrote pending Collider geometry to disk");

	auto expectedColliderSave = workbench.Get_Composition();
	++expectedColliderSave.iRevision;

	for (auto& pattern : expectedColliderSave.Patterns)
	{
		if (pattern.strPatternId == patternId)
		{
			for (auto& row : pattern.PresentationOccurrences)
			{
				for (const auto* value : {&firstColliderEdit, &secondColliderEdit})
				{
					if (row.strOccurrenceId == value->strOccurrenceId)
					{
						row.Transform.PositionOffset = value->Transform.PositionOffset;
						row.Transform.RotationDegrees = value->Transform.RotationDegrees;
						row.Transform.Scale = value->Transform.Scale;
						row.Anchor.strBone = value->Anchor.strBone;
					}
				}
			}
		}
	}

	RequireEditorStep(
		workbench.Save(status),
		status,
		"Save all Collider geometry without Apply after selection and separate commit");
	Require(
		!workbench.Is_Dirty() && workbench.Get_Composition() == expectedColliderSave,
		"Collider Save lost placement or Bone, or applied unrelated timing or Logic fields");
	CKoukuCompositionWorkbench reopenedColliderHost;
	auto& reopenedCollider = reopenedColliderHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

	RequireEditorStep(
		reopenedCollider.Reload(status),
		status,
		"open saved Collider geometry in a new Workbench instance");
	Require(
		reopenedCollider.Get_Composition() == expectedColliderSave,
		"new Workbench lost saved Collider geometry or the separately committed Stage edit");

	const auto colliderSavedBytes = ReadText(sourcePath);
	const auto colliderSavedGeneration = workbench.Get_DraftGeneration();
	workbench.Set_PreviewState(state);

	auto invalidCollider = firstColliderEdit;
	invalidCollider.Transform.Scale[0] = 0.0;
	Require(
		!workbench.Request_PresentationGeometryPreview(patternId, invalidCollider, status),
		"zero Collider scale was admitted for preview");
	Require(
		!workbench.Save(status) && !status.empty() && workbench.Is_Dirty() &&
			workbench.Get_Composition() == expectedColliderSave &&
			workbench.Get_DraftGeneration() == colliderSavedGeneration && ReadText(sourcePath) == colliderSavedBytes,
		"invalid Collider Save changed applied draft or last saved source");
	CKoukuCompositionWorkbench reopenedAfterRejectedColliderHost;
	auto& reopenedAfterRejectedCollider =
		reopenedAfterRejectedColliderHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

	RequireEditorStep(
		reopenedAfterRejectedCollider.Reload(status),
		status,
		"reopen last saved source after invalid Collider Save");
	Require(
		reopenedAfterRejectedCollider.Get_Composition() == expectedColliderSave,
		"invalid Collider Save corrupted the source seen by a new Workbench");
	RequireEditorStep(
		workbench.Request_PresentationGeometryPreview(patternId, firstColliderEdit, status),
		status,
		"correct invalid Collider geometry to the saved values");
	RequireEditorStep(workbench.Save(status), status, "Save after correcting rejected Collider geometry");
	Require(
		!workbench.Is_Dirty() && ReadText(sourcePath) == colliderSavedBytes,
		"correcting Collider geometry to saved values unnecessarily rewrote the source");

	while (workbench.Consume_PresentationGeometryPreviewRequest(noGeometry))
	{
	}

	// First connection reuses a placed name-only Trigger even when its interval differs.
	{
		const auto triggerDataRoot = scratchRoot / "FirstTrigger/Data";
		const auto triggerSourcePath = triggerDataRoot / relativeSource;

		for (const char* profile : {"MN_RPCT_05", "MN_RPCT_06", "MN_RPCT_07", "MN_RPCZ_00"})
		{
			const auto relative =
				filesystem::path("Animation/Reference/KoukuSaydon") / (string(profile) + ".actionreference.json");

			Require(
				CopyFixture(dataRoot / relative, triggerDataRoot / relative),
				"could not copy first Trigger fixture reference");
		}

		auto triggerSource = expectedColliderSave;
		KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION firstContact;
		firstContact.strLogicId = "koukusaydon.g1.logic." + to_string(triggerSource.iNextLogicOrdinal++);
		firstContact.strDisplayName = "Native first Trigger connection";
		firstContact.strLogicType = "TRIGGER";
		triggerSource.Logics.push_back(firstContact);
		KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION result;
		result.strLogicId = "koukusaydon.g1.logic." + to_string(triggerSource.iNextLogicOrdinal++);
		result.strDisplayName = "Native preserved contact result";
		result.strLogicType = "RESULT";
		result.strOutcomeKind = "MAX_HP_PERCENT_DAMAGE";
		result.Outcome.iPercent = 10u;
		triggerSource.Logics.push_back(result);
		KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE placed;
		placed.strLogicId = firstContact.strLogicId;
		placed.iStartMs = 3992u;
		placed.iDurationMs = 301u;

		auto firstBox = collider;
		firstBox.iStartMs = 3992u;
		firstBox.iDurationMs = 316u;
		firstBox.Transform.PositionOffset = {1.0, 2.0, 3.0};
		firstBox.Transform.Scale = {2.0, 3.0, 2.0};

		for (auto& pattern : triggerSource.Patterns)
		{
			if (pattern.strPatternId == patternId)
			{
				pattern.Stages.front().iDurationMs = (std::max)(pattern.Stages.front().iDurationMs, 5000u);
				pattern.LogicOccurrences.clear();
				pattern.PresentationOccurrences = {firstBox};
				pattern.WorldOccurrences.clear();
				pattern.SceneProfileOccurrences.clear();
				pattern.SummonOccurrences.clear();
				placed.strOccurrenceId = patternId + ".logic." + to_string(pattern.iNextLogicOccurrenceOrdinal++);
				pattern.LogicOccurrences.push_back(placed);
			}
		}

		Require(
			WriteText(triggerSourcePath, CKoukuSaydonCompositionDocument::Serialize(triggerSource)),
			"could not write first Trigger connection fixture");
		SCOPED_ENVIRONMENT_VARIABLE triggerEnvironment(L"LOSTARK_PROJECT_DATA_ROOT");

		Require(triggerEnvironment.Set(triggerDataRoot), "could not select first Trigger connection fixture");
		CKoukuCompositionWorkbench firstTriggerWorkbenchHost;
		auto& firstTriggerWorkbench = firstTriggerWorkbenchHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

		RequireEditorStep(
			firstTriggerWorkbench.Reload(status),
			status,
			"load name-only placed Trigger with unlinked Collider");

		const auto triggerBaseline = firstTriggerWorkbench.Get_Composition();
		const auto triggerBytes = ReadText(triggerSourcePath);
		const auto& targetPattern = EditorPattern(firstTriggerWorkbench, patternId);

		RequireEditorStep(
			targetPattern.strLoadError.empty(),
			targetPattern.strLoadError,
			"load extended first Trigger Stage");

		const auto nextWindowOrdinal = targetPattern.iNextLogicOccurrenceOrdinal;
		firstContact.strTriggerKind = "ENTER_AREA";
		firstContact.Contact.bRearmOnExit = true;

		auto invalidFirstBox = firstBox;
		invalidFirstBox.iDurationMs = 600001u;
		Require(
			!firstTriggerWorkbench.Set_ColliderLogicValues(patternId, invalidFirstBox, firstContact, status) &&
				firstTriggerWorkbench.Get_Composition() == triggerBaseline &&
				ReadText(triggerSourcePath) == triggerBytes,
			"rejected first Trigger Apply changed its name-only definition, unconnected window or source");
		RequireEditorStep(
			firstTriggerWorkbench.Set_ColliderLogicValues(patternId, firstBox, firstContact, status),
			status,
			"apply selected Trigger kind and connect its placed window using the Collider interval");

		auto expectedFirstBox = firstBox;
		expectedFirstBox.Anchor.strLogicOccurrenceId = placed.strOccurrenceId;

		const auto& connected = EditorPattern(firstTriggerWorkbench, patternId);

		Require(
			connected.LogicOccurrences.size() == 1u && connected.iNextLogicOccurrenceOrdinal == nextWindowOrdinal &&
				connected.LogicOccurrences.front().strOccurrenceId == placed.strOccurrenceId &&
				connected.LogicOccurrences.front().iStartMs == 3992u &&
				connected.LogicOccurrences.front().iDurationMs == 316u &&
				connected.PresentationOccurrences ==
					vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE>{expectedFirstBox},
			"first Trigger connection duplicated the placed window or lost Collider time/geometry");
		result.Push.fPushRangeM = 2.0;
		result.Push.iPushMs = 242u;
		RequireEditorStep(
			firstTriggerWorkbench.Set_LogicDefinitionValues(result.strLogicId, result, status),
			status,
			"set contact damage with knockback");
		RequireEditorStep(
			firstTriggerWorkbench.Set_LogicBoxOutcomes(
				patternId,
				placed.strOccurrenceId,
				KOUKU_SAYDON_OUTCOME_SLOT::SUCCESS,
				{result.strLogicId},
				status),
			status,
			"connect first Trigger Success result");

		auto resizedFirstBox = expectedFirstBox;
		resizedFirstBox.iStartMs = 3800u;
		resizedFirstBox.iDurationMs = 600u;
		RequireEditorStep(
			firstTriggerWorkbench.Set_ColliderLogicValues(patternId, resizedFirstBox, firstContact, status),
			status,
			"resize first connected Trigger while preserving its Result");
		RequireEditorRoundtrip(firstTriggerWorkbench);

		const auto& reopened = EditorPattern(firstTriggerWorkbench, patternId);

		Require(
			reopened.LogicOccurrences.size() == 1u && reopened.iNextLogicOccurrenceOrdinal == nextWindowOrdinal &&
				reopened.LogicOccurrences.front().strOccurrenceId == placed.strOccurrenceId &&
				reopened.LogicOccurrences.front().iStartMs == resizedFirstBox.iStartMs &&
				reopened.LogicOccurrences.front().iDurationMs == resizedFirstBox.iDurationMs &&
				reopened.LogicOccurrences.front().OnSuccessLogicIds == vector<string>{result.strLogicId} &&
				reopened.PresentationOccurrences ==
					vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE>{resizedFirstBox},
			"first Trigger Save/Reload lost its link, interval, Collider pose or Success result");

		const auto savedTrigger = firstTriggerWorkbench.Get_Composition();
		const auto savedTriggerBytes = ReadText(triggerSourcePath);
		const auto savedTriggerGeneration = firstTriggerWorkbench.Get_DraftGeneration();
		const auto findSavedLogic = [&](const string& id)
		{
			const auto found =
				ranges::find(savedTrigger.Logics, id, &Client::KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION::strLogicId);

			Require(found != savedTrigger.Logics.end(), "first Trigger Save dropped a Logic definition");
			return *found;
		};

		Require(
			findSavedLogic(firstContact.strLogicId) == firstContact && findSavedLogic(result.strLogicId) == result,
			"Save/Reload lost ENTER_AREA rearmOnExit or 2 m / 242 ms damage knockback");
		vector<KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION> invalidResults(8u, result);
		invalidResults[0].Push.fPushRangeM = 0.0;
		invalidResults[1].Push.iPushMs = 0u;
		invalidResults[2].Push.fPushRangeM = numeric_limits<double>::quiet_NaN();
		invalidResults[3].Push.fPushRangeM = numeric_limits<double>::infinity();
		invalidResults[4].Push.fPushRangeM = 20.01;
		invalidResults[5].Push.iPushMs = 600001u;
		invalidResults[6].strOutcomeKind = "MADNESS_GAUGE_ADD_PERCENT";
		invalidResults[7].Contact.bRearmOnExit = true;

		for (const auto& invalidResult : invalidResults)
		{
			Require(
				!firstTriggerWorkbench.Set_LogicDefinitionValues(result.strLogicId, invalidResult, status) &&
					!status.empty() && firstTriggerWorkbench.Get_Composition() == savedTrigger &&
					!firstTriggerWorkbench.Is_Dirty() &&
					firstTriggerWorkbench.Get_DraftGeneration() == savedTriggerGeneration &&
					ReadText(triggerSourcePath) == savedTriggerBytes,
				"invalid knockback fields changed the damage Result, linked Trigger or saved source");
		}

		auto invalidContact = firstContact;
		invalidContact.strTriggerKind = "HUD_ENTER";
		invalidContact.BossMovement.strHudMode = "NONE";
		Require(
			!firstTriggerWorkbench.Set_LogicDefinitionValues(firstContact.strLogicId, invalidContact, status) &&
				firstTriggerWorkbench.Get_Composition() == savedTrigger && !firstTriggerWorkbench.Is_Dirty(),
			"non-contact Trigger accepted rearmOnExit or changed the saved definition");

		const auto rejectFieldText = [&](const string& logicId, const string& from, const string& to)
		{
			auto invalidText = CKoukuSaydonCompositionDocument::Serialize(savedTrigger);
			const auto definitionStart = invalidText.find("\"logicId\": \"" + logicId + "\"");

			Require(definitionStart != string::npos, "serialized Trigger fixture lost its definition");

			const auto position = invalidText.find(from, definitionStart);

			Require(
				position != string::npos && position < invalidText.find("\n    }", definitionStart),
				"serialized Trigger fixture lost a knockback/rearm field");
			invalidText.replace(position, from.size(), to);

			auto parsed = savedTrigger;

			Require(
				!CKoukuSaydonCompositionDocument::Parse_Text(invalidText, parsed, status) && !status.empty() &&
					parsed == savedTrigger,
				"malformed knockback/rearm JSON was accepted or replaced the previous parsed document");
		};

		rejectFieldText(result.strLogicId, ",\n      \"pushRangeM\": 2", "");
		rejectFieldText(result.strLogicId, ",\n      \"pushMs\": 242", "");
		rejectFieldText(result.strLogicId, "\"pushRangeM\": 2", "\"pushRangeM\": 1e309");
		rejectFieldText(
			result.strLogicId,
			"\"outcomeKind\": \"MAX_HP_PERCENT_DAMAGE\"",
			"\"outcomeKind\": \"MADNESS_GAUGE_ADD_PERCENT\"");
		rejectFieldText(firstContact.strLogicId, "\"rearmOnExit\": true", "\"rearmOnExit\": 1");
		Require(
			firstTriggerWorkbench.Get_Composition() == savedTrigger && ReadText(triggerSourcePath) == savedTriggerBytes,
			"knockback/rearm rejection checks changed the applied draft or saved source");

		auto continuousContact = firstContact;
		continuousContact.Contact.bRearmOnExit = false;
		continuousContact.Contact.bRepeatAfterKnockback = true;
		RequireEditorStep(
			firstTriggerWorkbench.Set_LogicDefinitionValues(firstContact.strLogicId, continuousContact, status),
			status,
			"select repeated contact after knockback finishes");
		RequireEditorRoundtrip(firstTriggerWorkbench);

		const auto& continuousSaved = firstTriggerWorkbench.Get_Composition();
		const auto continuousFound = ranges::find(
			continuousSaved.Logics,
			continuousContact.strLogicId,
			&Client::KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION::strLogicId);

		Require(
			continuousFound != continuousSaved.Logics.end() && *continuousFound == continuousContact,
			"Save/Reload lost repeat after knockback mode");
		continuousContact.Contact.bRearmOnExit = true;
		Require(
			!firstTriggerWorkbench.Set_LogicDefinitionValues(continuousContact.strLogicId, continuousContact, status),
			"mutually exclusive contact modes were accepted");
	}
	Require(ReadText(sourcePath) == colliderSavedBytes, "first Trigger fixture changed the separate Collider source");

	// Linked Sector geometry supports independent X/Z scales in preview, Save and gameplay.
	{
		const auto sectorDataRoot = scratchRoot / "Sector/Data";
		const auto sectorSourcePath = sectorDataRoot / relativeSource;

		for (const char* profile : {"MN_RPCT_05", "MN_RPCT_06", "MN_RPCT_07", "MN_RPCZ_00"})
		{
			const auto relative =
				filesystem::path("Animation/Reference/KoukuSaydon") / (string(profile) + ".actionreference.json");

			Require(
				CopyFixture(dataRoot / relative, sectorDataRoot / relative),
				"could not copy Sector fixture action reference");
		}

		auto sectorSource = expectedColliderSave;
		const auto originalResource = ranges::find(
			sectorSource.PresentationResources,
			firstColliderEdit.strResourceId,
			&Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE::strResourceId);

		Require(
			originalResource != sectorSource.PresentationResources.end(),
			"Sector fixture lost its source Collider resource");

		auto sectorResource = *originalResource;
		sectorResource.strResourceId =
			"koukusaydon.g1.presentation." + to_string(sectorSource.iNextPresentationResourceOrdinal++);
		sectorResource.strDisplayName = "Native linked Sector save";
		sectorResource.Collider.strShape = "SECTOR";
		sectorSource.PresentationResources.push_back(sectorResource);

		auto sectorBox = firstColliderEdit;
		sectorBox.strResourceId = sectorResource.strResourceId;

		for (auto& pattern : sectorSource.Patterns)
		{
			if (pattern.strPatternId == patternId)
			{
				for (auto& row : pattern.PresentationOccurrences)
				{
					if (row.strOccurrenceId == sectorBox.strOccurrenceId)
					{
						row = sectorBox;
					}
				}
			}
		}

		Require(!sectorBox.Anchor.strLogicOccurrenceId.empty(), "Sector save fixture needs an applied Logic link");
		Require(
			WriteText(sectorSourcePath, CKoukuSaydonCompositionDocument::Serialize(sectorSource)),
			"could not write isolated Sector save fixture");
		SCOPED_ENVIRONMENT_VARIABLE sectorEnvironment(L"LOSTARK_PROJECT_DATA_ROOT");

		Require(sectorEnvironment.Set(sectorDataRoot), "could not select isolated Sector save fixture");
		CKoukuCompositionWorkbench sectorWorkbenchHost;
		auto& sectorWorkbench = sectorWorkbenchHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

		RequireEditorStep(sectorWorkbench.Reload(status), status, "load linked Sector save fixture");

		const auto sectorBaseline = sectorWorkbench.Get_Composition();
		const auto sectorBytes = ReadText(sectorSourcePath);
		sectorWorkbench.Set_PreviewState(state);

		auto ellipse = sectorBox;
		ellipse.Transform.Scale = {3.0, 1.0, 1.0};
		ellipse.Anchor.strLogicOccurrenceId.clear(); // Detail preview changes geometry only.
		RequireEditorStep(
			sectorWorkbench.Request_PresentationGeometryPreview(patternId, ellipse, status),
			status,
			"preview independent Sector X/Z scale while retaining its applied link");
		KOUKU_PRESENTATION_GEOMETRY_PREVIEW_REQUEST sectorPreview;

		Require(
			sectorWorkbench.Consume_PresentationGeometryPreviewRequest(sectorPreview),
			"Sector ellipse did not reach geometry preview");
		Require(
			sectorWorkbench.Get_Composition() == sectorBaseline && ReadText(sectorSourcePath) == sectorBytes,
			"Sector geometry preview prematurely replaced the applied source");
		RequireEditorRoundtrip(sectorWorkbench);

		const auto expectedSector = sectorWorkbench.Get_Composition();
		const auto& savedPattern = EditorPattern(sectorWorkbench, patternId);
		const auto savedBox = ranges::find(
			savedPattern.PresentationOccurrences,
			ellipse.strOccurrenceId,
			&Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE::strOccurrenceId);

		Require(
			savedBox != savedPattern.PresentationOccurrences.end() &&
				savedBox->Transform.Scale == ellipse.Transform.Scale &&
				savedBox->Anchor.strLogicOccurrenceId == sectorBox.Anchor.strLogicOccurrenceId,
			"Sector Save/Reload lost independent X/Z scale or its applied Logic link");

		auto appliedEllipse = *savedBox;

		RequireEditorStep(
			sectorWorkbench.Set_PresentationBox(patternId, appliedEllipse, status),
			status,
			"apply elliptical Collider geometry");
		RequireEditorStep(
			sectorWorkbench.Set_ColliderLogicValues(patternId, appliedEllipse, contact, status),
			status,
			"apply elliptical Collider Logic");
		RequireEditorStep(
			sectorWorkbench.Set_ColliderTriggerDamage(patternId, appliedEllipse, 25u, status),
			status,
			"apply elliptical damage Collider");
		RequireEditorRoundtrip(sectorWorkbench);

		// A newly connected ellipse and its reverse use the same authoring path.
		for (const bool reverse : {false, true})
		{
			auto unlinkedSource = expectedSector;
			auto unlinkedEllipse = ellipse;

			for (auto& resource : unlinkedSource.PresentationResources)
			{
				if (resource.strResourceId == sectorResource.strResourceId)
				{
					resource.Collider.strShape = reverse ? "REVERSE_SECTOR" : "SECTOR";
					resource.Collider.fHalfAngleDegrees = reverse ? 0.0 : 30.0;
				}
			}

			for (auto& pattern : unlinkedSource.Patterns)
			{
				if (pattern.strPatternId == patternId)
				{
					for (auto& row : pattern.PresentationOccurrences)
					{
						if (row.strOccurrenceId == unlinkedEllipse.strOccurrenceId)
						{
							row = unlinkedEllipse;
						}
					}
				}
			}

			Require(
				WriteText(sectorSourcePath, CKoukuSaydonCompositionDocument::Serialize(unlinkedSource)),
				"could not write unlinked elliptic Sector fixture");
			CKoukuCompositionWorkbench unlinkedSectorHost;
			auto& unlinkedSector = unlinkedSectorHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

			RequireEditorStep(unlinkedSector.Reload(status), status, "load regular/reverse elliptic Sector");
			RequireEditorStep(
				unlinkedSector.Connect_ColliderLogic(patternId, unlinkedEllipse, contact.strLogicId, status),
				status,
				"connect first Logic window to elliptic Sector");
			RequireEditorRoundtrip(unlinkedSector);

			const auto& connected = EditorPattern(unlinkedSector, patternId);
			const auto box = ranges::find(
				connected.PresentationOccurrences,
				unlinkedEllipse.strOccurrenceId,
				&Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE::strOccurrenceId);

			Require(
				box != connected.PresentationOccurrences.end() && box->Transform.Scale == ellipse.Transform.Scale &&
					!box->Anchor.strLogicOccurrenceId.empty(),
				"regular/reverse Sector lost elliptical scale during connection");

			const auto boxCopy = *box;

			RequireEditorStep(
				unlinkedSector.Set_ColliderTriggerDamage(patternId, boxCopy, 25u, status),
				status,
				"connect damage directly to regular/reverse elliptic Sector");
			RequireEditorRoundtrip(unlinkedSector);

			const auto lastGood = unlinkedSector.Get_Composition();
			auto invalid = boxCopy;
			invalid.Transform.Scale[0] = 0.0;
			Require(
				!unlinkedSector.Set_ColliderTriggerDamage(patternId, invalid, 25u, status) &&
					unlinkedSector.Get_Composition() == lastGood,
				"invalid ellipse size replaced the last-good damage draft");
		}
	}
	Require(ReadText(sourcePath) == colliderSavedBytes, "Sector fixture changed the separate Collider source");

	// Save collects geometry from every edited Effect box, without a separate Apply.
	const auto beforeEffectSave = workbench.Get_Composition();
	const auto beforeEffectBytes = ReadText(sourcePath);
	const auto beforeEffectGeneration = workbench.Get_DraftGeneration();
	state.strPatternId = patternId;
	state.bPlaying = true;
	state.bPaused = true;
	state.iClockMs = 543u;
	workbench.Set_PreviewState(state);

	auto firstEffectEdit = effects[0];
	firstEffectEdit.Transform.PositionOffset = {1.1, 2.2, 3.3};
	firstEffectEdit.Anchor.strBone = "staged_bone";
	firstEffectEdit.Transform.RotationDegrees = {10.0, 75.0, -20.0};
	firstEffectEdit.Transform.Scale = {0.5, 1.5, 2.5};

	auto secondEffectEdit = effects[1];
	secondEffectEdit.Transform.PositionOffset = {-3.5, 1.25, 7.0};
	secondEffectEdit.Transform.RotationDegrees = {25.0, -45.0, 5.0};
	secondEffectEdit.Transform.Scale = {2.0, 3.0, 4.0};

	auto unrelatedDetail = firstEffectEdit;
	unrelatedDetail.iStartMs = 999999u;
	unrelatedDetail.iDurationMs = 0u;
	unrelatedDetail.Anchor.strLogicOccurrenceId = "unapplied.logic";
	RequireEditorStep(
		workbench.Request_PresentationGeometryPreview(patternId, unrelatedDetail, status),
		status,
		"stage first Effect geometry only");
	expectGeometry(firstEffectEdit);
	RequireEditorStep(
		workbench.Request_PresentationGeometryPreview(patternId, secondEffectEdit, status),
		status,
		"stage second Effect geometry");
	expectGeometry(secondEffectEdit);
	RequireEditorStep(
		workbench.Select_PatternById(patternId, status),
		status,
		"preserve all Effect geometry across selection sync");
	Require(
		!workbench.Consume_PresentationGeometryPreviewRequest(noGeometry),
		"Effect selection reverted a staged box");
	Require(
		workbench.Is_Dirty() && workbench.Get_Composition() == beforeEffectSave &&
			workbench.Get_DraftGeneration() == beforeEffectGeneration && ReadText(sourcePath) == beforeEffectBytes,
		"multi-box Effect staging prematurely applied geometry or lost Save enablement");
	RequireEditorStep(workbench.Save(status), status, "Save all Effect geometry without Apply");

	auto expectedEffectSave = beforeEffectSave;
	++expectedEffectSave.iRevision;

	for (auto& pattern : expectedEffectSave.Patterns)
	{
		if (pattern.strPatternId == patternId)
		{
			for (auto& row : pattern.PresentationOccurrences)
			{
				for (const auto* value : {&firstEffectEdit, &secondEffectEdit})
				{
					if (row.strOccurrenceId == value->strOccurrenceId)
					{
						row.Transform.PositionOffset = value->Transform.PositionOffset;
						row.Transform.RotationDegrees = value->Transform.RotationDegrees;
						row.Transform.Scale = value->Transform.Scale;
						row.Anchor.strBone = value->Anchor.strBone;
					}
				}
			}
		}
	}

	Require(
		!workbench.Is_Dirty() && workbench.Get_Composition() == expectedEffectSave,
		"Effect Save lost placement or applied unrelated timing or Logic fields");
	RequireEditorStep(workbench.Reload(status), status, "reload saved Effect geometry");
	Require(workbench.Get_Composition() == expectedEffectSave, "Effect geometry Save/Reload changed its P/R/S");

	// Invalid geometry and CAS conflicts leave the applied draft and source intact.
	const auto effectSavedBytes = ReadText(sourcePath);
	const auto effectSavedGeneration = workbench.Get_DraftGeneration();
	auto corrected = firstEffectEdit;
	corrected.Transform.Scale = {4.0, 5.0, 6.0};
	workbench.Set_PreviewState(state);
	RequireEditorStep(
		workbench.Request_PresentationGeometryPreview(patternId, corrected, status),
		status,
		"valid Effect preview before rejected edit");

	auto invalidEffect = corrected;
	invalidEffect.Transform.Scale[0] = numeric_limits<double>::quiet_NaN();
	Require(
		!workbench.Request_PresentationGeometryPreview(patternId, invalidEffect, status),
		"invalid Effect geometry was previewed");
	expectGeometry(corrected);
	Require(
		!workbench.Save(status) && !status.empty() && workbench.Is_Dirty() &&
			workbench.Get_Composition() == expectedEffectSave &&
			workbench.Get_DraftGeneration() == effectSavedGeneration && ReadText(sourcePath) == effectSavedBytes,
		"invalid Effect Save changed applied draft or source");
	Require(
		!workbench.Consume_PresentationGeometryPreviewRequest(noGeometry),
		"invalid Effect Save replaced last valid preview");
	RequireEditorStep(
		workbench.Request_PresentationGeometryPreview(patternId, corrected, status),
		status,
		"correct rejected Effect geometry");
	expectGeometry(corrected);

	const auto externalBytes = effectSavedBytes + "\n";

	Require(WriteText(sourcePath, externalBytes), "could not simulate concurrent Effect source save");
	Require(
		!workbench.Save(status) && !status.empty() && workbench.Is_Dirty() &&
			workbench.Get_Composition() == expectedEffectSave &&
			workbench.Get_DraftGeneration() == effectSavedGeneration && ReadText(sourcePath) == externalBytes,
		"CAS rejected Effect Save overwrote source or committed pending draft");

	// Save preserves editable source; only Publish All launches the hidden child and refreshes after success.
	CKoukuCompositionWorkbench promoterHost;
	auto& promoter = promoterHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

	Require(
		!promoter.Publish_AllPatterns(status) && !status.empty() && !promoter.Is_PublishRunning(),
		"Publish All accepted an unloaded Composition");
	RequireEditorStep(promoter.Reload(status), status, "reload source for separate Save and Publish All contract");

	const auto& promotionBoxes = EditorPattern(promoter, patternId).PresentationOccurrences;
	const auto promotionCollider = *ranges::find(
		promotionBoxes,
		collider.strOccurrenceId,
		&Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE::strOccurrenceId);
	auto invalidRotation = promotionCollider;
	invalidRotation.Transform.RotationDegrees[2] = -0.25;
	RequireEditorStep(
		promoter.Set_PresentationBox(patternId, invalidRotation, status),
		status,
		"stage unsupported gameplay Collider roll");
	RequireEditorStep(
		promoter.Set_PatternAuthoringStatus(patternId, "PRODUCT", status),
		status,
		"retain PRODUCT metadata while saving editable roll");

	auto savedRoll = promoter.Get_Composition();
	++savedRoll.iRevision;
	RequireEditorStep(promoter.Save(status), status, "Save preserves roll for later runtime eligibility assessment");
	Require(
		promoter.Get_Composition() == savedRoll && !promoter.Is_Dirty() && !promoter.Is_PublishRunning() &&
			!promoter.Consume_ProductInventoryRefreshRequest(),
		"source-only Save rejected editable roll, launched publish, or changed authored metadata");
	RequireEditorStep(promoter.Reload(status), status, "reload saved Collider roll");
	Require(promoter.Get_Composition() == savedRoll, "Save/Reload lost the authored Collider roll");
	RequireEditorStep(
		promoter.Set_PresentationBox(patternId, promotionCollider, status),
		status,
		"restore supported Collider geometry");
	RequireEditorStep(
		promoter.Set_PatternAuthoringStatus(patternId, "DRAFT", status),
		status,
		"leave every Pattern as DRAFT for full-tree publish");

	const auto publishScript = scratchRoot / "Tools/Build/Invoke-BuildDomainOwner.ps1";
	const string successScript =
		"param([string]$Owner,[uint32]$ExpectedKoukuSaydonSourceRevision)\n"
		"Write-Output ('Owner=' + $Owner + '; Revision=' + $ExpectedKoukuSaydonSourceRevision)\nexit 0\n";

	Require(WriteText(publishScript, successScript), "could not write isolated publisher process fixture");
	Require(!promoter.Consume_ProductInventoryRefreshRequest(), "fresh Workbench requested an inventory refresh");

	const auto unsavedPublishDraft = promoter.Get_Composition();
	const auto unsavedPublishBytes = ReadText(sourcePath);

	Require(
		promoter.Is_Dirty() && !promoter.Publish_AllPatterns(status) && !status.empty() &&
			!promoter.Is_PublishRunning() && promoter.Get_Composition() == unsavedPublishDraft &&
			ReadText(sourcePath) == unsavedPublishBytes && !promoter.Consume_ProductInventoryRefreshRequest(),
		"Publish All accepted unsaved edits or changed the source while rejecting them");
	RequireEditorStep(promoter.Save(status), status, "Save source without starting the available publisher");

	const auto savedPublishDraft = promoter.Get_Composition();
	const auto savedPublishBytes = ReadText(sourcePath);

	Require(
		!promoter.Is_PublishRunning() && !promoter.Is_Dirty() && savedPublishDraft.PlayAllPatternIds.empty() &&
			!promoter.Consume_ProductInventoryRefreshRequest(),
		"Save launched publish, changed DRAFT eligibility, or refreshed inventory");
	RequireEditorStep(promoter.Save(status), status, "repeat source-only Save with a clean draft");
	Require(
		promoter.Get_Composition() == savedPublishDraft && ReadText(sourcePath) == savedPublishBytes &&
			!promoter.Is_PublishRunning() && !promoter.Consume_ProductInventoryRefreshRequest(),
		"clean Save rewrote the source or started publish");
	RequireEditorStep(
		promoter.Publish_AllPatterns(status),
		status,
		"Publish All starts actual isolated process with an all-DRAFT tree");
	Require(
		promoter.Is_PublishRunning() && !promoter.Is_Dirty() && !promoter.Consume_ProductInventoryRefreshRequest() &&
			promoter.Get_Composition() == savedPublishDraft && ReadText(sourcePath) == savedPublishBytes,
		"Publish All failed to launch, rewrote source statuses, or refreshed inventory before success");
	Require(
		!promoter.Publish_AllPatterns(status) && !status.empty() && promoter.Is_PublishRunning(),
		"Publish All started a second process while the first was still observed");
	Require(
		!promoter.Save(status) && promoter.Get_Composition() == savedPublishDraft &&
			ReadText(sourcePath) == savedPublishBytes,
		"Save wrote during the observed publication");

	const auto waitForPublish = [&]()
	{
		const auto deadline = GetTickCount64() + 10000u;

		while (promoter.Is_PublishRunning() && GetTickCount64() < deadline)
		{
			Sleep(10u);
			promoter.Tick_Background();
		}

		Require(!promoter.Is_PublishRunning(), "bounded isolated publisher process did not finish");
	};

	waitForPublish();
	Require(
		promoter.Consume_ProductInventoryRefreshRequest() && !promoter.Consume_ProductInventoryRefreshRequest(),
		"successful publisher completion did not emit exactly one Product inventory refresh");
	bool capturedPublisherOutput = false;

	for (const auto& entry : filesystem::directory_iterator(scratchRoot / "out/KoukuSaydon"))
	{
		if (entry.is_regular_file())
		{
			capturedPublisherOutput |=
				ReadText(entry.path())
					.find("Owner=KoukuSaydon; Revision=" + to_string(promoter.Get_Composition().iRevision)) !=
				string::npos;
		}
	}

	Require(capturedPublisherOutput, "Publish All log did not capture the owner and saved source revision");
	Require(
		promoter.Get_Composition() == savedPublishDraft && ReadText(sourcePath) == savedPublishBytes,
		"successful Publish All rewrote authored statuses or source bytes");
	Require(
		WriteText(
			publishScript,
			"param([string]$Owner,[uint32]$ExpectedKoukuSaydonSourceRevision)\nWrite-Output 'fixture publish rejected'\nexit 7\n"),
		"could not write isolated publisher rejection fixture");
	RequireEditorStep(promoter.Publish_AllPatterns(status), status, "retry actual isolated Publish All process");
	waitForPublish();
	Require(
		!promoter.Consume_ProductInventoryRefreshRequest() && promoter.Get_Composition() == savedPublishDraft &&
			ReadText(sourcePath) == savedPublishBytes,
		"failed publisher completion refreshed inventory or changed source");
	Require(WriteText(sourcePath, "{invalid source"), "could not stage a failed Composition reload");
	Require(
		!promoter.Reload(status) && !promoter.Is_Dirty() && promoter.Get_Composition() == savedPublishDraft,
		"failed reload did not retain the clean last-good Composition");
	Require(WriteText(sourcePath, savedPublishBytes), "could not restore the saved Composition fixture");
	Require(
		!promoter.Publish_AllPatterns(status) && !status.empty() && !promoter.Is_PublishRunning() &&
			!promoter.Consume_ProductInventoryRefreshRequest() && ReadText(sourcePath) == savedPublishBytes,
		"Publish All accepted a stale last-good Composition without a successful reload");
	RequireEditorStep(promoter.Reload(status), status, "reopen the saved source after stale publish rejection");
}

static bool Has_GateOneStages(const Client::KOUKU_SAYDON_COMPOSITION_PATTERN& row)
{
	return row.strLoadError.empty() && row.strGateId == "GATE1" && !row.Stages.empty();
}

// 호출 위치 · Run_KoukuPatternDeleteContractTests
// 검사 조건 중 owner != source.Patterns.end()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyKoukuPatternDeletion()
{
	using namespace Client;
	const auto sourceRoot = CProjectDataRoot::Get();

	const auto scratchRoot =
		filesystem::temp_directory_path() /
		("LostArkKoukuDeletePattern-" + to_string(GetCurrentProcessId()) + "-" + to_string(GetTickCount64()));
	SCOPED_TEST_DIRECTORY cleanup(scratchRoot);
	const auto dataRoot = scratchRoot / "Data";
	const auto relativeSource = filesystem::path("KoukuSaydon/KoukuSaydonComposition.json");
	const auto sourcePath = dataRoot / relativeSource;

	for (const char* profile : {"MN_RPCT_05", "MN_RPCT_06", "MN_RPCT_07", "MN_RPCZ_00"})
	{
		const auto relative =
			filesystem::path("Animation/Reference/KoukuSaydon") / (string(profile) + ".actionreference.json");

		Require(CopyFixture(sourceRoot / relative, dataRoot / relative), "could not copy deletion action reference");
	}

	KOUKU_SAYDON_COMPOSITION_DOCUMENT source;
	string status;

	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Parse_Text(ReadText(sourceRoot / relativeSource), source, status),
		status,
		"parse deletion fixture source");

	const auto owner = std::find_if(source.Patterns.begin(), source.Patterns.end(), Has_GateOneStages);

	Require(owner != source.Patterns.end(), "deletion needs an authored actor fixture");
	KOUKU_SAYDON_COMPOSITION_PATTERN child;
	child.strPatternId = owner->strPatternId;
	child.strActorProfileId = owner->strActorProfileId;
	child.strGateId = owner->strGateId;
	child.strTargetBossPlacementId = owner->strTargetBossPlacementId;
	child.strDisplayName = "Delete child";
	child.strAuthoringStatus = "PRODUCT";
	child.strCategory = "NORMAL";
	child.iDurationMs = 1000u;

	const auto childId = child.strPatternId;
	source.Patterns.clear();
	source.Folders.clear();
	source.Bundles.clear();
	source.PlayAllPatternIds.clear();
	source.PatternFlows.clear();
	source.Logics.clear();
	source.Summons.clear();
	source.Worlds.clear();
	source.SceneProfiles.clear();
	source.PresentationResources.clear();

	auto parent = child;
	parent.strPatternId = "koukusaydon.g1.pattern." + to_string(source.iNextPatternOrdinal++);
	parent.strDisplayName = "Preserved Parent";
	parent.iDurationMs = 6000u;

	const auto parentId = parent.strPatternId;
	KOUKU_SAYDON_COMPOSITION_FOLDER folder;
	folder.strFolderId = "koukusaydon.folder." + to_string(source.iNextFolderOrdinal++);
	folder.strGateId = "GATE1";
	folder.strDisplayName = "Delete fixture";
	folder.strTimelinePatternId = parentId;
	parent.strFolderId = folder.strFolderId;
	child.strFolderId = folder.strFolderId;
	parent.PatternOccurrences.push_back(
		{parentId + ".pattern." + to_string(parent.iNextPatternOccurrenceOrdinal++), childId, 123u, 1000u, false});

	auto untouched = child;
	untouched.strPatternId = "koukusaydon.g1.pattern." + to_string(source.iNextPatternOrdinal++);
	untouched.strDisplayName = "Unrelated Pattern";
	source.Patterns = {child, parent, untouched};
	source.Folders.push_back(folder);
	source.PlayAllPatternIds = {childId, parentId, untouched.strPatternId};
	KOUKU_SAYDON_COMPOSITION_BUNDLE bundle;
	bundle.strBundleId = "koukusaydon.bundle." + to_string(source.iNextBundleOrdinal++);
	bundle.strGateId = "GATE1";
	bundle.strFolderId = folder.strFolderId;
	bundle.strDisplayName = "Preserved Bundle";
	bundle.strAuthoringStatus = "PRODUCT";
	bundle.Members.push_back({bundle.strBundleId + ".member." + to_string(bundle.iNextMemberOrdinal++), childId, 321u});
	source.Bundles.push_back(bundle);
	KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW flow;
	flow.strFlowId = "delete.fixture.flow";
	flow.strGateId = "GATE1";
	flow.strDisplayName = "Preserved Flow";
	flow.Entries = {
		{"delete.entry", "PATTERN", childId, 81u},
		{"keep.entry", "PATTERN", untouched.strPatternId, 79u},
		{"keep.bundle", "BUNDLE", bundle.strBundleId, 44u}};
	source.PatternFlows.push_back(flow);
	Require(
		WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(source)),
		"could not write deletion fixture");
	SCOPED_ENVIRONMENT_VARIABLE environment(L"LOSTARK_PROJECT_DATA_ROOT");

	Require(environment.Set(dataRoot), "could not select deletion fixture");
	CKoukuCompositionWorkbench workbenchHost;
	auto& workbench = workbenchHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

	RequireEditorStep(workbench.Reload(status), status, "load linked deletion fixture");

	const auto baseline = workbench.Get_Composition();

	RequireEditorStep(
		workbench.Delete_Pattern(childId, status),
		status,
		"delete Pattern with Flow, Bundle and Parent references");

	auto expected = baseline;
	expected.Patterns.erase(expected.Patterns.begin());
	expected.Patterns.front().PatternOccurrences.clear();
	expected.Patterns.front().strAuthoringStatus = "DRAFT";
	expected.Bundles.front().Members.clear();
	expected.Bundles.front().strAuthoringStatus = "DRAFT";
	expected.PlayAllPatternIds = {untouched.strPatternId};
	expected.PatternFlows.front().Entries.erase(expected.PatternFlows.front().Entries.begin());
	Require(
		workbench.Get_Composition() == expected,
		"deletion changed unrelated timing, counters or shared definitions");
	RequireEditorRoundtrip(workbench);
	RequireEditorStep(workbench.Delete_Pattern(parentId, status), status, "delete executable Parent timeline");
	Require(
		workbench.Get_Composition().Folders.front().strTimelinePatternId.empty(),
		"deleted Parent left a folder timeline pointer");
	RequireEditorRoundtrip(workbench);

	auto blocked = workbench.Get_Composition();
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION logic;
	logic.strLogicId = "koukusaydon.g1.logic." + to_string(blocked.iNextLogicOrdinal++);
	logic.strDisplayName = "Required followup";
	logic.strLogicType = "RESULT";
	logic.strOutcomeKind = "FOLLOWUP_PATTERN";
	logic.Outcome.strFollowupPatternId = untouched.strPatternId;
	blocked.Logics.push_back(logic);
	Require(
		WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(blocked)),
		"could not write required-reference fixture");
	RequireEditorStep(workbench.Reload(status), status, "reload required-reference fixture");

	const auto beforeBlocked = workbench.Get_Composition();
	const auto beforeBlockedBytes = ReadText(sourcePath);

	Require(
		!workbench.Delete_Pattern(untouched.strPatternId, status) && status.find(logic.strLogicId) != string::npos,
		"required Logic reference did not block deletion with its owner ID");
	Require(
		workbench.Get_Composition() == beforeBlocked && ReadText(sourcePath) == beforeBlockedBytes &&
			!workbench.Is_Dirty(),
		"rejected deletion changed draft or saved source");

	blocked.Logics.clear();
	Require(
		WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(blocked)),
		"could not reset required-reference fixture");
	RequireEditorStep(workbench.Reload(status), status, "reload for stale-source deletion");

	const auto externallySaved = ReadText(sourcePath) + "\n ";

	Require(WriteText(sourcePath, externallySaved), "could not simulate concurrent source save");
	RequireEditorStep(
		workbench.Delete_Pattern(untouched.strPatternId, status),
		status,
		"edit deletion despite external source revision");

	const auto pending = workbench.Get_Composition();

	Require(
		!workbench.Save(status) && workbench.Get_Composition() == pending && workbench.Is_Dirty() &&
			ReadText(sourcePath) == externallySaved,
		"stale Save did not preserve external source and pending deletion");
	cout
		<< "Kouku Pattern deletion: soft-link transaction, Save/reload, required-target rollback and stale Save passed\n";
}

static bool Is_RealGazeTeleportTrigger(const Client::KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& row)
{
	return row.strLogicType == "TRIGGER" && row.strTriggerKind == "REAL_GAZE_TELEPORT";
}

// 호출 위치 · VerifyKoukuEditorRoundtrip
// 검사 조건 중 logic != candidate.Logics.end()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyKoukuRealGazeSummonDocument(const filesystem::path& sourcePath)
{
	using namespace Client;
	// 실제 저장 P2/P5를 임시 Data에서 사용해 codec와 Save 소유권을 함께 검증한다.
	// 원본 Logic은 유지하고 fixture의 발생 창만 Summon으로 대체한다.
	const auto originalBytes = ReadText(sourcePath);
	CKoukuSaydonCompositionDocument owner;
	string status;

	RequireEditorStep(owner.Reload_FromPath(sourcePath, status), status, "load Real Saydon summon fixture");

	auto candidate = owner.Get_LastGood();
	const auto logic = std::find_if(candidate.Logics.begin(), candidate.Logics.end(), Is_RealGazeTeleportTrigger);

	Require(logic != candidate.Logics.end(), "Real Saydon fixture has no source Logic");

	const auto sourceLogic = *logic;
	const auto parent = std::find_if(
		candidate.Patterns.begin(),
		candidate.Patterns.end(),
		[&](const auto& row)
		{
			return row.strLoadError.empty() && std::any_of(
												   row.LogicOccurrences.begin(),
												   row.LogicOccurrences.end(),
												   [&](const auto& box)
												   {
													   return box.bEnabled && box.strLogicId == sourceLogic.strLogicId;
												   });
		});

	Require(parent != candidate.Patterns.end(), "Real Saydon fixture has no enabled source Logic window");

	const auto parentIndex = static_cast<size_t>(parent - candidate.Patterns.begin());
	const auto sourceWindow = *std::find_if(
		parent->LogicOccurrences.begin(),
		parent->LogicOccurrences.end(),
		[&](const auto& row)
		{
			return row.bEnabled && row.strLogicId == sourceLogic.strLogicId;
		});

	// 현재 제품은 이 Logic 창만으로도 재생한다. 과거 이름 기반 소환을 검사할 수 있도록
	// 이 테스트의 사본에 고유한 정의와 같은 시작·길이의 배치를 먼저 만들고 유효성을 확인한다.
	KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION legacy;
	legacy.strSummonId = "koukusaydon.g1.summon." + to_string(candidate.iNextSummonOrdinal++);
	legacy.strDisplayName = "Legacy Real Gaze test summon";
	KOUKU_SAYDON_COMPOSITION_SUMMON_OCCURRENCE occurrence;
	occurrence.strOccurrenceId = parent->strPatternId + ".summon." + to_string(parent->iNextSummonOccurrenceOrdinal++);
	occurrence.strSummonId = legacy.strSummonId;
	occurrence.iStartMs = sourceWindow.iStartMs;
	occurrence.iDurationMs = sourceWindow.iDurationMs;
	parent->SummonOccurrences.insert(parent->SummonOccurrences.begin(), std::move(occurrence));

	const auto summonIndex = candidate.Summons.size();
	candidate.Summons.push_back(std::move(legacy));
	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Validate(candidate, {}, status),
		status,
		"validate scratch legacy Summon and source window");

	auto& converted = candidate.Summons[summonIndex];
	converted.strSummonKind = "REAL_GAZE_CLONES";
	converted.strSourceLogicId = sourceLogic.strLogicId;
	converted.bRandomRealSlot = true;
	std::erase_if(
		parent->LogicOccurrences,
		[&](const auto& row)
		{
			return row.strOccurrenceId == sourceWindow.strOccurrenceId;
		});
	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Validate(candidate, {}, status),
		status,
		"validate reusable Real Saydon Summon");
	RequireEditorStep(owner.Save_Atomic(candidate, status), status, "save reusable Real Saydon Summon");

	const auto saved = owner.Get_LastGood();

	RequireEditorStep(owner.Reload(status), status, "reopen reusable Real Saydon Summon");
	Require(
		owner.Get_LastGood() == saved && saved.Summons[summonIndex].strSourceLogicId == sourceLogic.strLogicId &&
			saved.Summons[summonIndex].bRandomRealSlot && saved.Logics == candidate.Logics &&
			saved.Patterns[parentIndex].SummonOccurrences == candidate.Patterns[parentIndex].SummonOccurrences,
		"Real Saydon Save/Reopen lost source identity, policy, times or changed the shared Logic");

	// 잘못된 연결·중복 생성·다른 소환 정책 혼용은 임시 candidate에서 거절해야 한다.
	// Parse의 오류 행 격리와 달리 Save_Atomic 실패는 last-good와 디스크를 그대로 보존한다.
	const auto goodBytes = ReadText(sourcePath);
	auto malformed = goodBytes;

	Require(
		ReplaceOnce(malformed, "\"randomRealSlot\": true", "\"randomRealSlot\": 1"),
		"could not form a malformed Summon slot policy");

	auto previousParsed = saved;

	Require(
		!CKoukuSaydonCompositionDocument::Parse_Text(malformed, previousParsed, status) && previousParsed == saved,
		"invalid Summon Boolean partially replaced the caller's document");

	// 판단 1. 정상 소환 정의를 한 번에 한 필드씩 깨뜨려 응시 기믹의 원본 로직과 소환 연결 중 어느 필드가 필수인지 독립적으로 검사한다.
	for (unsigned invalidCase = 0u; invalidCase < 6u; ++invalidCase)
	{
		auto invalid = saved;
		auto& invalidDefinition = invalid.Summons[summonIndex];
		auto& invalidParent = invalid.Patterns[parentIndex];

		if (invalidCase == 0u)
		{
			invalidDefinition.strSourceLogicId = "koukusaydon.g1.logic.missing";
		}
		else if (invalidCase == 1u)
		{
			const auto result = ranges::find(
				invalid.Logics,
				"RESULT",
				&Client::KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION::strLogicType);

			Require(result != invalid.Logics.end(), "Real Saydon fixture has no Result for wrong-kind reference");
			invalidDefinition.strSourceLogicId = result->strLogicId;
		}
		else if (invalidCase == 2u)
		{
			invalidParent.LogicOccurrences.push_back(sourceWindow);
		}
		else if (invalidCase == 3u)
		{
			auto duplicate = invalidParent.SummonOccurrences.front();
			duplicate.strOccurrenceId =
				invalidParent.strPatternId + ".summon." + to_string(invalidParent.iNextSummonOccurrenceOrdinal++);
			invalidParent.SummonOccurrences.push_back(std::move(duplicate));
		}
		else if (invalidCase == 4u)
		{
			KOUKU_SAYDON_COMPOSITION_SUMMON_PATTERN_SPAWN spawn;
			spawn.strSpawnId = "real.gaze.invalid.explicit.spawn";
			spawn.strPatternId = sourceLogic.Clones.strClonePatternId;
			invalidParent.SummonOccurrences.front().PatternSpawns.push_back(std::move(spawn));
		}
		else
		{
			invalidDefinition.strSummonKind.clear();
		}

		Require(
			!owner.Save_Atomic(invalid, status) && !status.empty() && owner.Get_LastGood() == saved &&
				ReadText(sourcePath) == goodBytes,
			"invalid Real Saydon Summon changed last-good memory or disk");
	}

	auto fixed = saved;
	fixed.Summons[summonIndex].bRandomRealSlot = false;
	RequireEditorStep(owner.Save_Atomic(fixed, status), status, "save fixed Real Saydon candidate slot");

	const auto fixedSaved = owner.Get_LastGood();

	RequireEditorStep(owner.Reload(status), status, "reopen fixed Real Saydon candidate slot");
	Require(
		owner.Get_LastGood() == fixedSaved && !fixedSaved.Summons[summonIndex].bRandomRealSlot,
		"explicit fixed-slot policy changed during Save/Reopen");
	{
		// Summon 복사는 설정 Logic도 캡처해야 이후 같은 ID의 설정 변경을 덮어쓰지 않는다.
		CKoukuCompositionWorkbench editorHost;
		auto& editor = editorHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

		RequireEditorStep(editor.Reload(status), status, "load Real Saydon clipboard fixture");

		const auto parentId = fixedSaved.Patterns[parentIndex].strPatternId;
		const auto boxId = fixedSaved.Patterns[parentIndex].SummonOccurrences.front().strOccurrenceId;

		RequireEditorStep(
			editor.Copy_TimelineSelection(parentId, {}, {boxId}, status),
			status,
			"copy reusable Real Saydon Summon");
		RequireEditorStep(
			editor.Paste_TimelineClipboard(parentId, status),
			status,
			"paste reusable Real Saydon Summon after the parent");

		const auto& pasted = EditorPattern(editor, parentId).SummonOccurrences;

		Require(
			pasted.size() == fixedSaved.Patterns[parentIndex].SummonOccurrences.size() + 1u &&
				pasted.back().strSummonId == pasted.front().strSummonId && pasted.back().strOccurrenceId != boxId,
			"Summon paste lost shared setup or duplicated occurrence identity");
		RequireEditorRoundtrip(editor);
		RequireEditorStep(
			editor.Copy_TimelineSelection(parentId, {}, {boxId}, status),
			status,
			"capture Summon source before independent edit");

		auto editedLogic = sourceLogic;
		editedLogic.Clones.fFaceCenterYawOffsetDegrees += 1.0;
		RequireEditorStep(
			editor.Set_LogicDefinitionValues(sourceLogic.strLogicId, editedLogic, status),
			status,
			"edit shared Real Saydon setting after Copy");

		const auto beforeRejectedPaste = editor.Get_Composition();
		const auto diskBeforeRejectedPaste = ReadText(sourcePath);

		Require(
			!editor.Paste_TimelineClipboard(parentId, status) &&
				status.find("Copied Logic definition changed") != string::npos &&
				editor.Get_Composition() == beforeRejectedPaste && ReadText(sourcePath) == diskBeforeRejectedPaste,
			"stale Summon source snapshot was silently reused or partially pasted");
	}
	Require(WriteText(sourcePath, originalBytes), "restore isolated Real Saydon fixture");
	cout
		<< "Kouku Real Saydon Summon: fixed/random codec, Save-Reopen, invalid owner/reference rollback and clipboard source closure passed\n";
}

// 실제 편집 명령으로 같은 원본을 두 번 놓고, 행 접기가 저작/실행 상태와 분리되는지 검사한다.
// ImGui나 Client는 띄우지 않는다. 제품의 Rebuild가 생성한 소유 occurrence와 시각만 읽으며 scratch 파일도 쓰지 않는다.
// 호출 위치 · VerifyKoukuEditorRoundtrip
// 검사 조건 중 parent.PatternOccurrences.size() == 2u가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyKoukuPatternChildFolding(const filesystem::path& sourcePath)
{
	using namespace Client;
	using Access = CKoukuSaydonWorkbenchTestAccess;
	const auto originalBytes = ReadText(sourcePath);
	CKoukuCompositionWorkbench editorHost;
	auto& editor = editorHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);
	string status, childId;

	RequireEditorStep(editor.Reload(status), status, "load Pattern folding fixture");
	editor.Select_WorkbenchBoss(COMPOSITION_WORKBENCH_BOSS::KOUKU_SAYDON);
	RequireEditorStep(editor.Select_ActorProfile("MN_RPCT_05", status), status, "select folding fixture actor");
	RequireEditorStep(
		editor.Set_PatternCreationDestination({}, {}, status),
		status,
		"clear folding fixture destination");
	RequireEditorStep(
		editor.Create_Pattern("Shared fold source", "NORMAL", childId, status),
		status,
		"create folding child");
	RequireEditorStep(
		editor.Append_ActionAsStages(childId, "MN_RPCT_05", 4219811u, status),
		status,
		"append real folding child Animation");

	const auto child = EditorPattern(editor, childId);

	Require(
		child.Stages.size() == 1u && child.Stages.front().AnimationOccurrences.size() == 1u,
		"folding fixture requires one real source Animation");

	auto candidate = editor.Get_Composition();
	KOUKU_SAYDON_COMPOSITION_FOLDER folder;
	folder.strFolderId = "koukusaydon.folder." + to_string(candidate.iNextFolderOrdinal++);
	folder.strGateId = child.strGateId;
	folder.strDisplayName = "Native fold Parent";
	candidate.Folders.push_back(folder);
	RequireEditorStep(Access::Commit(editor, std::move(candidate), status), status, "create folding Parent folder");
	RequireEditorStep(
		editor.Append_PatternBox(folder.strFolderId, childId, 0u, 4333u, status),
		status,
		"append first shared folding source");

	const auto parentId = editor.Get_SelectedPatternId();

	RequireEditorStep(
		editor.Append_PatternBox(parentId, childId, 4333u, 4333u, status),
		status,
		"append second shared folding source");

	const auto parent = EditorPattern(editor, parentId);

	Require(parent.PatternOccurrences.size() == 2u, "folding fixture did not create two independent references");

	const auto firstId = parent.PatternOccurrences[0].strOccurrenceId;
	const auto secondId = parent.PatternOccurrences[1].strOccurrenceId;
	Access::Select(editor, firstId, false);
	Access::SetCursor(editor, 1234u);
	KOUKU_PREVIEW_STATE preview;
	preview.bPlaying = true;
	preview.bPaused = true;
	preview.iClockMs = 2345u;
	preview.iDurationMs = 8666u;
	preview.strPatternId = parentId;
	preview.strStatus = "fold clock fixture";
	editor.Set_PreviewState(preview);

	const auto before = editor.Get_Composition();
	const auto generation = editor.Get_DraftGeneration();
	const auto dirty = editor.Is_Dirty();
	const auto selection = Access::SelectedBoxes(editor);
	const auto pending = editor.Has_PendingLocalPreviewRequest();
	const auto rebuild = [&]
	{
		Access::RebuildPatternChildren(editor, EditorPattern(editor, parentId));
	};
	const auto unchanged = [&]
	{
		const auto& current = editor.Get_PreviewState();

		Require(
			editor.Get_Composition() == before && editor.Get_DraftGeneration() == generation &&
				editor.Is_Dirty() == dirty && Access::SelectedBoxes(editor) == selection &&
				editor.Get_SelectedPatternId() == parentId && Access::Cursor(editor) == 1234u &&
				editor.Has_PendingLocalPreviewRequest() == pending && current.bPlaying == preview.bPlaying &&
				current.bPaused == preview.bPaused && current.iClockMs == preview.iClockMs &&
				current.iDurationMs == preview.iDurationMs && current.strPatternId == preview.strPatternId &&
				current.strStatus == preview.strStatus && ReadText(sourcePath) == originalBytes,
			"Pattern folding changed draft, selection, saved bytes or preview clock/transport");
	};
	const auto onlyOwner = [&](const string& ownerId, size_t count)
	{
		const auto& rows = Access::PatternChildren(editor);

		Require(
			rows.size() == count && std::all_of(
										rows.begin(),
										rows.end(),
										[&](const auto& row)
										{
											return row.ownerOccurrenceId == ownerId && row.patternId == childId;
										}),
			"expanded rows leaked into another occurrence of the same source");
	};

	rebuild();
	Require(
		!Access::PatternChildrenExpanded(editor, parentId, firstId) &&
			!Access::PatternChildrenExpanded(editor, parentId, secondId) && Access::PatternChildren(editor).empty() &&
			Access::PatternChildGroups(editor).size() == 2u && Access::PatternChildDisplayRows(editor) == 2u &&
			Access::PatternChildrenStatus(editor).empty(),
		"new Pattern headers were not closed with zero child rows");
	unchanged();
	(void)Access::ExpandPatternChildren(editor, parentId, firstId, true);
	rebuild();
	onlyOwner(firstId, 1u);
	Require(
		Access::PatternChildrenExpanded(editor, parentId, firstId) &&
			!Access::PatternChildrenExpanded(editor, parentId, secondId),
		"opening one source occurrence opened its sibling");
	unchanged();
	(void)Access::ExpandPatternChildren(editor, parentId, secondId, true);
	rebuild();

	const auto& both = Access::PatternChildren(editor);
	const auto firstRow = Access::FindPatternChildByOwner(editor, firstId);
	const auto secondRow = Access::FindPatternChildByOwner(editor, secondId);

	Require(
		both.size() == 2u && firstRow != both.end() && secondRow != both.end() &&
			firstRow->runtimeId != secondRow->runtimeId && firstRow->occurrenceId == secondRow->occurrenceId &&
			firstRow->startMs == 0u && secondRow->startMs == 4333u && firstRow->displayRow != secondRow->displayRow,
		"shared source rows lost independent owner, time or display row identity");
	unchanged();
	(void)Access::ExpandPatternChildren(editor, parentId, firstId, false);
	rebuild();
	onlyOwner(secondId, 1u);
	unchanged();
	(void)Access::ExpandPatternChildren(editor, parentId, secondId, false);
	rebuild();
	Require(
		Access::PatternChildren(editor).empty() && Access::PatternChildDisplayRows(editor) == 2u,
		"closed descendants remained in the display cache");
	unchanged();
	Require(
		!Access::ExpandPatternChildren(editor, parentId, "missing.pattern.occurrence", true) &&
			!Access::ExpandPatternChildren(editor, "missing.parent", firstId, true),
		"invalid Pattern folding target was accepted");
	rebuild();
	unchanged();

	// 닫힌 동안 source 편집은 정상 draft commit이다. 다시 열 때 새 세대를 반영하되 다른 occurrence는 닫힌 채 유지한다.
	RequireEditorStep(
		editor.Append_ActionToStage(childId, child.Stages.front().strStageId, "MN_RPCT_05", 4219811u, status),
		status,
		"edit hidden shared source Animation");
	rebuild();
	Require(Access::PatternChildren(editor).empty(), "editing a closed source reopened its descendants");
	(void)Access::ExpandPatternChildren(editor, parentId, secondId, true);
	rebuild();
	onlyOwner(secondId, 2u);

	const auto& reopened = Access::PatternChildren(editor);
	const auto range = Access::PatternChildTimeBounds(editor);
	const auto& editedParent = EditorPattern(editor, parentId);

	Require(
		!Access::PatternChildrenExpanded(editor, parentId, firstId) &&
			range.min->startMs == editedParent.PatternOccurrences[1].iStartMs &&
			range.max->startMs == range.min->startMs + 4333u && ReadText(sourcePath) == originalBytes,
		"reopened source kept stale Animation times, expanded its sibling or saved without Save");
	cout
		<< "Kouku Pattern folding: default-closed/independent shared owners/visible-only rows/draft-selection-clock preservation/hidden edit refresh PASS\n";
}

// 새 Pattern의 Reuse linked setup이 실제 저장본의 Collider/Effect/Result 참조를 재연결하는지 검사한다.
// 제품 파일은 쓰지 않고 호출자가 마련한 scratch 문서에서만 Save/Reopen한다.
// 호출 위치 · VerifyKoukuEditorRoundtrip
// 검사 조건 중 owner != source.Patterns.end()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyKoukuMechanicReuseOnNewPatterns(const filesystem::path& sourcePath)
{
	using namespace Client;
	const auto originalBytes = ReadText(sourcePath);
	KOUKU_SAYDON_COMPOSITION_DOCUMENT source;
	string status;

	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Parse_Text(originalBytes, source, status),
		status,
		"parse mechanic reuse source");
	// 검사 코드의 VerifyKoukuMechanicReuseOnNewPatterns에서 같은 값으로 묶이는 collider를 이 형식으로 전달한다.
	struct CASE
	{
		const char* pattern;
		const char* box;
		bool collider;
	};
	const CASE cases[] = {
		{"KOUKUSAYDON_G1_PATTERN_34", "KOUKUSAYDON_G1_PATTERN_34.logic.3", true},
		{"KOUKUSAYDON_G1_PATTERN_11", "KOUKUSAYDON_G1_PATTERN_11.logic.7", true},
		{"KOUKUSAYDON_G1_PATTERN_11", "KOUKUSAYDON_G1_PATTERN_11.logic.8", true},
		{"KOUKUSAYDON_G1_PATTERN_2", "KOUKUSAYDON_G1_PATTERN_2.logic.3", false},
		{"KOUKUSAYDON_G1_PATTERN_48", "KOUKUSAYDON_G1_PATTERN_48.logic.1", false},
		{"KOUKUSAYDON_G1_PATTERN_103", "KOUKUSAYDON_G1_PATTERN_103.logic.1", false},
		{"KOUKUSAYDON_G1_PATTERN_103", "KOUKUSAYDON_G1_PATTERN_103.logic.3", false},
	};
	vector<string> targets;

	for (const auto& item : cases)
	{
		const auto owner =
			ranges::find(source.Patterns, item.pattern, &Client::KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);

		Require(owner != source.Patterns.end(), "saved mechanic source is missing");
		KOUKU_SAYDON_COMPOSITION_PATTERN target;
		target.strPatternId = "KOUKUSAYDON_G1_PATTERN_" + to_string(source.iNextPatternOrdinal++);
		target.strDisplayName = "Unpublished mechanic reuse";
		target.strAuthoringStatus = "DRAFT";
		target.strCategory = "MECHANIC";
		target.strGateId = owner->strGateId;
		target.strActorProfileId = owner->strActorProfileId;
		target.strTargetBossPlacementId = owner->strTargetBossPlacementId;
		target.iDurationMs = 60000u;
		targets.push_back(target.strPatternId);
		source.Patterns.push_back(std::move(target));
	}

	Require(
		WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(source)),
		"stage new mechanic Pattern fixture");
	CKoukuCompositionWorkbench editorHost;
	auto& editor = editorHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

	RequireEditorStep(editor.Reload(status), status, "load new mechanic Pattern fixture");

	const auto savedBefore = ReadText(sourcePath);

	// 판단 1. 새 패턴이 빌려 쓴 기믹마다 원래 패턴을 편집 전 상태로 보관한다. 재사용한 기믹 편집이 원본까지 수정하지 않는지 비교한다.
	for (size_t index = 0u; index < std::size(cases); ++index)
	{
		const auto& item = cases[index];
		const auto sourceBefore = EditorPattern(editor, item.pattern);

		RequireEditorStep(
			editor.Append_LogicSetup(targets[index], item.pattern, item.box, 1000u, status),
			status,
			"reuse saved mechanic in a new Pattern");

		const auto& target = EditorPattern(editor, targets[index]);

		Require(
			!target.LogicOccurrences.empty() && EditorPattern(editor, item.pattern) == sourceBefore &&
				ReadText(sourcePath) == savedBefore,
			"Reuse setup lost its Logic or changed the original Pattern/disk before Save");

		if (item.collider)
		{
			Require(
				std::any_of(
					target.PresentationOccurrences.begin(),
					target.PresentationOccurrences.end(),
					[&](const auto& row)
					{
						return !row.Anchor.strLogicOccurrenceId.empty() &&
							   (ranges::find(
									target.LogicOccurrences,
									row.Anchor.strLogicOccurrenceId,
									&Client::KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE::strOccurrenceId) !=
								target.LogicOccurrences.end());
					}),
				"Mario or safe-zone reuse omitted its Collider-to-Logic link");
		}

		for (const auto& box : target.LogicOccurrences)
		{
			const auto& definitions = editor.Get_Composition().Logics;
			const auto definition = ranges::find(
				definitions,
				box.strLogicId,
				&Client::KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION::strLogicId);

			Require(definition != definitions.end(), "reused Logic lost its definition");

			for (const auto& volley : definition->RandomVolley.RandomVolleyOccurrenceSets)
			{
				for (const auto& id : volley)
				{
					Require(
						(ranges::find(
							 target.PresentationOccurrences,
							 id,
							 &Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE::strOccurrenceId) !=
						 target.PresentationOccurrences.end()),
						"card-rain reuse retained an Effect ID from the original Pattern");
				}
			}
		}
	}

	RequireEditorRoundtrip(editor);

	// 별도 Server admission 검증이 요청한 경우에만 실제 Save/Reopen 결과를 보존한다.
	// scratch 원본은 먼저 복원하므로 증거 파일 저장이 실패해도 이후 검사의 기준본은 유지된다.
	const DWORD evidenceSize = GetEnvironmentVariableW(L"LOSTARK_KOUKU_REUSE_EVIDENCE_PATH", nullptr, 0u);
	const auto evidenceBytes = evidenceSize ? ReadText(sourcePath) : string{};

	Require(WriteText(sourcePath, originalBytes), "restore mechanic reuse fixture");

	if (evidenceSize)
	{
		vector<wchar_t> evidencePath(evidenceSize);
		const DWORD copied =
			GetEnvironmentVariableW(L"LOSTARK_KOUKU_REUSE_EVIDENCE_PATH", evidencePath.data(), evidenceSize);

		Require(
			copied != 0u && copied < evidenceSize && WriteText(filesystem::path(evidencePath.data()), evidenceBytes),
			"preserve requested mechanic reuse evidence");
	}

	cout
		<< "Kouku mechanic reuse: new Pattern Mario/blue1/red2/gaze/pursuit/card-soldier/card-rain links and Save-Reopen passed\n";
}

// 사용자 순서대로 빈 Pattern에 Logic만 놓고 Collider와 Result를 별도로 연결한다.
// 자동 setup 복사를 사용하지 않으며 실패한 편집과 성공한 Save/Reopen의 원본 보존을 함께 검사한다.
// 호출 위치 · VerifyKoukuEditorRoundtrip
// 검사 조건 중 sourceWindow != sourcePattern.LogicOccurrences.end()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyKoukuManualLogicAuthoring(const filesystem::path& sourcePath)
{
	using namespace Client;
	const auto originalBytes = ReadText(sourcePath);
	CKoukuCompositionWorkbench editorHost;
	auto& editor = editorHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);
	string status;

	RequireEditorStep(editor.Reload(status), status, "load manual Logic fixture");

	const auto baseline = editor.Get_Composition();
	const auto sourcePattern = EditorPattern(editor, "KOUKUSAYDON_G1_PATTERN_34");
	const auto sourceWindow = ranges::find(
		sourcePattern.LogicOccurrences,
		"KOUKUSAYDON_G1_PATTERN_34.logic.3",
		&Client::KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE::strOccurrenceId);

	Require(sourceWindow != sourcePattern.LogicOccurrences.end(), "manual Mario source window is missing");

	const auto triggerId = sourceWindow->strLogicId;
	const auto trigger =
		ranges::find(baseline.Logics, triggerId, &Client::KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION::strLogicId);

	Require(
		trigger != baseline.Logics.end() && trigger->strTriggerKind == "ENTER_AREA",
		"manual source is not ENTER_AREA");

	const auto sourceCollider = std::find_if(
		sourcePattern.PresentationOccurrences.begin(),
		sourcePattern.PresentationOccurrences.end(),
		[&](const auto& row)
		{
			return row.Anchor.strLogicOccurrenceId == sourceWindow->strOccurrenceId;
		});

	Require(
		sourceCollider != sourcePattern.PresentationOccurrences.end(),
		"manual Collider resource source is missing");

	const auto colliderResource = std::find_if(
		baseline.PresentationResources.begin(),
		baseline.PresentationResources.end(),
		[&](const auto& row)
		{
			return row.strResourceId == sourceCollider->strResourceId;
		});

	Require(colliderResource != baseline.PresentationResources.end(), "manual Collider resource is missing");

	editor.Select_WorkbenchBoss(COMPOSITION_WORKBENCH_BOSS::KOUKU_SAYDON_GATE3);
	RequireEditorStep(editor.Select_ActorProfile("MN_RPCT_05", status), status, "select manual Gate 3 actor");
	RequireEditorStep(
		editor.Set_PatternCreationDestination({}, {}, status),
		status,
		"select independent manual Pattern destination");
	string patternId;

	RequireEditorStep(
		editor.Create_Pattern("Unpublished manual Mario", "MECHANIC", patternId, status),
		status,
		"create a truly empty manual Pattern");

	const auto empty = editor.Get_Composition();
	const auto emptyGeneration = editor.Get_DraftGeneration();
	const auto& emptyPattern = EditorPattern(editor, patternId);

	Require(
		emptyPattern.strAuthoringStatus == "DRAFT" && emptyPattern.strGateId == "GATE3" &&
			emptyPattern.iDurationMs == 0u && emptyPattern.Stages.empty() && emptyPattern.LogicOccurrences.empty() &&
			emptyPattern.PresentationOccurrences.empty(),
		"new manual Pattern already has a timeline or dependencies");
	string windowId;

	for (const auto& range : {pair{600000u, 1u}, pair{(numeric_limits<uint32_t>::max)(), 2u}})
	{
		Require(
			!editor.Append_LogicBox(patternId, triggerId, range.first, range.second, windowId, status) &&
				!status.empty() && editor.Get_Composition() == empty &&
				editor.Get_DraftGeneration() == emptyGeneration && ReadText(sourcePath) == originalBytes,
			"invalid first Logic range changed duration, ordinal, source or draft");
	}

	Require(
		!editor.Append_LogicBox(patternId, "missing.manual.logic", 1000u, 5000u, windowId, status) &&
			editor.Get_Composition() == empty && editor.Get_DraftGeneration() == emptyGeneration,
		"missing first Logic expanded the empty Pattern");
	RequireEditorStep(
		editor.Append_LogicBox(patternId, triggerId, 1000u, 5000u, windowId, status),
		status,
		"append only ENTER_AREA to the empty Pattern");

	const auto& placed = EditorPattern(editor, patternId);

	Require(
		placed.iDurationMs == 6000u && placed.Stages.empty() && placed.LogicOccurrences.size() == 1u &&
			placed.LogicOccurrences.front().strOccurrenceId == windowId &&
			placed.LogicOccurrences.front().strLogicId == triggerId &&
			placed.LogicOccurrences.front().iStartMs == 1000u && placed.LogicOccurrences.front().iDurationMs == 5000u &&
			placed.LogicOccurrences.front().OnSuccessLogicIds.empty() &&
			placed.LogicOccurrences.front().OnFailLogicIds.empty() &&
			placed.LogicOccurrences.front().OnTimeoutLogicIds.empty() && placed.PresentationOccurrences.empty() &&
			placed.SummonOccurrences.empty() && placed.WorldOccurrences.empty() &&
			editor.Get_Composition().Logics == baseline.Logics,
		"standalone Append copied setup, outcomes or animation instead of only allocating its requested lifetime");

	// Collider 리소스를 별도로 추가한 뒤 사용자가 선택한 창에만 연결한다.
	RequireEditorStep(
		CKoukuSaydonWorkbenchTestAccess::Append(editor, *colliderResource, status),
		status,
		"append a separate manual Collider");

	auto collider = EditorPattern(editor, patternId).PresentationOccurrences.front();

	Require(
		EditorPattern(editor, patternId).PresentationOccurrences.size() == 1u &&
			collider.Anchor.strLogicOccurrenceId.empty(),
		"separate Collider append attached a Logic automatically");
	collider.iStartMs = 1000u;
	collider.iDurationMs = 5000u;
	collider.Transform.PositionOffset = {0.0, 0.0, 0.0};
	collider.Transform.Scale = {1.2, 1.0, 1.2};
	RequireEditorStep(
		editor.Set_PresentationBox(patternId, collider, status),
		status,
		"place the manual Collider before connection");

	const auto beforeInvalidLink = editor.Get_Composition();
	auto invalidCollider = collider;
	invalidCollider.Anchor.strLogicOccurrenceId = "missing.manual.window";
	Require(
		!editor.Connect_ColliderLogic(patternId, invalidCollider, triggerId, status) &&
			editor.Get_Composition() == beforeInvalidLink && ReadText(sourcePath) == originalBytes,
		"invalid explicit Collider connection changed the previous draft or disk");
	collider.Anchor.strLogicOccurrenceId = windowId;
	RequireEditorStep(
		editor.Connect_ColliderLogic(patternId, collider, triggerId, status),
		status,
		"connect the manually selected Logic window");
	Require(
		EditorPattern(editor, patternId).LogicOccurrences.size() == 1u &&
			EditorPattern(editor, patternId).PresentationOccurrences.front().Anchor.strLogicOccurrenceId == windowId &&
			EditorPattern(editor, patternId).LogicOccurrences.front().OnSuccessLogicIds.empty(),
		"manual Collider connection duplicated Logic or assigned a Result");

	string resultId;

	RequireEditorStep(
		editor.Create_Logic("Manual Mario stage 2", "RESULT", resultId, status),
		status,
		"create a separate manual Result");
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION result;
	result.strLogicType = "RESULT";
	result.strOutcomeKind = "MARIO_ENTER";
	result.Outcome.iMarioEntryStage = 2u;
	RequireEditorStep(editor.Set_LogicDefinitionValues(resultId, result, status), status, "set the manual Mario stage");

	const auto beforeInvalidResult = editor.Get_Composition();
	auto invalidResult = result;
	invalidResult.Outcome.iMarioEntryStage = 5u;
	Require(
		!editor.Set_LogicDefinitionValues(resultId, invalidResult, status) &&
			editor.Get_Composition() == beforeInvalidResult,
		"invalid Mario stage changed the Result");
	Require(
		!editor.Set_LogicBoxOutcomes(patternId, windowId, KOUKU_SAYDON_OUTCOME_SLOT::FAIL, {resultId}, status) &&
			editor.Get_Composition() == beforeInvalidResult,
		"ENTER_AREA accepted an unavailable Fail slot");
	RequireEditorStep(
		editor.Set_LogicBoxOutcomes(patternId, windowId, KOUKU_SAYDON_OUTCOME_SLOT::SUCCESS, {resultId}, status),
		status,
		"connect only the requested Mario Success Result");
	RequireEditorRoundtrip(editor);

	const auto& saved = EditorPattern(editor, patternId);
	const auto savedResult = ranges::find(
		editor.Get_Composition().Logics,
		resultId,
		&Client::KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION::strLogicId);

	Require(
		savedResult != editor.Get_Composition().Logics.end() && savedResult->strOutcomeKind == "MARIO_ENTER" &&
			savedResult->Outcome.iMarioEntryStage == 2u,
		"manual Save/Reopen lost the selected Mario Result stage");
	Require(
		saved.Stages.empty() && saved.iDurationMs == 6000u && saved.LogicOccurrences.size() == 1u &&
			saved.PresentationOccurrences.size() == 1u &&
			saved.LogicOccurrences.front().OnSuccessLogicIds == vector<string>{resultId} &&
			saved.LogicOccurrences.front().OnFailLogicIds.empty() &&
			saved.LogicOccurrences.front().OnTimeoutLogicIds.empty() &&
			saved.PresentationOccurrences.front().Anchor.strLogicOccurrenceId == windowId &&
			EditorPattern(editor, sourcePattern.strPatternId) == sourcePattern &&
			std::all_of(
				baseline.Logics.begin(),
				baseline.Logics.end(),
				[&](const auto& original)
				{
					return std::find(
							   editor.Get_Composition().Logics.begin(),
							   editor.Get_Composition().Logics.end(),
							   original) != editor.Get_Composition().Logics.end();
				}),
		"manual Save/Reopen lost the requested links or changed an existing source Pattern/Logic");

	const DWORD evidenceSize = GetEnvironmentVariableW(L"LOSTARK_KOUKU_MANUAL_EVIDENCE_PATH", nullptr, 0u);
	const auto evidenceBytes = evidenceSize ? ReadText(sourcePath) : string{};

	Require(WriteText(sourcePath, originalBytes), "restore manual Logic fixture");

	if (evidenceSize)
	{
		vector<wchar_t> evidencePath(evidenceSize);
		const DWORD copied =
			GetEnvironmentVariableW(L"LOSTARK_KOUKU_MANUAL_EVIDENCE_PATH", evidencePath.data(), evidenceSize);

		Require(
			copied != 0u && copied < evidenceSize && WriteText(filesystem::path(evidencePath.data()), evidenceBytes),
			"preserve requested manual Logic evidence");
	}

	cout
		<< "Kouku manual Logic: empty Pattern lifetime, separate Collider/Result, Mario stage 2, invalid rollback and Save-Reopen passed\n";
}

// 일반 Append가 주사위 선택 창 하나에 카드 정책을 고정하는지 실제 편집 API로 확인한다.
// 저장본은 기존 suite의 임시 Data 사본이며 정본과 UI는 건드리지 않는다. 실패도 선택과 ordinal까지 보존해야 한다.
// 호출 위치 · VerifyKoukuEditorRoundtrip
// 검사 조건 중 findDefinition(editor.Get_Composition(), cloneId) == frozen가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyKoukuDiceDurationAuthoring(const filesystem::path& sourcePath)
{
	using namespace Client;
	const string originalBytes = ReadText(sourcePath);
	CKoukuCompositionWorkbench editorHost;
	auto& editor = editorHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);
	string status;

	RequireEditorStep(editor.Reload(status), status, "load single Duration dice fixture");

	const auto findDefinition = [](const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
								   const string& id) -> const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION&
	{
		const auto found =
			ranges::find(document.Logics, id, &Client::KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION::strLogicId);

		Require(found != document.Logics.end(), "dice contract definition is missing");
		return *found;
	};
	const auto legacy = findDefinition(editor.Get_Composition(), "koukusaydon.g1.logic.86");
	const auto savedPolicy = findDefinition(editor.Get_Composition(), "koukusaydon.g1.logic.73");
	const auto legacyPattern = EditorPattern(editor, "KOUKUSAYDON_G1_PATTERN_78");

	Require(
		legacy.strJudgementKind == "CARD_DICE_BIND" && legacy.Pursuit.PursuitVisualIds.empty() &&
			savedPolicy.strLogicType == "DURATION" && savedPolicy.strJudgementKind == "PURSUIT_PROJECTILES" &&
			!savedPolicy.Pursuit.PursuitVisualIds.empty(),
		"saved Dice selection and pursuit fixtures changed their roles");
	RequireEditorRoundtrip(editor);
	Require(
		findDefinition(editor.Get_Composition(), legacy.strLogicId) == legacy &&
			EditorPattern(editor, legacyPattern.strPatternId) == legacyPattern,
		"legacy Dice Save/Reopen added pursuit policy or changed its existing Pattern");

	const auto baseline = editor.Get_Composition();
	editor.Select_WorkbenchBoss(COMPOSITION_WORKBENCH_BOSS::KOUKU_SAYDON);
	RequireEditorStep(editor.Select_ActorProfile("MN_RPCT_05", status), status, "select Dice Saydon body");
	RequireEditorStep(
		editor.Set_PatternCreationDestination({}, {}, status),
		status,
		"select independent Dice destination");
	string patternId, windowId;

	RequireEditorStep(
		editor.Create_Pattern("Unpublished single Duration dice", "MECHANIC", patternId, status),
		status,
		"create empty single Duration Dice Pattern");
	RequireEditorStep(
		editor.Append_LogicBox(patternId, legacy.strLogicId, 500u, 16000u, windowId, status),
		status,
		"append one Dice Duration with saved pursuit defaults");

	const auto placed = EditorPattern(editor, patternId);

	Require(
		placed.iDurationMs == 16500u && placed.Stages.empty() && placed.LogicOccurrences.size() == 1u &&
			placed.PresentationOccurrences.empty() && placed.SummonOccurrences.empty() &&
			placed.WorldOccurrences.empty(),
		"Dice Append created extra boxes, animation, Collider or Effect placements");

	const auto& box = placed.LogicOccurrences.front();

	Require(
		box.strOccurrenceId == windowId && box.iStartMs == 500u && box.iDurationMs == 16000u &&
			box.strLogicId != legacy.strLogicId && box.strLogicId != savedPolicy.strLogicId &&
			box.OnSuccessLogicIds.empty() && box.OnFailLogicIds.empty() && box.OnTimeoutLogicIds.empty(),
		"Dice Append did not keep one independent policy definition with empty outcome slots");

	const string cloneId = box.strLogicId;
	const auto frozen = findDefinition(editor.Get_Composition(), cloneId);

	// 원본 정책의 모든 값과 비교하되 복제본이 소유해야 하는 identity/주사위 종류만 별도로 기대한다.
	auto expected = savedPolicy;
	expected.strLogicId = cloneId;
	expected.strDisplayName = frozen.strDisplayName;
	expected.strLogicType = legacy.strLogicType;
	expected.strJudgementKind = legacy.strJudgementKind;
	Require(
		frozen == expected && frozen.strDisplayName.starts_with(legacy.strDisplayName) &&
			editor.Get_Composition().Logics.size() == baseline.Logics.size() + 1u &&
			findDefinition(editor.Get_Composition(), legacy.strLogicId) == legacy &&
			findDefinition(editor.Get_Composition(), savedPolicy.strLogicId) == savedPolicy &&
			EditorPattern(editor, legacyPattern.strPatternId) == legacyPattern,
		"Dice Append lost saved pursuit fields or modified shared Logic 73/86 or P78");
	RequireEditorRoundtrip(editor);
	Require(
		findDefinition(editor.Get_Composition(), cloneId) == frozen && EditorPattern(editor, patternId) == placed,
		"Dice Save/Reopen lost the cloned policy or its one Duration box");

	const string evidenceBytes = ReadText(sourcePath);
	const DWORD evidenceSize = GetEnvironmentVariableW(L"LOSTARK_KOUKU_DICE_EVIDENCE_PATH", nullptr, 0u);

	// 복제 후 원본 정책을 편집해도 이미 배치한 창은 자신의 저장값을 계속 사용해야 한다.
	auto changedPolicy = savedPolicy;
	changedPolicy.Pursuit.fPursuitSpeedMps = 7.25;
	changedPolicy.Pursuit.fContactRadiusM = .75;
	changedPolicy.Pursuit.fPursuitMaxDistanceM = 27.0;
	changedPolicy.Tracking.iSpawnIntervalMs = 2500u;
	RequireEditorStep(
		editor.Set_LogicDefinitionValues(savedPolicy.strLogicId, changedPolicy, status),
		status,
		"edit source pursuit policy after Dice clone");
	Require(
		findDefinition(editor.Get_Composition(), cloneId) == frozen &&
			findDefinition(editor.Get_Composition(), legacy.strLogicId) == legacy,
		"later source policy edits leaked into the independent Dice definition");
	RequireEditorRoundtrip(editor);
	Require(
		findDefinition(editor.Get_Composition(), cloneId) == frozen,
		"source policy edit changed frozen Dice values after Save/Reopen");

	// 판단 1. 저장된 기본 정책이 없거나 다른 종류면 누락된 값을 추측하지 않는다.
	// 완전한 정책을 사용자가 넘긴 경우에는 그 입력만으로 성공하며 원본 73의 존재를 요구하지 않는다.
	for (const bool wrongKind : {false, true})
	{
		// 앞 Save가 올린 revision을 독립 실패 fixture에 가져오지 않도록 디스크와 로드 기준을 함께 복원한다.
		Require(WriteText(sourcePath, originalBytes), "restore Dice rejection baseline source");
		RequireEditorStep(editor.Reload(status), status, "reload Dice rejection baseline");
		Require(editor.Get_Composition() == baseline, "Dice rejection reload changed its baseline");
		RequireEditorStep(
			editor.Create_Pattern("Dice missing policy rollback", "MECHANIC", patternId, status),
			status,
			"create empty Dice rejection Pattern");

		auto missingPolicy = editor.Get_Composition();
		std::erase_if(
			missingPolicy.Logics,
			[&](const auto& row)
			{
				return row.strLogicId == savedPolicy.strLogicId;
			});

		if (wrongKind)
		{
			auto wrong = legacy;
			wrong.strLogicId = savedPolicy.strLogicId;
			missingPolicy.Logics.push_back(std::move(wrong));
		}

		RequireEditorStep(
			CKoukuSaydonWorkbenchTestAccess::Commit(editor, std::move(missingPolicy), status),
			status,
			"stage absent or wrong-kind saved pursuit policy");

		const auto before = editor.Get_Composition();
		const auto generation = editor.Get_DraftGeneration();
		const auto selectedPattern = editor.Get_SelectedPatternId();
		const auto selectedLogic = CKoukuSaydonWorkbenchTestAccess::SelectedLogicBox(editor);
		const auto selectedBoxes = CKoukuSaydonWorkbenchTestAccess::SelectedBoxes(editor);
		const bool dirty = editor.Is_Dirty();
		const string disk = ReadText(sourcePath);
		windowId = "unchanged.output";
		Require(
			!editor.Append_LogicBox(patternId, legacy.strLogicId, 500u, 16000u, windowId, status) && !status.empty() &&
				windowId == "unchanged.output" && editor.Get_Composition() == before &&
				editor.Get_DraftGeneration() == generation && editor.Is_Dirty() == dirty &&
				editor.Get_SelectedPatternId() == selectedPattern &&
				CKoukuSaydonWorkbenchTestAccess::SelectedLogicBox(editor) == selectedLogic &&
				CKoukuSaydonWorkbenchTestAccess::SelectedBoxes(editor) == selectedBoxes && ReadText(sourcePath) == disk,
			"missing or wrong-kind Dice policy changed the draft, clocks, ordinals, selection, output or disk");

		// 판단 1-1. 주사위 지속시간을 실제 지원 논리 박스에 추가하는 경우에만 정상 편집 단계를 밟는다. 잘못된 박스 종류를 일부러 쓴 사례에는 이 성공 전제를 적용하지 않는다.
		if (!wrongKind)
		{
			RequireEditorStep(
				editor.Append_LogicBox(patternId, legacy.strLogicId, 500u, 16000u, windowId, status, &frozen),
				status,
				"append complete Dice policy without saved Logic 73");

			const auto explicitBox = EditorPattern(editor, patternId).LogicOccurrences.front();
			const auto explicitDefinition = findDefinition(editor.Get_Composition(), explicitBox.strLogicId);
			auto explicitExpected = frozen;
			explicitExpected.strLogicId = explicitDefinition.strLogicId;
			explicitExpected.strDisplayName = explicitDefinition.strDisplayName;
			Require(
				explicitDefinition == explicitExpected &&
					EditorPattern(editor, patternId).LogicOccurrences.size() == 1u,
				"explicit Dice policy depended on missing saved defaults or changed its fields");
			RequireEditorRoundtrip(editor);
		}
	}

	// 존재하지만 비어 있는 키도 부분 정책이다. 이를 legacy 무설정으로 읽으면 Apply에서 입력이 조용히 사라진다.
	const string clean = CKoukuSaydonCompositionDocument::Serialize(baseline);
	const string marker = "\"logicId\": \"koukusaydon.g1.logic.86\"";
	const auto markerAt = clean.find(marker);

	Require(markerAt != string::npos, "serialized Dice fixture lost its legacy definition");

	for (const char* field : {", \"homing\": false", ", \"spawnIntervalMs\": 0", ", \"projectileHits\": []"})
	{
		string malformed = clean;
		malformed.insert(markerAt + marker.size(), field);

		auto preserved = baseline;

		Require(
			!CKoukuSaydonCompositionDocument::Parse_Text(malformed, preserved, status) && !status.empty() &&
				preserved == baseline,
			"partial Dice pursuit policy parsed successfully or replaced the previous document");
	}

	Require(WriteText(sourcePath, originalBytes), "restore single Duration Dice fixture");

	if (evidenceSize)
	{
		vector<wchar_t> evidencePath(evidenceSize);
		const DWORD copied =
			GetEnvironmentVariableW(L"LOSTARK_KOUKU_DICE_EVIDENCE_PATH", evidencePath.data(), evidenceSize);

		Require(
			copied != 0u && copied < evidenceSize && WriteText(filesystem::path(evidencePath.data()), evidenceBytes),
			"preserve optional single Duration Dice evidence");
	}

	cout
		<< "Kouku Dice Duration: legacy P78/86 preserved, one box, saved 73 policy clone " << cloneId
		<< ", independent edits, Save-Reopen, missing/wrong-kind rollback, explicit policy and partial-policy rejection passed\n";
}

// 환경변수가 있는 수동 검증 실행에서만 실제 저장 문서를 남긴다. 정상 suite에는 추가 파일을 만들지 않는다.
// 대표 호출 위치 · VerifyKoukuHulaStoredSummon
// 환경 변수가 지정한 경로가 있을 때만 편집 증거 바이트를 파일에 기록한다.
static void PreserveOptionalEditorEvidence(const wchar_t* variable, const string& bytes, const wchar_t* suffix = L"")
{
	const DWORD count = GetEnvironmentVariableW(variable, nullptr, 0u);

	if (!count)
	{
		return;
	}

	vector<wchar_t> path(count);
	const DWORD copied = GetEnvironmentVariableW(variable, path.data(), count);

	Require(
		copied && copied < count && WriteText(filesystem::path(wstring(path.data()) + suffix), bytes),
		"preserve optional manual mechanic evidence");
}

// Resources Append로 먼저 만든 미연결 Draft를 저장한 뒤, 사용자가 별도 Effect를 연결하는 실제 API 순서를 확인한다.
// 완성 전 문서를 실행 가능한 Product로 승격하지 않으며 원본557/P13은 어느 단계에서도 수정하지 않는다.
// 호출 위치 · VerifyKoukuEditorRoundtrip
// 검사 조건 중 sourceEffect != originalPattern.PresentationOccurrences.end()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyKoukuJokerManualBinding(const filesystem::path& sourcePath)
{
	using namespace Client;
	const auto originalBytes = ReadText(sourcePath);
	CKoukuCompositionWorkbench editorHost;
	auto& editor = editorHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);
	string status, patternId, windowId;

	RequireEditorStep(editor.Reload(status), status, "load manual Joker fixture");

	const auto baseline = editor.Get_Composition();
	const auto originalPattern = EditorPattern(editor, "KOUKUSAYDON_G1_PATTERN_13");
	const auto findLogic = [](const auto& document,
							  const string& id) -> const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION&
	{
		const auto found =
			ranges::find(document.Logics, id, &Client::KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION::strLogicId);

		Require(found != document.Logics.end(), "Joker definition is missing");
		return *found;
	};
	const auto original = findLogic(baseline, "koukusaydon.g1.logic.557");
	editor.Select_WorkbenchBoss(COMPOSITION_WORKBENCH_BOSS::KOUKU_SAYDON_GATE2);
	RequireEditorStep(editor.Select_ActorProfile("MN_RPCT_06", status), status, "select big Saydon for Joker");
	RequireEditorStep(
		editor.Set_PatternCreationDestination({}, {}, status),
		status,
		"select standalone Joker destination");
	RequireEditorStep(
		editor.Create_Pattern("Unpublished manual Joker", "MECHANIC", patternId, status),
		status,
		"create manual Joker Pattern");
	RequireEditorStep(
		editor.Append_LogicBox(patternId, original.strLogicId, 500u, 4000u, windowId, status),
		status,
		"append unlinked Joker Duration");

	const auto placed = EditorPattern(editor, patternId);
	const auto cloneId = placed.LogicOccurrences.front().strLogicId;
	const auto unlinked = findLogic(editor.Get_Composition(), cloneId);

	Require(
		placed.strAuthoringStatus == "DRAFT" && placed.iDurationMs == 4500u && placed.LogicOccurrences.size() == 1u &&
			placed.PresentationOccurrences.empty() && placed.Stages.empty() && cloneId != original.strLogicId &&
			unlinked.Tracking.strTrackingPresentationOccurrenceId.empty() &&
			unlinked.strJudgementKind == "BOSS_RANDOM_TARGET" &&
			findLogic(editor.Get_Composition(), original.strLogicId) == original &&
			EditorPattern(editor, originalPattern.strPatternId) == originalPattern,
		"Joker Append copied Effect setup or retained/shared the source Pattern reference");
	RequireEditorRoundtrip(editor);

	const auto unlinkedBytes = ReadText(sourcePath);
	const auto unlinkedDocument = editor.Get_Composition();

	// 판단 1. 잘못된 추적 occurrence ID들을 한 번에 하나씩 연결한다. 조커 연출 참조가 실제로 존재하고 종류가 맞는 발생만 가리키는지 검사한다.
	for (const string id :
		 {original.Tracking.strTrackingPresentationOccurrenceId, string("missing.joker.effect"), string("bad id")})
	{
		auto invalid = unlinked;
		invalid.Tracking.strTrackingPresentationOccurrenceId = id;

		const auto generation = editor.Get_DraftGeneration();

		Require(
			!editor.Set_LogicDefinitionValues(cloneId, invalid, status) && !status.empty() &&
				editor.Get_Composition() == unlinkedDocument && editor.Get_DraftGeneration() == generation &&
				ReadText(sourcePath) == unlinkedBytes,
			"invalid explicit Joker reference changed the Draft or source");
	}

	auto product = unlinkedDocument;
	auto& productPattern =
		*ranges::find(product.Patterns, patternId, &Client::KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);

	productPattern.strAuthoringStatus = "PRODUCT";
	Require(
		!CKoukuSaydonCompositionDocument::Validate(product, {}, status) && !status.empty(),
		"unlinked Joker became a valid Product");

	auto overlap = unlinkedDocument;
	auto& overlapPattern =
		*ranges::find(overlap.Patterns, patternId, &Client::KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);
	auto extra = overlapPattern.LogicOccurrences.front();
	extra.strOccurrenceId = patternId + ".logic." + to_string(overlapPattern.iNextLogicOccurrenceOrdinal++);
	overlapPattern.LogicOccurrences.push_back(extra);
	Require(
		!CKoukuSaydonCompositionDocument::Validate(overlap, {}, status),
		"unlinked Draft bypassed Joker overlap protection");

	const auto sourceEffect = ranges::find(
		originalPattern.PresentationOccurrences,
		original.Tracking.strTrackingPresentationOccurrenceId,
		&Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE::strOccurrenceId);

	Require(sourceEffect != originalPattern.PresentationOccurrences.end(), "source Joker Effect is missing");

	const auto resource = std::find_if(
		baseline.PresentationResources.begin(),
		baseline.PresentationResources.end(),
		[&](const auto& row)
		{
			return row.strResourceId == sourceEffect->strResourceId;
		});

	Require(resource != baseline.PresentationResources.end(), "source Joker resource is missing");

	// 저장된 Effect의 Append 버튼을 그대로 호출하되 catalog의 GPU/브라우저 경계만 기존 CPU metadata fixture로 격리한다.
	// 이 fixture의 임시 길이는 바로 아래에서 사용자가 지정하는 4초로 바꾸며 원본 resource의 저장값은 고치지 않는다.
	auto effectMetadata = std::make_shared<EFFECT_DOCUMENT_DESC>();
	effectMetadata->Elements.emplace_back();
	effectMetadata->Elements.back().bVisible = true;

	// 이 하네스가 사용하는 JOKER_EFFECT_METADATA_SCOPE의 테스트 동작을 묶는다. JOKER_EFFECT_METADATA_SCOPE, ~JOKER_EFFECT_METADATA_SCOPE에서 접근할 수 있다.
	struct JOKER_EFFECT_METADATA_SCOPE
	{
		// 조커 이펙트 검사가 사용할 ID와 문서를 테스트 범위 동안 조회할 수 있게 한다.
		JOKER_EFFECT_METADATA_SCOPE(const string& id, shared_ptr<const EFFECT_DOCUMENT_DESC> document)
		{
			g_AppendEffectFixtureId = id;
			g_AppendEffectFixture = std::move(document);
		}
		// 이 단계에서 g_AppendEffectFixture이 보관하던 자원 참조를 교체하거나 해제한다.
		~JOKER_EFFECT_METADATA_SCOPE()
		{
			g_AppendEffectFixture.reset();
			g_AppendEffectFixtureId.clear();
		}
	} effectMetadataScope(resource->strAssetId, effectMetadata);

	RequireEditorStep(
		CKoukuSaydonWorkbenchTestAccess::AppendSavedPresentation(editor, resource->strResourceId, status),
		status,
		"append separately chosen Joker Effect");

	auto effect = EditorPattern(editor, patternId).PresentationOccurrences.front();
	effect.iStartMs = 500u;
	effect.iDurationMs = 4000u;
	effect.Anchor.strAnchorKind = "BOSS";
	effect.Anchor.bFollowBoss = true;
	effect.Anchor.strBone.clear();
	effect.Anchor.strAnchorPresentationOccurrenceId.clear();
	effect.Effect.bLoopEffectToDuration = true;
	RequireEditorStep(
		editor.Set_PresentationBox(patternId, effect, status),
		status,
		"set manual Joker Effect lifetime and anchor");

	auto linked = unlinked;
	linked.Tracking.strTrackingPresentationOccurrenceId = effect.strOccurrenceId;
	RequireEditorStep(
		editor.Set_LogicDefinitionValues(cloneId, linked, status),
		status,
		"connect manual Target-facing Effect");
	RequireEditorRoundtrip(editor);

	const auto completed = editor.Get_Composition();
	const auto completedBytes = ReadText(sourcePath);

	for (unsigned variant = 0u; variant < 4u; ++variant)
	{
		auto invalid = effect;

		if (variant == 0u)
		{
			invalid.iDurationMs = 3999u;
		}
		else if (variant == 1u)
		{
			invalid.Anchor.strAnchorKind = "MAP";
			invalid.Anchor.bFollowBoss = false;
		}
		else if (variant == 2u)
		{
			invalid.Anchor.bFollowBoss = false;
		}
		else
		{
			invalid.Anchor.strBone = "Bip001";
		}

		Require(
			!editor.Set_PresentationBox(patternId, invalid, status) && editor.Get_Composition() == completed &&
				ReadText(sourcePath) == completedBytes,
			"connected Joker accepted short, fixed, MAP or bone Effect and mutated its saved state");
	}

	Require(
		findLogic(completed, original.strLogicId) == original &&
			EditorPattern(editor, originalPattern.strPatternId) == originalPattern &&
			findLogic(completed, cloneId).Tracking.strTrackingPresentationOccurrenceId == effect.strOccurrenceId,
		"manual Joker completion changed the original definition or lost its independent binding");
	Require(WriteText(sourcePath, originalBytes), "restore manual Joker source");
	PreserveOptionalEditorEvidence(L"LOSTARK_KOUKU_JOKER_EVIDENCE_PATH", completedBytes);
	PreserveOptionalEditorEvidence(L"LOSTARK_KOUKU_JOKER_EVIDENCE_PATH", unlinkedBytes, L".unlinked.json");
	cout
		<< "Kouku manual Joker: unlinked Draft Save-Reopen, separate Effect binding, strict Product/invalid reference/overlap/anchor rollback, source557/P13 preservation PASS; pattern="
		<< patternId << " logic=" << cloneId << '\n';
}

// 이름 전용 Summon8의 저장된 열 자리 배치를 새 occurrence에 복사하고 기존 lane의 시간·내용을 보존하는지 확인한다.
// 실패 fixture도 정상 문서의 후보만 사용하며 불법 내부 상태나 Data 정본 변경으로 Append를 우회하지 않는다.
// 호출 위치 · VerifyKoukuEditorRoundtrip
// 검사 조건 중 storedAt != originalPattern.SummonOccurrences.end()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyKoukuHulaStoredSummon(const filesystem::path& sourcePath)
{
	using namespace Client;
	const auto originalBytes = ReadText(sourcePath);
	CKoukuCompositionWorkbench editorHost;
	auto& editor = editorHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);
	string status, patternId, occurrenceId;

	RequireEditorStep(editor.Reload(status), status, "load stored Hula Summon fixture");

	const auto baseline = editor.Get_Composition();
	const auto originalPattern = EditorPattern(editor, "KOUKUSAYDON_G1_PATTERN_25");
	const auto storedAt = ranges::find(
		originalPattern.SummonOccurrences,
		"koukusaydon.g1.summon.8",
		&Client::KOUKU_SAYDON_COMPOSITION_SUMMON_OCCURRENCE::strSummonId);

	Require(storedAt != originalPattern.SummonOccurrences.end(), "Hula stored occurrence is missing");

	const auto stored = *storedAt;

	Require(stored.PatternSpawns.size() == 10u, "Hula stored layout no longer has ten children");

	const auto child = EditorPattern(editor, stored.PatternSpawns.front().strPatternId);
	uint32_t childDuration = child.iDurationMs;

	// 판단 1. 자식 패턴의 전체 길이가 지정되지 않은 표본은 단계별 지속시간의 합에서 길이를 얻는다. 훌라 소환의 종료 예상을 같은 시간축에서 계산한다.
	if (!childDuration)
	{
		for (const auto& stage : child.Stages)
		{
			childDuration += stage.iDurationMs;
		}
	}

	editor.Select_WorkbenchBoss(COMPOSITION_WORKBENCH_BOSS::KOUKU_SAYDON_GATE2);
	RequireEditorStep(editor.Select_ActorProfile("MN_RPCZ_00", status), status, "select Gate2 Kouku for Hula");
	RequireEditorStep(
		editor.Set_PatternCreationDestination({}, {}, status),
		status,
		"select standalone Hula destination");
	RequireEditorStep(
		editor.Create_Pattern("Unpublished stored Hula", "MECHANIC", patternId, status),
		status,
		"create empty Hula Pattern");
	RequireEditorStep(
		editor.Append_SummonBox(patternId, stored.strSummonId, 1000u, 1u, occurrenceId, status),
		status,
		"append stored Hula to empty Pattern");

	const auto placed = EditorPattern(editor, patternId);

	Require(
		placed.iDurationMs == 1000u + childDuration && placed.SummonOccurrences.size() == 1u &&
			placed.SummonOccurrences.front().iStartMs == 1000u &&
			placed.SummonOccurrences.front().iDurationMs == childDuration && placed.Stages.empty() &&
			placed.LogicOccurrences.empty() && placed.PresentationOccurrences.empty(),
		"Hula Append clipped the cursor/child lifetime or copied unrelated lanes");

	const auto& spawns = placed.SummonOccurrences.front().PatternSpawns;

	Require(spawns.size() == stored.PatternSpawns.size(), "Hula Append lost a spawn");

	for (size_t index = 0u; index < spawns.size(); ++index)
	{
		auto expected = stored.PatternSpawns[index];
		expected.strSpawnId = occurrenceId + ".spawn." + to_string(index + 1u);
		Require(
			spawns[index] == expected && spawns[index].strSpawnId != stored.PatternSpawns[index].strSpawnId,
			"Hula Append lost MAP coordinates/yaw/order or reused an old spawn identity");
	}

	Require(
		EditorPattern(editor, originalPattern.strPatternId) == originalPattern &&
			editor.Get_Composition().Summons == baseline.Summons,
		"Hula Append changed the source Pattern or Summon definition");
	RequireEditorRoundtrip(editor);

	const auto evidenceBytes = ReadText(sourcePath);

	// 방금 만든 새 spawn ID의 같은 배치도 정본 후보로 읽히므로 두 번째 Append가 성공해야 한다.
	RequireEditorStep(
		editor.Append_SummonBox(patternId, stored.strSummonId, 0u, 1u, occurrenceId, status),
		status,
		"append equivalent layouts whose spawn IDs differ");
	Require(
		EditorPattern(editor, patternId).SummonOccurrences.size() == 2u,
		"equivalent Hula layouts were treated as ambiguous");

	string shortId;

	RequireEditorStep(
		editor.Create_Pattern("Short Hula with existing lanes", "MECHANIC", shortId, status),
		status,
		"create short Hula parent");

	auto shortDocument = editor.Get_Composition();
	auto& shortPattern =
		*ranges::find(shortDocument.Patterns, shortId, &Client::KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);
	KOUKU_SAYDON_COMPOSITION_STAGE stage;
	stage.strStageId = "STAGE_1";
	stage.strActionId = shortId + ".action.1";
	stage.strStageKind = "ACTIVE";
	stage.iDurationMs = 1000u;
	shortPattern.Stages.push_back(stage);
	shortPattern.iNextStageOrdinal = 2u;
	shortPattern.iDurationMs = 1000u;
	KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE row;
	row.strOccurrenceId = shortId + ".presentation.1";
	row.strResourceId = "koukusaydon.effect.232ee6719545facad274";
	row.iDurationMs = 500u;
	shortPattern.PresentationOccurrences.push_back(row);
	shortPattern.iNextPresentationOccurrenceOrdinal = 2u;
	RequireEditorStep(
		CKoukuSaydonWorkbenchTestAccess::Commit(editor, shortDocument, status),
		status,
		"stage existing short Hula lanes");
	RequireEditorStep(
		editor.Append_SummonBox(shortId, stored.strSummonId, 5000u, 1u, occurrenceId, status),
		status,
		"extend short parent at delayed cursor");
	Require(
		EditorPattern(editor, shortId).iDurationMs == 5000u + childDuration &&
			EditorPattern(editor, shortId).Stages == shortPattern.Stages &&
			EditorPattern(editor, shortId).PresentationOccurrences == shortPattern.PresentationOccurrences,
		"Hula extension shifted or altered pre-existing Stage/Effect lanes");

	const auto beforeAmbiguity = editor.Get_Composition();
	const auto rejectAppend = [&](const string& target, uint32_t start, const string& summonId)
	{
		const auto before = editor.Get_Composition();
		const auto generation = editor.Get_DraftGeneration();
		const auto selected = editor.Get_SelectedPatternId();
		const auto boxes = CKoukuSaydonWorkbenchTestAccess::SelectedBoxes(editor);
		const auto selectedSummon = CKoukuSaydonWorkbenchTestAccess::SelectedSummonBox(editor);
		const bool dirty = editor.Is_Dirty();
		const auto bytes = ReadText(sourcePath);
		occurrenceId = "unchanged.hula.output";
		Require(
			!editor.Append_SummonBox(target, summonId, start, 1u, occurrenceId, status) && !status.empty() &&
				editor.Get_Composition() == before && editor.Get_DraftGeneration() == generation &&
				editor.Get_SelectedPatternId() == selected &&
				CKoukuSaydonWorkbenchTestAccess::SelectedBoxes(editor) == boxes &&
				CKoukuSaydonWorkbenchTestAccess::SelectedSummonBox(editor) == selectedSummon &&
				editor.Is_Dirty() == dirty && ReadText(sourcePath) == bytes && occurrenceId == "unchanged.hula.output",
			"rejected Hula Append changed draft, ordinal, selection, output or disk");
	};

	rejectAppend(shortId, 599999u, stored.strSummonId);
	rejectAppend(shortId, 0u, "missing.hula.summon");

	for (unsigned variant = 0u; variant < 3u; ++variant)
	{
		auto ambiguous = beforeAmbiguity;
		auto& source = *ranges::find(
			ambiguous.Patterns,
			originalPattern.strPatternId,
			&Client::KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);
		auto& sourceSpawns = ranges::find(
								 source.SummonOccurrences,
								 stored.strOccurrenceId,
								 &Client::KOUKU_SAYDON_COMPOSITION_SUMMON_OCCURRENCE::strOccurrenceId)
								 ->PatternSpawns;

		if (variant == 0u)
		{
			sourceSpawns.front().PositionOffset[0] += .25;
		}
		else if (variant == 1u)
		{
			sourceSpawns.front().fYawOffsetDegrees += 1.0;
		}
		else
		{
			std::swap(sourceSpawns.front(), sourceSpawns.back());
		}

		RequireEditorStep(
			CKoukuSaydonWorkbenchTestAccess::Commit(editor, ambiguous, status),
			status,
			"stage valid but ambiguous Hula layout");
		rejectAppend(shortId, 0u, stored.strSummonId);
	}

	RequireEditorStep(
		CKoukuSaydonWorkbenchTestAccess::Commit(editor, beforeAmbiguity, status),
		status,
		"restore consistent Hula layouts");
	RequireEditorStep(editor.Select_ActorProfile("MN_RPCT_06", status), status, "select incompatible Hula actor");
	string wrongScope;

	RequireEditorStep(
		editor.Create_Pattern("Wrong Hula owner", "MECHANIC", wrongScope, status),
		status,
		"create incompatible Hula parent");
	rejectAppend(wrongScope, 0u, stored.strSummonId);
	string freshSummon;

	RequireEditorStep(
		editor.Create_Summon("Unplaced empty Summon", freshSummon, status),
		status,
		"create Summon without stored policy");
	rejectAppend(wrongScope, 0u, freshSummon);
	RequireEditorStep(
		editor.Append_SummonBox(shortId, freshSummon, 0u, 1000u, occurrenceId, status),
		status,
		"keep unplaced Summon behavior on an existing timeline");
	Require(
		EditorPattern(editor, shortId).SummonOccurrences.back().PatternSpawns.empty(),
		"new empty Summon inherited an unrelated layout");
	RequireEditorRoundtrip(editor);
	Require(WriteText(sourcePath, originalBytes), "restore stored Hula source");
	PreserveOptionalEditorEvidence(L"LOSTARK_KOUKU_HULA_EVIDENCE_PATH", evidenceBytes);
	cout
		<< "Kouku Hula Summon: ten independent MAP spawns, empty/short/delayed lifetime, existing lanes, equivalent IDs, ambiguity/scope/limit rollback, Save-Reopen PASS; pattern="
		<< patternId << " childMs=" << childDuration << '\n';
}

static bool Has_NoSourceLogic(const Client::KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& row)
{
	return row.strSourceLogicId.empty();
}

// 실제 Resources Append가 한 번에 독립 Logic과 필요한 Effect/Sound를 완성하는지 검사한다.
// 임시 Data만 저장하고 원본 정책·무관한 패턴·실패 전 상태를 비교한다. GPU 표시는 별도 사용자 확인 대상이다.
// 호출 위치 · VerifyKoukuEditorRoundtrip
// 검사 조건 중 normalizedPolicy == original가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyKoukuCardRainDurationAppend(const filesystem::path& sourcePath)
{
	using namespace Client;
	const auto originalBytes = ReadText(sourcePath);
	CKoukuCompositionWorkbench editorHost;
	auto& editor = editorHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);
	string status, patternId, windowId;

	RequireEditorStep(editor.Reload(status), status, "load Card Rain Append fixture");

	const auto baseline = editor.Get_Composition();
	const auto findLogic = [](const auto& document,
							  const string& id) -> const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION&
	{
		const auto found =
			ranges::find(document.Logics, id, &Client::KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION::strLogicId);

		Require(found != document.Logics.end(), "Card Rain Logic definition is missing");
		return *found;
	};
	const auto original = findLogic(baseline, "koukusaydon.g1.logic.131");
	vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE> sourceRows;
	uint32_t sourceStart = UINT32_MAX;

	// 판단 1. 원래 카드비가 참조한 각 발사 묶음의 occurrence ID를 보존한다. 새 길이를 덧붙인 뒤 기존 연사 참조를 잃지 않는지 비교한다.
	for (const auto& volley : original.RandomVolley.RandomVolleyOccurrenceSets)
	{
		for (const auto& id : volley)
		{
			for (const auto& pattern : baseline.Patterns)
			{
				for (const auto& row : pattern.PresentationOccurrences)
				{
					if (row.strOccurrenceId == id &&
						(ranges::find(
							 sourceRows,
							 id,
							 &Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE::strOccurrenceId) ==
						 sourceRows.end()))
					{
						sourceRows.push_back(row);
						sourceStart = (std::min)(sourceStart, row.iStartMs);
					}
				}
			}
		}
	}

	Require(
		sourceRows.size() == 2u && !original.RandomVolley.RandomVolleyHits.empty(),
		"Card Rain fixture lacks its Effect/Sound and hit policy");

	const auto requireOriginalPreserved = [&]()
	{
		auto normalized = editor.Get_Composition();
		std::erase_if(
			normalized.Patterns,
			[&](const auto& row)
			{
				return (
					ranges::find(
						baseline.Patterns,
						row.strPatternId,
						&Client::KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId) == baseline.Patterns.end());
			});
		std::erase_if(
			normalized.Logics,
			[&](const auto& row)
			{
				return (
					ranges::find(
						baseline.Logics,
						row.strLogicId,
						&Client::KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION::strLogicId) == baseline.Logics.end());
			});
		normalized.iRevision = baseline.iRevision;
		normalized.iNextPatternOrdinal = baseline.iNextPatternOrdinal;
		normalized.iNextLogicOrdinal = baseline.iNextLogicOrdinal;
		Require(normalized == baseline, "Card Rain Append changed an original or unrelated document item");
	};
	const auto requireRejected = [&](auto&& operation, const char* message)
	{
		const auto before = editor.Get_Composition();
		const auto generation = editor.Get_DraftGeneration();
		const auto selection = CKoukuSaydonWorkbenchTestAccess::SelectedLogicBox(editor);
		const auto resource = CKoukuSaydonWorkbenchTestAccess::SelectedLogicResource(editor);
		const auto dirty = editor.Is_Dirty();
		const auto disk = ReadText(sourcePath);
		windowId = "unchanged.cardrain.output";
		Require(
			!operation() && !status.empty() && windowId == "unchanged.cardrain.output" &&
				editor.Get_Composition() == before && editor.Get_DraftGeneration() == generation &&
				editor.Is_Dirty() == dirty && CKoukuSaydonWorkbenchTestAccess::SelectedLogicBox(editor) == selection &&
				CKoukuSaydonWorkbenchTestAccess::SelectedLogicResource(editor) == resource &&
				ReadText(sourcePath) == disk,
			message);
	};

	editor.Select_WorkbenchBoss(COMPOSITION_WORKBENCH_BOSS::KOUKU_SAYDON);
	RequireEditorStep(editor.Select_ActorProfile("MN_RPCT_05", status), status, "select Card Rain owner");
	RequireEditorStep(editor.Set_PatternCreationDestination({}, {}, status), status, "select standalone destination");
	RequireEditorStep(
		editor.Create_Pattern("Playable Card Rain Append", "MECHANIC", patternId, status),
		status,
		"create empty Card Rain Pattern");
	CKoukuSaydonWorkbenchTestAccess::SelectLogicResource(editor, original.strLogicId);
	requireRejected(
		[&]()
		{
			return editor.Append_LogicBox(patternId, original.strLogicId, 500u, 10000u, windowId, status, &original);
		},
		"explicit foreign references were silently repaired");
	CKoukuSaydonWorkbenchTestAccess::FinishHistory(editor);

	const auto beforeAppend = editor.Get_Composition();

	RequireEditorStep(
		editor.Append_LogicBox(patternId, original.strLogicId, 500u, 10000u, windowId, status),
		status,
		"Append playable Card Rain once");

	const auto firstPattern = EditorPattern(editor, patternId);
	const auto firstWindow = firstPattern.LogicOccurrences.front();
	const auto placed = findLogic(editor.Get_Composition(), firstWindow.strLogicId);

	Require(
		firstPattern.LogicOccurrences.size() == 1u &&
			firstPattern.PresentationOccurrences.size() == sourceRows.size() && firstPattern.Stages.empty() &&
			firstPattern.WorldOccurrences.empty() && firstWindow.iStartMs == 500u &&
			firstWindow.iDurationMs == 10000u && firstWindow.strOccurrenceId == windowId,
		"Append failed to create one Logic and its exact presentation dependencies");
	Require(
		placed.strSourceLogicId == original.strLogicId && placed.strLogicId != original.strLogicId &&
			placed.strDisplayName == original.strDisplayName &&
			CKoukuSaydonWorkbenchTestAccess::SelectedLogicResource(editor) == original.strLogicId,
		"Append polluted the resource selection/name or lost its source provenance");

	auto normalizedPolicy = placed;
	normalizedPolicy.strLogicId = original.strLogicId;
	normalizedPolicy.strSourceLogicId.clear();
	normalizedPolicy.RandomVolley.RandomVolleyOccurrenceSets = original.RandomVolley.RandomVolleyOccurrenceSets;
	Require(normalizedPolicy == original, "Append changed damage, random placement, timing or other policy fields");

	for (size_t v = 0; v < original.RandomVolley.RandomVolleyOccurrenceSets.size(); ++v)
	{
		for (size_t i = 0; i < original.RandomVolley.RandomVolleyOccurrenceSets[v].size(); ++i)
		{
			const auto& oldId = original.RandomVolley.RandomVolleyOccurrenceSets[v][i];
			const auto& newId = placed.RandomVolley.RandomVolleyOccurrenceSets[v][i];
			const auto old = ranges::find(
				sourceRows,
				oldId,
				&Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE::strOccurrenceId);
			const auto row = ranges::find(
				firstPattern.PresentationOccurrences,
				newId,
				&Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE::strOccurrenceId);

			Require(
				old != sourceRows.end() && row != firstPattern.PresentationOccurrences.end() && oldId != newId,
				"Append retained foreign occurrence IDs");

			auto expected = *old;
			expected.strOccurrenceId = newId;
			expected.iStartMs = 500u + old->iStartMs - sourceStart;
			Require(*row == expected, "Append changed presentation payload or relative Effect/Sound timing");
		}
	}

	auto product = editor.Get_Composition();

	for (auto& pattern : product.Patterns)
	{
		if (pattern.strPatternId == patternId)
		{
			pattern.strAuthoringStatus = "PRODUCT";
		}
	}

	RequireEditorStep(
		CKoukuSaydonCompositionDocument::Validate(product, {}, status),
		status,
		"admit immediately connected Card Rain PRODUCT");

	const auto afterAppend = editor.Get_Composition();

	RequireEditorStep(editor.Undo_Edit(status), status, "undo complete Card Rain append");
	Require(editor.Get_Composition() == beforeAppend, "Undo left part of the Card Rain setup behind");
	RequireEditorStep(editor.Redo_Edit(status), status, "redo complete Card Rain append");
	Require(editor.Get_Composition() == afterAppend, "Redo changed the complete Card Rain setup");
	RequireEditorRoundtrip(editor);
	Require(
		findLogic(editor.Get_Composition(), placed.strLogicId) == placed &&
			EditorPattern(editor, patternId) == firstPattern,
		"Save/Reopen lost Card Rain source provenance or dependency identity");

	const auto firstEvidence = ReadText(sourcePath);

	for (const string id :
		 {original.RandomVolley.RandomVolleyOccurrenceSets.front().front(),
		  string("missing.cardrain.effect"),
		  string("bad id")})
	{
		auto invalid = placed;
		invalid.RandomVolley.RandomVolleyOccurrenceSets.front() = {id};
		requireRejected(
			[&]()
			{
				return editor.Set_LogicDefinitionValues(placed.strLogicId, invalid, status);
			},
			"invalid explicit reference changed Card Rain state");
	}

	// 같은 Pattern에서 다시 Append해도 첫 박스의 연출 identity와 시간을 공유하지 않는다.
	string secondWindow;

	RequireEditorStep(
		editor.Append_LogicBox(patternId, original.strLogicId, 8000u, 1000u, secondWindow, status),
		status,
		"Append second independent Card Rain at another cursor");

	const auto twice = EditorPattern(editor, patternId);
	const auto second = findLogic(editor.Get_Composition(), twice.LogicOccurrences.back().strLogicId);

	Require(
		twice.LogicOccurrences.size() == 2u && twice.LogicOccurrences.back().iStartMs == 8000u &&
			twice.LogicOccurrences.back().iDurationMs == 1000u &&
			twice.PresentationOccurrences.size() == sourceRows.size() * 2u && second.strLogicId != placed.strLogicId &&
			second.strDisplayName == original.strDisplayName && second.strSourceLogicId == original.strLogicId &&
			second.RandomVolley.RandomVolleyOccurrenceSets != placed.RandomVolley.RandomVolleyOccurrenceSets &&
			findLogic(editor.Get_Composition(), placed.strLogicId) == placed,
		"repeated Append shared or renamed a previous occurrence definition");

	for (size_t v = 0; v < original.RandomVolley.RandomVolleyOccurrenceSets.size(); ++v)
	{
		for (size_t i = 0; i < original.RandomVolley.RandomVolleyOccurrenceSets[v].size(); ++i)
		{
			const auto old = std::find_if(
				sourceRows.begin(),
				sourceRows.end(),
				[&](const auto& row)
				{
					return row.strOccurrenceId == original.RandomVolley.RandomVolleyOccurrenceSets[v][i];
				});
			const auto row = std::find_if(
				twice.PresentationOccurrences.begin(),
				twice.PresentationOccurrences.end(),
				[&](const auto& row)
				{
					return row.strOccurrenceId == second.RandomVolley.RandomVolleyOccurrenceSets[v][i];
				});

			Require(
				old != sourceRows.end() && row != twice.PresentationOccurrences.end(),
				"second Append lost a template");

			auto expected = *old;
			expected.strOccurrenceId = row->strOccurrenceId;
			expected.iStartMs = 8000u + old->iStartMs - sourceStart;
			Require(*row == expected, "second Append reused the first occurrence clock or changed template values");
		}
	}

	Require(
		std::count_if(
			editor.Get_Composition().Logics.begin(),
			editor.Get_Composition().Logics.end(),
			Has_NoSourceLogic) == std::count_if(baseline.Logics.begin(), baseline.Logics.end(), Has_NoSourceLogic),
		"Append added another catalog resource instead of a placement-owned definition");
	RequireEditorRoundtrip(editor);
	CKoukuSaydonWorkbenchTestAccess::FinishHistory(editor);

	const auto beforeDelete = editor.Get_Composition();

	RequireEditorStep(
		editor.Delete_LogicBox(patternId, secondWindow, status),
		status,
		"delete second Card Rain placement");
	Require(
		std::none_of(
			editor.Get_Composition().Logics.begin(),
			editor.Get_Composition().Logics.end(),
			[&](const auto& row)
			{
				return row.strLogicId == second.strLogicId;
			}) &&
			findLogic(editor.Get_Composition(), original.strLogicId) == original &&
			findLogic(editor.Get_Composition(), placed.strLogicId) == placed,
		"Delete retained an orphan placement definition or deleted a still-owned original");
	RequireEditorStep(editor.Undo_Edit(status), status, "undo Card Rain placement cleanup");
	Require(editor.Get_Composition() == beforeDelete, "Undo did not restore the placement-owned definition");
	RequireEditorStep(editor.Redo_Edit(status), status, "redo Card Rain placement cleanup");
	requireOriginalPreserved();
	Require(WriteText(sourcePath, originalBytes), "restore Card Rain scratch source");
	PreserveOptionalEditorEvidence(L"LOSTARK_KOUKU_CARD_RAIN_APPEND_EVIDENCE_PATH", firstEvidence);
	cout
		<< "Kouku Card Rain Append: complete Effect/Sound remap, immediate PRODUCT, original selection/catalog, exact policy, independent repeated Append, Undo/Redo, rollback and Save/Reopen PASS; pattern="
		<< patternId << '\n';
}

// MainApp에서 승인한 DAMAGE 포함 group의 metadata를 받아 배치하는 편집 API 경계를 검사한다.
// catalog의 실제 group 승인 predicate는 별도 추출 fixture가 검증하며 여기서는 UI/World/Server를 만들지 않는다.
// 호출 위치 · VerifyKoukuEditorRoundtrip
// 검사 조건 중 sequencePlacement == entrance가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyKoukuCircusWorldAppend(const filesystem::path& sourcePath)
{
	using namespace Client;
	const auto originalBytes = ReadText(sourcePath);
	CKoukuCompositionWorkbench editorHost;
	auto& editor = editorHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);
	string status, patternId;

	RequireEditorStep(editor.Reload(status), status, "load Circus World Append fixture");

	const auto baseline = editor.Get_Composition();
	editor.Select_WorkbenchBoss(COMPOSITION_WORKBENCH_BOSS::KOUKU_SAYDON);
	RequireEditorStep(editor.Select_ActorProfile("MN_RPCT_05", status), status, "select Circus World Saydon owner");
	RequireEditorStep(
		editor.Set_PatternCreationDestination({}, {}, status),
		status,
		"select independent Circus World destination");
	RequireEditorStep(
		editor.Create_Pattern("Unpublished Circus World Append", "NORMAL", patternId, status),
		status,
		"create Circus World Pattern");
	RequireEditorStep(
		editor.Set_PatternDuration(patternId, 20000u, status),
		status,
		"set Circus World parent lifetime");

	const auto emptyPattern = EditorPattern(editor, patternId);
	KOUKU_SAYDON_WORLD_PLACEMENT seed;
	seed.Position = {12.0, 3.0, -8.0};
	seed.RotationDegrees = {0.0, 35.0, 0.0};
	seed.Scale = {1.0, 1.0, 1.0};
	unsigned placementCalls = 0u, characterCalls = 0u;
	KOUKU_SAYDON_WORLD_PLACEMENT entrance;
	entrance.Position = {3.25, 8.08054, -7.5};
	editorHost.Set_WorldPlacementResolver(
		[&](auto& placement, auto&)
		{
			++characterCalls;
			placement = entrance;
			return true;
		});
	editor.Set_WorldAppendPlacementResolver(
		[&](const auto& owner, auto& placement, auto&)
		{
			Require(
				owner.strPatternId == patternId && owner.strGateId == "GATE1" &&
					owner.strTargetBossPlacementId == "boss.koukusaydon.g1.saydon",
				"new World Append lost the selected Pattern's Gate or Boss target");
			++placementCalls;
			placement = seed;
			return true;
		});

	for (const char* id : {"koukusaydon.g1.world.30", "koukusaydon.g1.world.31"})
	{
		const auto found =
			ranges::find(baseline.Worlds, id, &Client::KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION::strWorldId);

		Require(
			found != baseline.Worlds.end() && found->strCompanionEffectResourceId.empty(),
			"saved Circus World group fixture is missing or changed its companion policy");
		KOUKU_WORLD_SEQUENCE_RESOURCE resource;
		resource.strInstanceId = found->strSequenceInstanceId;
		resource.strObjectResourceId = found->strObjectResourceId;
		resource.strDisplayName = found->strDisplayName;
		resource.strObjectDisplayName = found->strDisplayName;
		resource.bEnabled = true;
		resource.bSupportsPlacement = true;
		resource.bMotionGroup = true;
		resource.bDefaultMotion = true;

		const bool split = found->strWorldId == "koukusaydon.g1.world.30";
		resource.strAnchorKind = "WORLD";
		resource.iDurationMs = split ? 8500u : 11500u;
		resource.iEmissionCount = split ? 15u : 63u;
		editorHost.Set_WorldSequenceResources({resource}, "admitted Circus group CPU fixture");

		const auto callsBefore = placementCalls;
		const auto rowsBefore = EditorPattern(editor, patternId).WorldOccurrences.size();
		string firstId, secondId;

		RequireEditorStep(
			editor.Append_WorldBox(patternId, id, 1000u, resource.iDurationMs, firstId, status),
			status,
			"append admitted Circus World group");

		const auto first = EditorPattern(editor, patternId).WorldOccurrences.back();
		seed.Position[0] += 6.0;
		RequireEditorStep(
			editor.Append_WorldBox(patternId, id, 2000u, resource.iDurationMs, secondId, status),
			status,
			"append same Circus group with independent placement");

		const auto& rows = EditorPattern(editor, patternId).WorldOccurrences;

		Require(
			rows.size() == rowsBefore + 2u && firstId != secondId && first.strOccurrenceId == firstId &&
				rows.back().strOccurrenceId == secondId && first.strWorldId == id && rows.back().strWorldId == id &&
				first.Placement.has_value() && rows.back().Placement == seed &&
				first.Placement != rows.back().Placement && first.iStartMs == 1000u && rows.back().iStartMs == 2000u &&
				first.iDurationMs == resource.iDurationMs && rows.back().iDurationMs == resource.iDurationMs &&
				first.fPlaybackSpeed == 1.f && rows.back().fPlaybackSpeed == 1.f && placementCalls == callsBefore + 2u,
			"Circus group Append skipped placement or reused mutable occurrence state");
	}

	Require(
		characterCalls == 0u && placementCalls == 4u,
		"World Append captured the entrance instead of the target-aware placement");
	CKoukuSaydonWorkbenchTestAccess::SetCursor(editor, 12000u);
	RequireEditorStep(
		editor.Append_WorldResource("world.object.kouku.saydon.circus.shot", status, true),
		status,
		"append group through resource entry point");
	Require(placementCalls == 5u && characterCalls == 0u, "resource Append bypassed target-aware placement");

	const auto firstId = EditorPattern(editor, patternId).WorldOccurrences.back().strOccurrenceId;

	RequireEditorStep(
		editor.Place_WorldBoxNearCharacter(patternId, firstId, status),
		status,
		"explicit Place Near Character keeps its old coordinate policy");
	Require(
		characterCalls == 1u && placementCalls == 5u &&
			EditorPattern(editor, patternId).WorldOccurrences.back().Placement->Position == entrance.Position &&
			EditorPattern(editor, patternId).WorldOccurrences.back().Placement->RotationDegrees ==
				seed.RotationDegrees &&
			EditorPattern(editor, patternId).WorldOccurrences.back().Placement->Scale == seed.Scale,
		"explicit re-placement unexpectedly used target Gate fallback");

	const auto beforeFailure = editor.Get_Composition();
	const auto generation = editor.Get_DraftGeneration();
	editor.Set_WorldAppendPlacementResolver(
		[](const auto&, auto&, auto& error)
		{
			error = "target Gate is unavailable";
			return false;
		});
	string failedId = "preserved.world.output";

	Require(
		!editor.Append_WorldBox(patternId, "koukusaydon.g1.world.31", 0u, 1000u, failedId, status) &&
			failedId == "preserved.world.output" && editor.Get_Composition() == beforeFailure &&
			editor.Get_DraftGeneration() == generation,
		"failed target placement partially changed the document");
	CKoukuCompositionWorkbench sequenceEditorHost;
	auto& sequenceEditor = sequenceEditorHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::SEQUENCE);
	KOUKU_WORLD_SEQUENCE_RESOURCE sequenceResource;
	sequenceResource.strInstanceId = "sequence.fixture";
	sequenceResource.strAnchorKind = "WORLD";
	sequenceResource.bEnabled = true;
	sequenceResource.bSupportsPlacement = true;
	sequenceEditorHost.Set_WorldSequenceResources({sequenceResource}, "Sequence placement fixture");
	sequenceEditorHost.Set_WorldPlacementResolver(
		[&](auto& placement, auto&)
		{
			placement = entrance;
			return true;
		});
	sequenceEditor.Set_WorldAppendPlacementResolver(
		[](const auto&, auto&, auto&)
		{
			throw runtime_error("Sequence used a Boss Pattern placement resolver");
			return false;
		});
	optional<KOUKU_SAYDON_WORLD_PLACEMENT> sequencePlacement;

	RequireEditorStep(
		CKoukuSaydonWorkbenchTestAccess::StageWorldPlacement(
			sequenceEditor,
			"sequence.fixture",
			emptyPattern,
			sequencePlacement,
			status),
		status,
		"preserve Sequence placement policy");
	Require(sequencePlacement == entrance, "Sequence placement changed to a Boss Gate");

	const auto placed = EditorPattern(editor, patternId);

	Require(
		placed.Stages == emptyPattern.Stages && placed.LogicOccurrences.empty() && placed.SummonOccurrences.empty() &&
			placed.PresentationOccurrences.empty() && placed.SceneProfileOccurrences.empty() &&
			placed.PatternOccurrences.empty(),
		"Circus World Append copied unrelated lanes or changed parent Stage timing");
	RequireEditorRoundtrip(editor);
	Require(
		EditorPattern(editor, patternId) == placed,
		"Circus World Save/Reopen lost placement, speed, time or stable identity");

	auto normalized = editor.Get_Composition();
	std::erase_if(
		normalized.Patterns,
		[&](const auto& row)
		{
			return row.strPatternId == patternId;
		});
	normalized.iRevision = baseline.iRevision;
	normalized.iNextPatternOrdinal = baseline.iNextPatternOrdinal;
	Require(normalized == baseline, "Circus World Append changed an original document item");

	const auto evidence = ReadText(sourcePath);
	editorHost.Set_WorldSequenceResources({}, {});
	editorHost.Set_WorldPlacementResolver({});
	Require(WriteText(sourcePath, originalBytes), "restore Circus World Append scratch source");
	PreserveOptionalEditorEvidence(L"LOSTARK_KOUKU_CIRCUS_APPEND_EVIDENCE_PATH", evidence);
	cout
		<< "Kouku Circus World Append: admitted group metadata, independent resolver placements, exact windows, Save-Reopen and full original preservation PASS\n";
}

// 시퀀서·Map·독립 창이 표시하는 순간의 소유자를 한 번만 호출해야 한다. ImGui 창 없이 세션 계약을 검사한다.
static void VerifyBoxDetailRouting()
{
	using namespace Client;
	// 상세 편집기가 받은 선택과 호스트, 호출 횟수를 기록한다. 화면 명령이 기대한 호스트에 한 번 전달됐는지 시험한다.
	struct DETAIL_SESSION final : ICompositionWorkbenchSession, ISequencerDocument
	{
		ISequencerDocument& Get_EditCommands() noexcept override
		{
			return *this;
		}
		void Begin_WorkbenchFrame() override
		{
		}
		void End_WorkbenchFrame() override
		{
		}
		void Render_ContentPane(COMPOSITION_WORKBENCH_PANE) override
		{
			++otherCalls;
		}
		void Render_SelectedBoxDetail(BOX_DETAIL_HOST host) override
		{
			++detailCalls;
			rendered = selection;
			lastHost = host;
		}
		int detailCalls = 0, otherCalls = 0;
		string selection, rendered;
		BOX_DETAIL_HOST lastHost = BOX_DETAIL_HOST::STANDALONE;
	};
	DETAIL_SESSION pattern, movie;
	pattern.selection = "pattern.collider";
	movie.selection = "movie.actor";
	ICompositionWorkbenchSession& embedded = pattern;
	embedded.Render_WorkbenchPane(COMPOSITION_WORKBENCH_PANE::RESOURCES);
	embedded.Render_WorkbenchPane(COMPOSITION_WORKBENCH_PANE::DETAILS);
	Require(
		pattern.detailCalls == 1 && pattern.otherCalls == 1 && pattern.rendered == pattern.selection &&
			pattern.lastHost == BOX_DETAIL_HOST::WORKBENCH,
		"embedded detail was skipped, repeated or sent to the generic pane");
	CBoxDetail::Render(movie);
	Require(
		movie.detailCalls == 1 && movie.otherCalls == 0 && movie.rendered == "movie.actor" && pattern.detailCalls == 1,
		"switching the active session rendered a different document");
	pattern.selection = "pattern.logic";
	CBoxDetail::Render(pattern, BOX_DETAIL_HOST::STANDALONE);
	Require(
		pattern.lastHost == BOX_DETAIL_HOST::STANDALONE && pattern.rendered == "pattern.logic" &&
			pattern.detailCalls == 2 && movie.detailCalls == 1,
		"standalone detail retained an obsolete owner or selection");
}

static bool Is_LoadedPattern(const Client::KOUKU_SAYDON_COMPOSITION_PATTERN& item)
{
	return item.strLoadError.empty();
}

// 공용 목록 갱신은 두 문서의 모델 후보만 바꾼다. 실패 시 마지막 성공 목록과 문서별 Undo는 살아 있어야 한다.
static void VerifySharedAnimationResourceCatalog()
{
	using namespace Client;
	CKoukuCompositionWorkbench host;
	auto& pattern = host.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);
	auto& sequence = host.Open_Document(KOUKU_COMPOSITION_WORKSPACE::SEQUENCE);
	string status;

	RequireEditorStep(pattern.Reload(status), status, "load Pattern for common Resources");
	RequireEditorStep(sequence.Reload(status), status, "load Sequence for common Resources");

	const auto edit = [&](CKoukuCompositionEditor& editor, const char* name)
	{
		const auto& rows = editor.Get_Composition().Patterns;
		const auto row = std::find_if(rows.begin(), rows.end(), Is_LoadedPattern);

		Require(row != rows.end(), "catalog fixture needs an editable timeline");

		const auto id = row->strPatternId;

		RequireEditorStep(editor.Rename_Pattern(id, name, status), status, "prepare independent document history");
	};
	const auto originalPattern = pattern.Get_Composition();
	const auto originalSequence = sequence.Get_Composition();

	edit(pattern, "Catalog contract Pattern");
	edit(sequence, "Catalog contract Sequence");

	const auto editedPattern = pattern.Get_Composition();
	const auto editedSequence = sequence.Get_Composition();
	const auto patternGeneration = pattern.Get_DraftGeneration();
	const auto sequenceGeneration = sequence.Get_DraftGeneration();
	const auto& resources = host.Resources();
	COMPOSITION_ANIMATION_RESOURCE clip;
	clip.strRuntimeClip = "catalog_first";
	COMPOSITION_ANIMATION_SEQUENCE_RESOURCE set;
	set.strStableId = "catalog.sequence.first";
	host.Set_AnimationResources({clip}, "clips ready", {set}, "sequences ready", true);

	const auto check = [&](const char* clipId, const char* sequenceId)
	{
		Require(
			resources.ModelClips.size() == 1 && resources.ModelClips.front().strRuntimeClip == clipId &&
				resources.AnimationSequences.size() == 1 &&
				resources.AnimationSequences.front().strStableId == sequenceId,
			"common animation inventory differs from the last successful refresh");
	};

	check("catalog_first", "catalog.sequence.first");
	host.Set_AnimationResources({}, "clip scan failed", {}, "sequence scan failed", false);
	check("catalog_first", "catalog.sequence.first");
	clip.strRuntimeClip = "catalog_second";
	set.strStableId = "catalog.sequence.second";
	host.Set_AnimationResources({clip}, "clips ready", {set}, "sequences ready", true);
	check("catalog_second", "catalog.sequence.second");
	host.Set_AnimationResources({}, "clips unchanged", {}, "empty sequence scan succeeded", true);
	Require(
		resources.ModelClips.size() == 1 && resources.ModelClips.front().strRuntimeClip == "catalog_second" &&
			resources.AnimationSequences.empty(),
		"successful empty Sequence catalog was not adopted");
	KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE sound;
	sound.eKind = KOUKU_SAYDON_PRESENTATION_KIND::SOUND;
	sound.strResourceId = "sound.catalog.contract.first";
	sound.strSoundEvent = "catalog.contract.event";
	sound.strDisplayName = "Catalog contract sound";

	const auto hasSound = [&](const string& id)
	{
		return std::any_of(
			resources.Presentation.begin(),
			resources.Presentation.end(),
			[&](const auto& row)
			{
				return row.eKind == KOUKU_SAYDON_PRESENTATION_KIND::SOUND && row.strResourceId == id;
			});
	};
	const auto hasProfile = [&](const string& id)
	{
		return std::find(resources.RenderingProfileIds.begin(), resources.RenderingProfileIds.end(), id) !=
			   resources.RenderingProfileIds.end();
	};
	CEffectAuthoringResourceTree::RESOURCE effect;
	effect.strAssetId = "catalog.contract.effect";
	effect.strDisplayName = "Catalog contract Effect";

	const SCOPED_CATALOG_EFFECT fixtureEffect(effect);
	host.Set_PresentationResources({sound}, "sound ready", {"profile.contract.first"});
	Require(
		hasSound(sound.strResourceId) && hasProfile("profile.contract.first"),
		"shared Presentation inventory was not installed");
	sound.strResourceId = "sound.catalog.contract.second";
	host.Set_PresentationResources({sound}, "sound refreshed", {"profile.contract.second"});
	Require(
		hasSound(sound.strResourceId) && !hasSound("sound.catalog.contract.first") &&
			hasProfile("profile.contract.second") && !hasProfile("profile.contract.first"),
		"Presentation refresh retained obsolete sound or profile IDs");
	Require(
		pattern.Get_DraftGeneration() == patternGeneration && sequence.Get_DraftGeneration() == sequenceGeneration &&
			pattern.Get_Composition() == editedPattern && sequence.Get_Composition() == editedSequence,
		"catalog refresh modified a document");
	RequireEditorStep(pattern.Undo_Edit(status), status, "undo Pattern after catalog refresh");
	Require(
		pattern.Get_Composition() == originalPattern && sequence.Get_Composition() == editedSequence,
		"refresh lost Pattern history or consumed Sequence history");
	RequireEditorStep(sequence.Undo_Edit(status), status, "undo Sequence after catalog refresh");
	Require(sequence.Get_Composition() == originalSequence, "refresh lost Sequence history");
}

// 105번 나팔 공격에서 한 Collider의 입력이 연결된 여섯 박스와 Logic 구간에 미치는 범위를 검사한다.
// 이 함수의 경로는 호출자가 복사한 임시 Data 아래에 있다. 원래 시간과 공유 참조도 별도로 확인한다.
static void VerifyKoukuColliderDetail(const filesystem::path& scratchPath)
{
	using namespace Client;
	const auto sourceBytes = ReadText(scratchPath);
	CKoukuCompositionWorkbench host;
	auto& editor = host.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);
	string status;

	RequireEditorStep(editor.Reload(status), status, "load 105 Box Detail");

	const string patternId = "KOUKUSAYDON_G1_PATTERN_105";
	const string boxId = patternId + ".presentation.21";
	const string logicId = patternId + ".logic.1";

	RequireEditorStep(
		editor.Select_PresentationBoxById(patternId, boxId, status),
		status,
		"select authored trumpet Collider");

	const auto before = editor.Get_Composition();
	const auto bind = [&]() -> auto&
	{
		return CKoukuSaydonWorkbenchTestAccess::BindColliderDetail(editor, EditorPattern(editor, patternId), boxId);
	};
	const auto checkClock = [&](const uint32_t startMs, const uint32_t durationMs)
	{
		const auto& pattern = EditorPattern(editor, patternId);
		const auto window = ranges::find(
			pattern.LogicOccurrences,
			logicId,
			&Client::KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE::strOccurrenceId);

		Require(
			window != pattern.LogicOccurrences.end() && window->iStartMs == startMs &&
				window->iDurationMs == durationMs,
			"the connected Logic window lost its stable ID or clock");
		size_t count = 0;

		for (const auto& box : pattern.PresentationOccurrences)
		{
			if (box.Anchor.strLogicOccurrenceId != logicId)
			{
				continue;
			}

			++count;
			Require(box.iStartMs == startMs && box.iDurationMs == durationMs, "shared Collider clock diverged");
		}

		Require(count == 6, "105 should keep all six trumpet Colliders connected");
	};

	checkClock(3600, 34);
	bind().iStartMs = 3700;
	CKoukuSaydonWorkbenchTestAccess::TypeColliderDamage(editor, 17);

	auto sound = EditorPattern(editor, patternId).PresentationOccurrences.front();

	Require(sound.strOccurrenceId == patternId + ".presentation.1", "missing unrelated Sound box");
	sound.Sound.fVolume = 0.5;
	RequireEditorStep(
		editor.Set_PresentationBox(patternId, sound, status),
		status,
		"edit unrelated Sound while typing");
	Require(
		bind().iStartMs == 3700 && CKoukuSaydonWorkbenchTestAccess::ColliderDamage(editor) == 17,
		"the next frame lost pending time or damage after an unrelated box changed");
	RequireEditorStep(editor.Undo_Edit(status), status, "undo unrelated Sound edit");
	Require(
		bind().iStartMs == 3600 && CKoukuSaydonWorkbenchTestAccess::ColliderDamage(editor) == 10,
		"Undo rebound stale Collider inputs");
	bind().iStartMs = 3700;
	CKoukuSaydonWorkbenchTestAccess::TypeColliderDamage(editor, 17);
	RequireEditorStep(
		editor.Set_LogicBoxWindow(patternId, logicId, 3610, 40, status),
		status,
		"change connected window outside Detail");
	Require(
		bind().iStartMs == 3610 && CKoukuSaydonWorkbenchTestAccess::ColliderDamage(editor) == 10,
		"the next frame promoted old inputs after the selected row changed");
	RequireEditorStep(editor.Undo_Edit(status), status, "undo connected window change");
	bind();
	CKoukuSaydonWorkbenchTestAccess::TypeColliderDamage(editor, 17);

	const auto& definitions = editor.Get_Composition().Logics;
	const auto damage = ranges::find(
		definitions,
		"koukusaydon.g1.logic.98",
		&Client::KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION::strLogicId);

	Require(damage != definitions.end(), "missing authored source damage");

	auto newDamage = *damage;
	newDamage.Outcome.iPercent = 12;
	RequireEditorStep(
		editor.Set_LogicDefinitionValues(newDamage.strLogicId, newDamage, status),
		status,
		"edit linked result in Resources");
	bind();
	Require(
		CKoukuSaydonWorkbenchTestAccess::ColliderDamage(editor) == 12,
		"the next frame promoted old damage after the linked result changed");
	RequireEditorStep(editor.Undo_Edit(status), status, "undo linked result change");
	bind().iStartMs = 3700;
	CKoukuSaydonWorkbenchTestAccess::TypeColliderDamage(editor, 17);
	RequireEditorStep(editor.Reload(status), status, "reload same stable Collider");
	Require(
		bind().iStartMs == 3600 && CKoukuSaydonWorkbenchTestAccess::ColliderDamage(editor) == 10,
		"Reload rebound stale Collider inputs");
	auto& input = bind();

	Require(input.strResourceId == "koukusaydon.collider.gate2.trumpet.421971302", "unexpected authored Collider");
	input.iStartMs = 3634;
	input.iDurationMs = 68;
	Require(editor.Get_Composition() == before && !editor.Is_Dirty(), "typing in Box Detail mutated the draft");
	RequireEditorStep(
		editor.Select_PresentationBoxById(patternId, patternId + ".presentation.22", status),
		status,
		"select another connected Collider");
	Require(
		!CKoukuSaydonWorkbenchTestAccess::ApplyColliderDetail(editor, status) && editor.Get_Composition() == before,
		"stale selection applied a change to another Collider");

	RequireEditorStep(
		editor.Select_PresentationBoxById(patternId, boxId, status),
		status,
		"reselect original Collider");
	auto& rebound = bind();
	rebound.iStartMs = 3634;
	rebound.iDurationMs = 68;

	const double scaleX = rebound.Transform.Scale[0];
	rebound.Transform.Scale[0] = -1;
	Require(
		!CKoukuSaydonWorkbenchTestAccess::ApplyColliderDetail(editor, status) && editor.Get_Composition() == before &&
			rebound.Transform.Scale[0] == -1,
		"invalid Apply changed the old draft or lost input");
	rebound.Transform.Scale[0] = scaleX;
	RequireEditorStep(
		CKoukuSaydonWorkbenchTestAccess::ApplyColliderDetail(editor, status),
		status,
		"apply typed 105 Collider time");
	checkClock(3634, 68);

	const auto applied = editor.Get_Composition();

	Require(editor.Is_Dirty() && ReadText(scratchPath) == sourceBytes, "Apply crossed the Save boundary");
	RequireEditorStep(editor.Undo_Edit(status), status, "undo one detail Apply");
	Require(editor.Get_Composition() == before, "one Undo failed to restore every linked row and definition");
	RequireEditorStep(editor.Redo_Edit(status), status, "redo one detail Apply");
	Require(editor.Get_Composition() == applied, "one Redo failed to restore the applied document");

	const bool nextDebug = !bind().bDebugRender;

	RequireEditorStep(
		editor.Set_PresentationBoxDebugRender(patternId, boxId, nextDebug, status),
		status,
		"change the draft generation after binding");

	const auto changed = editor.Get_Composition();

	Require(
		!CKoukuSaydonWorkbenchTestAccess::ApplyColliderDetail(editor, status) && editor.Get_Composition() == changed,
		"old input was accepted after a document replacement");
	RequireEditorStep(editor.Undo_Edit(status), status, "restore the applied state before saving");
	RequireEditorRoundtrip(editor);
	checkClock(3634, 68);
	Require(WriteText(scratchPath, sourceBytes), "restore Box Detail scratch fixture for remaining contracts");
}

enum class KOUKU_EDITOR_TEST_SCOPE
{
	ALL,
	APPEND_RESOURCES,
	COLLIDER_DETAIL
};

// 대표 호출 위치 · Run_KoukuAppendResourcesContractTests
// 검사 조건 중 withIdle.Stages.size() == 3u가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyKoukuEditorRoundtrip(const KOUKU_EDITOR_TEST_SCOPE scope = KOUKU_EDITOR_TEST_SCOPE::ALL)
{
	const auto sourceRoot = Client::CProjectDataRoot::Get();

	const auto scratchRoot =
		filesystem::temp_directory_path() /
		("LostArkKoukuCompositionEditor-" + to_string(GetCurrentProcessId()) + "-" + to_string(GetTickCount64()));
	const auto dataRoot = scratchRoot / "Data";
	const auto relativeSource = filesystem::path("KoukuSaydon/KoukuSaydonComposition.json");
	const auto sourcePath = dataRoot / relativeSource;

	Require(CopyFixture(sourceRoot / relativeSource, sourcePath), "could not copy real Kouku composition source");

	const auto relativeSequence = filesystem::path("Compositions/Sequences/KoukuSaydonSequenceComposition.json");
	const auto sequencePath = dataRoot / relativeSequence;

	Require(
		CopyFixture(sourceRoot / relativeSequence, sequencePath),
		"could not copy independent Sequence composition seed");

	for (const char* profile : {"MN_RPCT_05", "MN_RPCT_06", "MN_RPCT_07", "MN_RPCZ_00"})
	{
		const auto relative =
			filesystem::path("Animation/Reference/KoukuSaydon") / (string(profile) + ".actionreference.json");

		Require(CopyFixture(sourceRoot / relative, dataRoot / relative), "could not copy real Kouku Action reference");
	}

	SCOPED_ENVIRONMENT_VARIABLE environment(L"LOSTARK_PROJECT_DATA_ROOT");

	Require(environment.Set(dataRoot), "could not select the scratch Data root");
	cout << "Kouku editor fixture: " << sourcePath.string() << '\n';

	// 판단 1. 전용 CLI도 같은 여섯 입력의 임시 Data 사본을 사용한다. 기존 전체 회귀는 아래 호출을 그대로 실행한다.
	if (scope == KOUKU_EDITOR_TEST_SCOPE::COLLIDER_DETAIL)
	{
		SCOPED_TEST_DIRECTORY cleanup(scratchRoot);

		VerifySharedAnimationResourceCatalog();
		VerifyKoukuColliderDetail(sourcePath);
		return;
	}

	if (scope == KOUKU_EDITOR_TEST_SCOPE::APPEND_RESOURCES)
	{
		VerifyKoukuCardRainDurationAppend(sourcePath);
		VerifyKoukuCircusWorldAppend(sourcePath);
		return;
	}

	VerifySharedAnimationResourceCatalog();
	VerifyKoukuColliderDetail(sourcePath);
	VerifyKoukuRealGazeSummonDocument(sourcePath);
	VerifyKoukuMechanicReuseOnNewPatterns(sourcePath);
	VerifyKoukuManualLogicAuthoring(sourcePath);
	VerifyKoukuDiceDurationAuthoring(sourcePath);
	VerifyKoukuCardRainDurationAppend(sourcePath);
	VerifyKoukuCircusWorldAppend(sourcePath);
	VerifyKoukuJokerManualBinding(sourcePath);
	VerifyKoukuHulaStoredSummon(sourcePath);
	VerifyKoukuPatternChildFolding(sourcePath);
	VerifyKoukuWorldEffectColliderFrame(sourcePath);
	VerifyKoukuSequenceDocumentIsolation(sourcePath, sequencePath);
	VerifyLegacyEditorMigration(sourcePath);
	VerifyKoukuGateBundleStorage(sourcePath);
	VerifyKoukuPresentationDocument(sourcePath);
	VerifyKoukuBoneColliderPreview(sourcePath);
	VerifyKoukuRootVerticalScale(sourcePath);
	Client::CKoukuCompositionWorkbench workbenchHost;
	auto& workbench = workbenchHost.Open_Document(Client::KOUKU_COMPOSITION_WORKSPACE::PATTERN);
	string status;

	RequireEditorStep(workbench.Reload(status), status, "load real source");
	RequireEditorStep(workbench.Select_ActorProfile("MN_RPCT_05", status), status, "select Saydon Pattern category");
	string patternId;

	RequireEditorStep(
		workbench.Create_Pattern("Native editor roundtrip", "NORMAL", patternId, status),
		status,
		"create DRAFT Pattern");
	RequireEditorStep(
		workbench.Append_ActionAsStages(patternId, "MN_RPCT_05", 4219811u, status),
		status,
		"append Saydon Action 4219811 as Stages");

	const auto firstAppend = EditorPattern(workbench, patternId);

	Require(
		firstAppend.strActorProfileId == "MN_RPCT_05" && firstAppend.Stages.size() == 1u &&
			firstAppend.Stages[0].AnimationOccurrences.size() == 1u && firstAppend.Stages[0].iDurationMs == 4333u &&
			firstAppend.Stages[0].AnimationOccurrences[0].strProfileId == "MN_RPCT_05" &&
			firstAppend.Stages[0].AnimationOccurrences[0].strRuntimeClip == "rpct00_att_battle_12_06",
		"Saydon Action did not preserve its one 4333ms source Stage");

	const string firstStageId = firstAppend.Stages[0].strStageId;

	RequireEditorStep(
		workbench.Append_ActionToStage(patternId, firstStageId, "MN_RPCT_05", 4219811u, status),
		status,
		"append Action into selected Stage");

	const auto& combined = EditorPattern(workbench, patternId).Stages[0];

	Require(
		combined.AnimationOccurrences.size() == 2u && combined.AnimationOccurrences[1].iStartOffsetMs == 4333u &&
			combined.iDurationMs == 8666u,
		"Append Action to Stage did not preserve ordered source windows");

	RequireEditorStep(
		workbench.Append_ActionAsStages(patternId, "MN_RPCT_05", 0u, status),
		status,
		"append real Action ID zero");

	const auto withIdle = EditorPattern(workbench, patternId);

	Require(withIdle.Stages.size() == 3u, "Action ID zero did not append exactly its two populated Stages");

	for (size_t index = 1u; index < 3u; ++index)
	{
		const auto& row = withIdle.Stages[index].AnimationOccurrences.at(0u);

		Require(
			row.iSourceActionId == 0u && row.strProfileId == "MN_RPCT_05" &&
				row.strSourceStageId == (index == 1u ? "stage-003" : "stage-006") &&
				row.strSourceSlotId == "animation-000" && row.iPlayMs == 3000u && !row.strReferenceRevision.empty(),
			"Action zero was replaced by RAW identity or lost its source Stage");
	}

	RequireEditorRoundtrip(workbench);

	RequireEditorStep(
		workbench.Append_ActionAsStages(patternId, "MN_RPCT_07", 4219905u, status),
		status,
		"append Saydon profile 07 physical-model alias");

	const auto saydon = EditorPattern(workbench, patternId);

	Require(
		saydon.strActorProfileId == "MN_RPCT_05" && saydon.Stages.size() == 5u &&
			saydon.Stages[3].AnimationOccurrences[0].strProfileId == "MN_RPCT_07",
		"Saydon alias did not preserve source profile 07 and physical owner 05");
	RequireEditorRoundtrip(workbench);

	const auto beforeCrossModel = workbench.Get_Composition();
	const string savedBeforeCrossModel = ReadText(sourcePath);

	Require(
		!workbench.Append_ActionAsStages(patternId, "MN_RPCZ_00", 4219714u, status),
		"Kouku Action appended to a Saydon-owned Pattern");
	Require(
		workbench.Get_Composition() == beforeCrossModel && !workbench.Is_Dirty() &&
			ReadText(sourcePath) == savedBeforeCrossModel,
		"cross-model rejection changed draft, owner or saved source");

	RequireEditorStep(
		workbench.Set_PatternAuthoringStatus(patternId, "PRODUCT", status),
		status,
		"admit the supported Saydon arena body as PRODUCT");
	RequireEditorRoundtrip(workbench);
	RequireEditorStep(
		workbench.Set_PatternAuthoringStatus(patternId, "DRAFT", status),
		status,
		"return the native editor fixture to DRAFT");
	RequireEditorRoundtrip(workbench);

	RequireEditorStep(workbench.Select_ActorProfile("MN_RPCZ_00", status), status, "select Kouku Pattern category");
	string koukuPatternId;

	RequireEditorStep(
		workbench.Create_Pattern("Separate Kouku pattern", "NORMAL", koukuPatternId, status),
		status,
		"create separate Kouku-owned Pattern");
	RequireEditorStep(
		workbench.Append_ActionAsStages(koukuPatternId, "MN_RPCZ_00", 4219714u, status),
		status,
		"append Kouku six-Stage Pizza");
	Require(
		EditorPattern(workbench, koukuPatternId).strActorProfileId == "MN_RPCZ_00" &&
			EditorPattern(workbench, koukuPatternId).Stages.size() == 6u,
		"separate Kouku Pattern lost its owner or source Stages");
	RequireEditorRoundtrip(workbench);

	const auto koukuBeforeDelete = EditorPattern(workbench, koukuPatternId);
	workbench.Select_WorkbenchBoss(Client::COMPOSITION_WORKBENCH_BOSS::KOUKU_SAYDON_GATE2);
	RequireEditorStep(
		workbench.Select_ActorProfile("MN_RPCT_06", status),
		status,
		"select Gate 2 Large Saydon Model View");

	const auto beforeAutoCreate = workbench.Get_Composition();

	Require(
		!workbench.Append_ActionAsStages("", "MN_RPCT_06", 999999999u, status),
		"unknown Action created an automatic Pattern");
	Require(
		workbench.Get_Composition() == beforeAutoCreate && !workbench.Is_Dirty(),
		"failed automatic Append consumed an ordinal or mutated the draft");
	Require(
		!workbench.Append_ActionAsStages("", "MN_RPCT_06", 4221801u, status),
		"Append without explicit Pattern selection created an automatic timeline");
	Require(
		workbench.Get_Composition() == beforeAutoCreate && !workbench.Is_Dirty(),
		"rejected Append changed draft or counters");
	string largePatternId;

	RequireEditorStep(
		workbench.Create_Pattern("Separate Gate 2 Large Saydon", "NORMAL", largePatternId, status),
		status,
		"explicitly create Large Saydon Pattern");
	RequireEditorStep(
		workbench.Append_ActionAsStages(largePatternId, "MN_RPCT_06", 4221801u, status),
		status,
		"append Large Saydon Action to the explicit Pattern");
	Require(
		!largePatternId.empty() && EditorPattern(workbench, largePatternId).strActorProfileId == "MN_RPCT_06" &&
			EditorPattern(workbench, largePatternId).Stages.size() == 6u &&
			workbench.Get_Composition().Patterns.size() == beforeAutoCreate.Patterns.size() + 1u &&
			workbench.Get_Composition().iNextPatternOrdinal == beforeAutoCreate.iNextPatternOrdinal + 1u,
		"explicit Create and Append did not preserve one owned Pattern");
	RequireEditorRoundtrip(workbench);

	const auto largeBeforeDelete = EditorPattern(workbench, largePatternId);
	workbench.Select_WorkbenchBoss(Client::COMPOSITION_WORKBENCH_BOSS::KOUKU_SAYDON);
	RequireEditorStep(workbench.Select_ActorProfile("MN_RPCT_05", status), status, "return to Saydon Pattern category");
	string longPatternId;

	RequireEditorStep(
		workbench.Create_Pattern("Real 249 Stage Saydon Action", "NORMAL", longPatternId, status),
		status,
		"create long reference-action Pattern");
	RequireEditorStep(
		workbench.Append_ActionAsStages(longPatternId, "MN_RPCT_05", 4219880u, status),
		status,
		"append real 249-Stage Saydon Action");

	const auto longPattern = EditorPattern(workbench, longPatternId);
	uint32_t longDurationMs = 0u;

	for (const auto& stage : longPattern.Stages)
	{
		longDurationMs += stage.iDurationMs;
		Require(
			stage.AnimationOccurrences.size() == 1u && stage.AnimationOccurrences[0].iSourceActionId == 4219880u,
			"long Action append dropped or duplicated a source slot");
	}

	Require(
		longPattern.Stages.size() == 249u && longDurationMs == 273134u,
		"long Action was truncated to the old 64-Stage Product capacity");
	RequireEditorRoundtrip(workbench);

	const auto longBeforeDelete = EditorPattern(workbench, longPatternId);

	RequireEditorStep(
		workbench.Select_PatternById(patternId, status),
		status,
		"select Saydon Pattern for batch deletion");

	const auto beforeDelete = EditorPattern(workbench, patternId);
	const string removedStage = beforeDelete.Stages[0].strStageId;
	const string overlappingBox = beforeDelete.Stages[0].AnimationOccurrences[0].strOccurrenceId;
	const string removedBox = beforeDelete.Stages[1].AnimationOccurrences[0].strOccurrenceId;

	RequireEditorStep(
		workbench.Delete_TimelineSelection(patternId, {removedStage}, {overlappingBox, removedBox}, status),
		status,
		"delete selected Stage and a box in another Stage");

	auto expected = beforeDelete;
	expected.Stages.erase(expected.Stages.begin());
	expected.Stages[0].AnimationOccurrences.clear();
	Require(
		EditorPattern(workbench, patternId) == expected &&
			EditorPattern(workbench, koukuPatternId) == koukuBeforeDelete &&
			EditorPattern(workbench, largePatternId) == largeBeforeDelete &&
			EditorPattern(workbench, longPatternId) == longBeforeDelete,
		"batch delete changed unselected Stages, counters, timing or the other model");
	RequireEditorRoundtrip(workbench);

	VerifyKoukuTimelineControls(workbench, sourcePath);
	VerifyKoukuLogicControls(workbench, sourcePath);
	VerifyKoukuObjectPlacement(workbenchHost, workbench, sourcePath);

	const auto beforeInvalid = workbench.Get_Composition();

	Require(
		!workbench.Append_ActionAsStages(patternId, "MN_RPCT_05", 999999999u, status),
		"unknown Action was accepted");
	Require(
		!workbench.Delete_TimelineSelection("MISSING_PATTERN", {removedStage}, {}, status),
		"missing Pattern accepted batch delete");
	Require(
		workbench.Get_Composition() == beforeInvalid && !workbench.Is_Dirty(),
		"rejected edit changed the admitted draft");

	RequireEditorStep(
		workbench.Rename_Pattern(patternId, "Unsaved local edit", status),
		status,
		"stage edit before stale Save");

	const auto pending = workbench.Get_Composition();
	const string externalBytes = ReadText(sourcePath) + "\n";

	Require(WriteText(sourcePath, externalBytes), "could not stage concurrent source edit");
	Require(!workbench.Save(status), "stale Save overwrote external source edit");
	Require(
		ReadText(sourcePath) == externalBytes && workbench.Get_Composition() == pending && workbench.Is_Dirty(),
		"stale Save failed to preserve external bytes and unsaved local draft");
}
NS_END

// 실제 빙고 필드 표를 사용한다. 데이터 저장 순서ㆍ경계값과 잘못된 입력 뒤의 draft 보존을 함께 검사한다.
// 호출 위치 · Run_KoukuSequenceDocumentContractTests
// 검사 조건 중 CDataFieldReader::Read_OptionalUnsigned(value, BINGO_FIELDS, bingo) && bingo == defaults가 참인지 확인해 이 경로의 회귀를 검출한다.
static void Verify_KoukuBingoFields()
{
	using namespace Client;
	using namespace Client::KoukuCompositionCodec;
	KOUKU_LOGIC_BINGO bingo;
	string error;
	DATA_JSON_VALUE value;

	Require(
		CDataJson::Parse(R"({"kind":"bingo"})", value, error) &&
			CDataFieldReader::Has_Properties(value, {"kind"}, {}, BINGO_FIELD_KEYS),
		"required Bingo owner property was rejected");

	const auto defaults = bingo;

	Require(
		CDataFieldReader::Read_OptionalUnsigned(value, BINGO_FIELDS, bingo) && bingo == defaults,
		"missing optional Bingo properties replaced defaults");
	Require(
		!CDataFieldReader::Has_Properties(value, {"absent"}, {}, BINGO_FIELD_KEYS) &&
			!CDataFieldReader::Has_Properties(value, {}, {}, BINGO_FIELD_KEYS),
		"missing required or unknown Bingo key was accepted");

	for (const auto& field : BINGO_FIELDS)
	{
		// 판단 1. 빙고 숫자 필드의 0과 개별 최댓값을 모두 문서에 써 본다. 필드마다 다른 경계가 저장·로드에서 같은 값으로 돌아오는지 본다.
		for (const auto input : {0u, field.Maximum})
		{
			const auto text = "{\"" + string(field.Key) + "\":" + to_string(input) + "}";

			Require(
				CDataJson::Parse(text, value, error) &&
					CDataFieldReader::Has_Properties(value, {}, {}, BINGO_FIELD_KEYS) &&
					CDataFieldReader::Read_OptionalUnsigned(value, BINGO_FIELDS, bingo) && bingo.*field.Member == input,
				"Bingo integer boundary failed");
		}
	}

	const auto saved = bingo;

	for (const auto* token : {"-1", "26", "1.0", "1e0", "0.5", "null", "true", "\"1\""})
	{
		const auto text = string(R"({"bingoFirstBombDelayMs":3,"bingoInitialMarkedCells":)") + token + "}";

		Require(
			CDataJson::Parse(text, value, error) &&
				!CDataFieldReader::Read_OptionalUnsigned(value, BINGO_FIELDS, bingo) && bingo == saved,
			"invalid late Bingo field was accepted or changed the previous draft");
	}

	Require(
		CDataJson::Parse("[]", value, error) && !CDataFieldReader::Read_OptionalUnsigned(value, BINGO_FIELDS, bingo) &&
			bingo == saved,
		"non-object Bingo fields were accepted");
	ostringstream output;
	output << R"({"kind":"bingo")";
	CDataFieldReader::Write_UnsignedFields(output, BINGO_FIELDS, bingo, "  ");
	output << '}';
	KOUKU_LOGIC_BINGO restored;

	Require(
		CDataJson::Parse(output.str(), value, error) &&
			CDataFieldReader::Has_Properties(value, {"kind"}, {}, BINGO_FIELD_KEYS) &&
			CDataFieldReader::Read_OptionalUnsigned(value, BINGO_FIELDS, restored) && restored == saved,
		"Bingo field writer and reader disagree");
}

// 같은 키로 허용 여부, 입력 경계, writer 순서를 판정한다. 오타나 정수의 부동소수 토큰을 허용하면
// 저장본을 다시 열 때 다른 값을 채우게 되므로 실제 저작 reader와 writer로 검사한다.
// 호출 위치 · Run_KoukuSequenceDocumentContractTests
// 쿠크 로직의 필드 묶음을 JSON으로 왕복해 복원한 값이 입력과 일치하는지 확인한다.
static void Verify_KoukuLogicFieldGroups()
{
	using namespace Client;
	using namespace Client::KoukuCompositionCodec;
	DATA_JSON_VALUE value;
	string error;
	KOUKU_LOGIC_PUSH push;
	KOUKU_LOGIC_BOMB bomb;
	KOUKU_LOGIC_AIRBORNE airborne;
	KOUKU_LOGIC_RANDOM_VOLLEY volley;

	Require(
		CDataJson::Parse(R"({"pushRangeM":100,"pushMs":600000,"forcePush":true})", value, error) &&
			CDataFieldReader::Has_Properties(value, {}, {}, LOGIC_FIELD_KEYS) &&
			CDataFieldReader::Read_StagedFields(value, push, PushFields::Fields) && push.fPushRangeM == 100. &&
			push.iPushMs == 600000u && push.bForcePush && push.strPushDirection == "AWAY_FROM_BOSS",
		"Push limits or omitted direction changed");
	Require(
		CDataJson::Parse(R"({"pushMs":1.0})", value, error) &&
			!CDataFieldReader::Read_StagedFields(value, push, PushFields::Fields),
		"Push accepted floating-point milliseconds");
	Require(
		CDataJson::Parse(R"({"bombSectorRadiusM":1001})", value, error) &&
			!CDataFieldReader::Read_StagedFields(value, bomb, BombFields::Fields),
		"Bomb radius exceeded the upper bound");
	Require(
		CDataJson::Parse(R"({"airborneHeightM":-1})", value, error) &&
			!CDataFieldReader::Read_StagedFields(value, airborne, AirborneFields::Fields),
		"Airborne accepted negative height");
	Require(
		CDataJson::Parse(R"({"randomVollyHits":[]})", value, error) &&
			!CDataFieldReader::Has_Properties(value, {}, {}, LOGIC_FIELD_KEYS),
		"RandomVolley allowed a misspelled key");
	Require(
		CDataJson::Parse(
			R"({"randomScaleMin":0.01,"randomAnchorKind":"x\"y","randomVolleyHits":[],"randomVolleyOccurrenceSets":[]})",
			value,
			error) &&
			CDataFieldReader::Has_Properties(value, {}, {}, LOGIC_FIELD_KEYS) &&
			CDataFieldReader::Read_StagedFields(value, volley, RandomVolleyFields::Fields),
		"RandomVolley rejected a registered array or legal lower scale");
	ostringstream output;
	output << R"({"kind":"volley")";
	CDataFieldReader::Write_Fields(output, volley, RandomVolleyFields::Fields, "  ");
	output << '}';
	KOUKU_LOGIC_RANDOM_VOLLEY restored;

	Require(
		CDataJson::Parse(output.str(), value, error) &&
			CDataFieldReader::Read_StagedFields(value, restored, RandomVolleyFields::Fields) && restored == volley,
		"RandomVolley lost scale or escaped text");
}

// 호출 위치 · Main.cpp의 main
// 검사 조건 중 environment.Set(dataRoot)가 참인지 확인해 이 경로의 회귀를 검출한다.
int Run_KoukuSequenceDocumentContractTests()
{
	try
	{
		Verify_KoukuBingoFields();
		Verify_KoukuLogicFieldGroups();

		const auto sourceRoot = Client::CProjectDataRoot::Get();

		const auto scratchRoot =
			filesystem::temp_directory_path() /
			("LostArkKoukuSequenceDocument-" + to_string(GetCurrentProcessId()) + "-" + to_string(GetTickCount64()));
		const auto dataRoot = scratchRoot / "Data";
		const auto relativeAction = filesystem::path("KoukuSaydon/KoukuSaydonComposition.json");
		const auto relativeSequence = filesystem::path("Compositions/Sequences/KoukuSaydonSequenceComposition.json");

		Require(
			CopyFixture(sourceRoot / relativeAction, dataRoot / relativeAction) &&
				CopyFixture(sourceRoot / relativeSequence, dataRoot / relativeSequence),
			"could not copy the real Action and Sequence authoring documents");
		SCOPED_ENVIRONMENT_VARIABLE environment(L"LOSTARK_PROJECT_DATA_ROOT");

		Require(environment.Set(dataRoot), "could not select the isolated Sequence test Data root");
		VerifySharedWorkbenchHistory();
		VerifyKoukuSequenceDocumentIsolation(dataRoot / relativeAction, dataRoot / relativeSequence);
		cout
			<< "KoukuSequenceDocumentContractTests: shared-workbench-history/real-seed/isolated-path/identity-rejection/atomic-save/reload/CAS/action-source-preservation/combat-entry-selection-metadata-zero-start-pause-failure-cancel passed\n";
		return 0;
	}
	catch (const exception& error)
	{
		cerr << "KoukuSequenceDocumentContractTests: FAIL: " << error.what() << '\n';
		return 1;
	}
}

// 호출 위치 · Main.cpp의 main
// 검사 조건 중 CopyFixture(sourceRoot / relativeSource, dataRoot / relativeSource)가 참인지 확인해 이 경로의 회귀를 검출한다.
int Run_KoukuWorldEffectFrameContractTests()
{
	try
	{
		const auto sourceRoot = Client::CProjectDataRoot::Get();

		const auto scratchRoot =
			filesystem::temp_directory_path() /
			("LostArkKoukuWorldEffectFrame-" + to_string(GetCurrentProcessId()) + "-" + to_string(GetTickCount64()));
		SCOPED_TEST_DIRECTORY scratch(scratchRoot);
		const auto dataRoot = scratchRoot / "Data";
		const auto relativeSource = filesystem::path("KoukuSaydon/KoukuSaydonComposition.json");
		const auto originalBytes = ReadText(sourceRoot / relativeSource);

		Require(
			CopyFixture(sourceRoot / relativeSource, dataRoot / relativeSource),
			"could not copy real World Effect frame authoring source");

		for (const char* profile : {"MN_RPCT_05", "MN_RPCT_06", "MN_RPCT_07", "MN_RPCZ_00"})
		{
			const auto relative =
				filesystem::path("Animation/Reference/KoukuSaydon") / (string(profile) + ".actionreference.json");

			Require(CopyFixture(sourceRoot / relative, dataRoot / relative), "could not copy real Action reference");
		}

		SCOPED_ENVIRONMENT_VARIABLE environment(L"LOSTARK_PROJECT_DATA_ROOT");

		Require(environment.Set(dataRoot), "could not select the isolated World Effect frame Data root");
		VerifyKoukuWorldEffectColliderFrame(dataRoot / relativeSource);
		Require(
			ReadText(dataRoot / relativeSource) == originalBytes &&
				ReadText(sourceRoot / relativeSource) == originalBytes,
			"World Effect frame fixture changed its seed or real source bytes");
		cout << "KoukuWorldEffectFrameContractTests: PASS\n";
		return 0;
	}
	catch (const exception& error)
	{
		cerr << "KoukuWorldEffectFrameContractTests: FAIL: " << error.what() << '\n';
		return 1;
	}
}

// 현재 저장본의 Append 두 계약만 선택하는 진입점이다. 전체 회귀의 사전 조건이나 판정을 완화하지 않는다.
// 호출 위치 · Main.cpp의 main
// 이 계약 검사 묶음을 실행하고 나온 정수 결과를 상위 테스트 실행기에 전달한다.
int Run_KoukuAppendResourcesContractTests()
{
	try
	{
		VerifyKoukuEditorRoundtrip(KOUKU_EDITOR_TEST_SCOPE::APPEND_RESOURCES);
		cout << "KoukuAppendResourcesContractTests: Card Rain Duration and Circus World Append passed\n";
		return 0;
	}
	catch (const exception& error)
	{
		cerr << "KoukuAppendResourcesContractTests: FAIL: " << error.what() << '\n';
		return 1;
	}
}

// 호출 위치 · Main.cpp의 main
// 이 계약 검사 묶음을 실행하고 나온 정수 결과를 상위 테스트 실행기에 전달한다.
int Run_KoukuCompositionEditorContractTests()
{
	try
	{
		VerifyKoukuEditorRoundtrip();
		cout
			<< "KoukuCompositionEditorContractTests: append/action-zero/model-owners/"
			   "sequence-path-identity/sequence-CAS/action-source-preservation/gate-bundle-storage/249-stage/batch-delete/duration/multi-duplicate/preview-request/logic/presentation/region-link/Real-Gaze-Summon/invalid-owner-rollback/quarantine/save-reload/CAS passed\n";
		return 0;
	}
	catch (const exception& error)
	{
		cerr << "KoukuCompositionEditorContractTests: FAIL: " << error.what() << '\n';
		return 1;
	}
}

// 호출 위치 · Main.cpp의 main
// 이 계약 검사 묶음을 실행하고 나온 정수 결과를 상위 테스트 실행기에 전달한다.
int Run_BoxDetailRoutingContractTests()
{
	try
	{
		VerifyBoxDetailRouting();
		cout
			<< "BoxDetailRoutingContractTests: owner switch, live selection, standalone/embedded and single dispatch passed\n";
		return 0;
	}
	catch (const exception& error)
	{
		cerr << "BoxDetailRoutingContractTests: FAIL: " << error.what() << '\n';
		return 1;
	}
}

int Run_KoukuBoxDetailContractTests()
{
	try
	{
		VerifyBoxDetailRouting();
		VerifyKoukuEditorRoundtrip(KOUKU_EDITOR_TEST_SCOPE::COLLIDER_DETAIL);
		cout
			<< "KoukuBoxDetailContractTests: common catalog and independent histories, selected input, rejected stale/invalid Apply, six shared clocks, Undo/Redo, Save/Reload passed\n";
		return 0;
	}
	catch (const exception& error)
	{
		cerr << "KoukuBoxDetailContractTests: FAIL: " << error.what() << '\n';
		return 1;
	}
}

int Run_KoukuColliderDuplicateContractTests()
{
	try
	{
		VerifyKoukuColliderSelectionGroups(true);
		cout
			<< "KoukuColliderDuplicateContractTests: same-time-Cylinder/group-expansion/owned-Logic-remap/motion-and-clock-preservation/fresh-identities/copied-selection/singleton-focus/member-focus/independent-horizontal-distance/Back-to-Group/birth-anchor-Copy-Paste/Save-Reopen/source-preservation passed\n";
		return 0;
	}
	catch (const exception& error)
	{
		cerr << "KoukuColliderDuplicateContractTests: FAIL: " << error.what() << '\n';
		return 1;
	}
}

// 호출 위치 · Main.cpp의 main
// 이 계약 검사 묶음을 실행하고 나온 정수 결과를 상위 테스트 실행기에 전달한다.
int Run_KoukuColliderGroupContractTests()
{
	try
	{
		VerifyKoukuColliderSelectionGroups();
		cout
			<< "KoukuColliderGroupContractTests: Set-Group/click/center-rotation/translation/Save-Reopen/duplicate/Ungroup/singleton-cleanup/invalid-transform/CAS-preservation passed\n";
		return 0;
	}
	catch (const exception& error)
	{
		cerr << "KoukuColliderGroupContractTests: FAIL: " << error.what() << '\n';
		return 1;
	}
}

// 호출 위치 · Main.cpp의 main
// 이 계약 검사 묶음을 실행하고 나온 정수 결과를 상위 테스트 실행기에 전달한다.
int Run_KoukuPreviewTransportContractTests()
{
	try
	{
		VerifyKoukuAllLaneDuplicateContracts();
		VerifyKoukuColliderSelectionGroups();
		VerifyKoukuPreviewTransportContracts();
		cout
			<< "KoukuPreviewTransportContractTests: pause-clock/cold-live-end-scrub/Play-restart/paused-Collider/one-shot/Collider-Apply-window-link/Collider-save-without-Apply/linked-Sector-scale/Stage-retarget/source-preservation/all-lane-segment-copy/linked-definition-COW/Parent-cycle-all-lanes-pending-placement-repeat-clipping-rollback-save-reload passed\n";
		return 0;
	}
	catch (const exception& error)
	{
		cerr << "KoukuPreviewTransportContractTests: FAIL: " << error.what() << '\n';
		return 1;
	}
}

// 호출 위치 · Main.cpp의 main
// 이 계약 검사 묶음을 실행하고 나온 정수 결과를 상위 테스트 실행기에 전달한다.
int Run_KoukuPatternDeleteContractTests()
{
	try
	{
		VerifyKoukuPatternDeletion();
		return 0;
	}
	catch (const exception& error)
	{
		cerr << "Kouku Pattern deletion FAIL: " << error.what() << '\n';
		return 1;
	}
}

static bool StartsBefore(
	const Client::KOUKU_SAYDON_COMPOSITION_PATTERN_OCCURRENCE& a,
	const Client::KOUKU_SAYDON_COMPOSITION_PATTERN_OCCURRENCE& b)
{
	return a.iStartMs < b.iStartMs;
}

static bool Is_StationaryBossTrackTrigger(const Client::KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& logic)
{
	return logic.strLogicType == "TRIGGER" && logic.strTriggerKind == "BOSS_TRACK_TARGET" &&
		   logic.Tracking.fFollowSpeedScale == 0.0;
}

// 호출 위치 · Main.cpp의 main
// 검사 조건 중 childWindow != timingParent.PatternOccurrences.end()가 참인지 확인해 이 경로의 회귀를 검출한다.
int Run_KoukuSequentialParentTimingContractTests()
{
	try
	{
		using namespace Client;
		const auto sourceRoot = CProjectDataRoot::Get();

		const auto scratchRoot =
			filesystem::temp_directory_path() /
			("LostArkKoukuParentTiming-" + to_string(GetCurrentProcessId()) + "-" + to_string(GetTickCount64()));
		SCOPED_TEST_DIRECTORY cleanup(scratchRoot);
		const auto dataRoot = scratchRoot / "Data";
		const auto relative = filesystem::path("KoukuSaydon/KoukuSaydonComposition.json");
		const auto sourcePath = dataRoot / relative;

		Require(CopyFixture(sourceRoot / relative, sourcePath), "copy actual Parent timing fixture");

		for (const char* profile : {"MN_RPCT_05", "MN_RPCT_06", "MN_RPCT_07", "MN_RPCZ_00"})
		{
			const auto reference =
				filesystem::path("Animation/Reference/KoukuSaydon") / (string(profile) + ".actionreference.json");

			Require(CopyFixture(sourceRoot / reference, dataRoot / reference), "copy source Action reference");
		}

		SCOPED_ENVIRONMENT_VARIABLE environment(L"LOSTARK_PROJECT_DATA_ROOT");

		Require(environment.Set(dataRoot), "select scratch Parent timing owner");
		CKoukuCompositionWorkbench workbenchHost;
		auto& workbench = workbenchHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);
		string status;

		RequireEditorStep(workbench.Reload(status), status, "load actual Parent fixture");

		auto original = workbench.Get_Composition();
		const string childId = "KOUKUSAYDON_G1_PATTERN_52", parentId = "KOUKUSAYDON_G1_PATTERN_92";
		const auto find = [&](auto& document, const string& id) -> auto&
		{
			const auto row =
				ranges::find(document.Patterns, id, &Client::KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);

			Require(row != document.Patterns.end(), "Parent fixture Pattern is missing");
			return *row;
		};
		const auto install = [&](const auto& document)
		{
			Require(
				WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(document)),
				"write scratch Parent fixture");
			RequireEditorStep(workbench.Reload(status), status, "reload scratch Parent fixture");
			Require(workbench.Get_Composition().Patterns == document.Patterns, "fixture reload quarantined a Pattern");
		};
		const auto lifetime = [](const auto& pattern)
		{
			uint32_t value = pattern.iDurationMs;

			if (!value)
			{
				for (const auto& stage : pattern.Stages)
				{
					value += stage.iDurationMs;
				}
			}

			return value;
		};
		const auto verifyParent = [&](const auto& before, const auto& after)
		{
			auto expected = before;
			int64_t shift = 0;
			auto rows = before.PatternOccurrences;
			std::sort(rows.begin(), rows.end(), StartsBefore);

			for (const auto& row : rows)
			{
				const auto nextLifetime = lifetime(EditorPattern(workbench, row.strPatternId));
				auto next = ranges::find(
					expected.PatternOccurrences,
					row.strOccurrenceId,
					&Client::KOUKU_SAYDON_COMPOSITION_PATTERN_OCCURRENCE::strOccurrenceId);

				next->iStartMs = static_cast<uint32_t>(int64_t(row.iStartMs) + shift);
				next->iDurationMs = nextLifetime;
				shift += int64_t(nextLifetime) - row.iDurationMs;
			}

			expected.iDurationMs = static_cast<uint32_t>(int64_t(before.iDurationMs) + shift);

			const auto ends = [&](auto& lane)
			{
				for (auto& row : lane)
				{
					if (uint64_t(row.iStartMs) + row.iDurationMs == before.iDurationMs)
					{
						row.iDurationMs = expected.iDurationMs - row.iStartMs;
					}
				}
			};

			ends(expected.LogicOccurrences);
			ends(expected.SummonOccurrences);
			ends(expected.WorldOccurrences);
			ends(expected.SceneProfileOccurrences);
			ends(expected.PresentationOccurrences);
			expected.strAuthoringStatus = "DRAFT";
			Require(
				expected == after,
				"Parent timing changed gaps, independent rows, source clocks, rates or identity");
		};

		// 13,009 → 9,500 ms는 재현할 회귀 사례다. 실제 레이드의 편집된 길이와 무관하게
		// 이 테스트 사본에만 예전 부모 끝 시각과 자식 창을 복원하고 이후의 모든 검증은 그대로 수행한다.
		auto& timingParent = find(original, parentId);
		auto& timingChild = find(original, childId);
		const auto childWindow = ranges::find(
			timingParent.PatternOccurrences,
			childId,
			&Client::KOUKU_SAYDON_COMPOSITION_PATTERN_OCCURRENCE::strPatternId);

		Require(childWindow != timingParent.PatternOccurrences.end(), "Parent timing fixture has no source child");
		constexpr uint32_t childLifetimeMs = 13009u;
		constexpr uint32_t parentLifetimeMs = 50362u;

		// 부모 끝까지 재생하던 행만 새 끝에 맞춘다. 중간에 끝나는 독립 큐는 원래 시작과 길이를 유지한다.
		const auto setFixtureParentEnd = [](KOUKU_SAYDON_COMPOSITION_PATTERN& parent, uint32_t newEndMs)
		{
			const auto keepEndingWithParent = [&](auto& rows)
			{
				for (auto& row : rows)
				{
					if (uint64_t(row.iStartMs) + row.iDurationMs == parent.iDurationMs)
					{
						Require(row.iStartMs <= newEndMs, "scratch Parent ends before an anchored row starts");
						row.iDurationMs = newEndMs - row.iStartMs;
					}
				}
			};

			keepEndingWithParent(parent.LogicOccurrences);
			keepEndingWithParent(parent.SummonOccurrences);
			keepEndingWithParent(parent.WorldOccurrences);
			keepEndingWithParent(parent.SceneProfileOccurrences);
			keepEndingWithParent(parent.PresentationOccurrences);
			parent.iDurationMs = newEndMs;
		};

		setFixtureParentEnd(timingParent, parentLifetimeMs);
		timingChild.iDurationMs = childLifetimeMs;
		childWindow->iStartMs = parentLifetimeMs - childLifetimeMs;
		childWindow->iDurationMs = childLifetimeMs;
		install(original);
		Require(EditorPattern(workbench, childId).iDurationMs == childLifetimeMs, "expected saved 13009 ms source");
		RequireEditorStep(
			workbench.Set_PatternDuration(childId, 9500u, status),
			status,
			"shrink actual Summon Parent to 9500 ms");
		Require(
			EditorPattern(workbench, childId).iDurationMs == 9500u &&
				EditorPattern(workbench, parentId).iDurationMs == 46853u,
			"expected child 13009->9500 and parent 50362->46853 ms");
		verifyParent(find(original, parentId), EditorPattern(workbench, parentId));

		// 판단 1. 부모와 해당 자식만 바뀌어야 하는 타이밍 편집이다. 다른 패턴을 기준 문서에서 따로 보관해 비교 대상으로 남긴다.
		for (const auto& pattern : original.Patterns)
		{
			if (pattern.strPatternId != childId && pattern.strPatternId != parentId)
			{
				Require(
					EditorPattern(workbench, pattern.strPatternId) == pattern,
					"unrelated Pattern changed during Parent retime");
			}
		}

		RequireEditorRoundtrip(workbench);
		cout << "ParentTiming scratch P52 13009->9500/P92 50362->46853 + Save/Reload PASS\n";

		// 활성 표현 큐의 끝이 Stage 끝보다 늦으면 부모는 마지막 큐까지 유지한다.
		// 'Stage만 1초 줄이는' 사례는 큐를 바꾸지 않고 테스트 사본의 마지막 Stage에 1초 여백을 만든다.
		const string albionId = "KOUKUSAYDON_G1_PATTERN_39";
		constexpr uint32_t stageMarginMs = 1000u;
		auto albionSource = original;

		find(albionSource, albionId).Stages.back().iDurationMs += stageMarginMs;

		for (const string& id : {parentId, string("KOUKUSAYDON_G1_PATTERN_93")})
		{
			auto& host = find(albionSource, id);
			const auto window = ranges::find(
				host.PatternOccurrences,
				albionId,
				&Client::KOUKU_SAYDON_COMPOSITION_PATTERN_OCCURRENCE::strPatternId);

			Require(window != host.PatternOccurrences.end(), "Albion fixture is missing a referencing Parent");

			const auto end = window->iStartMs + window->iDurationMs;
			window->iDurationMs += stageMarginMs;

			for (auto& other : host.PatternOccurrences)
			{
				if (other.iStartMs >= end)
				{
					other.iStartMs += stageMarginMs;
				}
			}

			setFixtureParentEnd(host, host.iDurationMs + stageMarginMs);
		}

		install(albionSource);

		const auto albion = EditorPattern(workbench, albionId);

		RequireEditorStep(
			workbench.Set_StageDuration(
				albionId,
				albion.Stages.back().strStageId,
				albion.Stages.back().iDurationMs - 1000u,
				status),
			status,
			"shrink actual Albion Stage by 1000 ms");
		Require(
			lifetime(EditorPattern(workbench, albionId)) == lifetime(albion) - 1000u,
			"Albion Stage did not shorten lifetime");
		Require(
			EditorPattern(workbench, albionId).PresentationOccurrences == albion.PresentationOccurrences &&
				EditorPattern(workbench, albionId).LogicOccurrences == albion.LogicOccurrences,
			"Albion Stage edit changed lane clocks");
		verifyParent(find(albionSource, parentId), EditorPattern(workbench, parentId));
		verifyParent(
			find(albionSource, "KOUKUSAYDON_G1_PATTERN_93"),
			EditorPattern(workbench, "KOUKUSAYDON_G1_PATTERN_93"));
		RequireEditorRoundtrip(workbench);
		cout << "ParentTiming scratch Albion Stage shrink / two referencing Parents + Save/Reload PASS\n";

		// Current data uses independent Bingo flow entries. Reuse its real
		// board Logic and actor as a legacy complete-child Loop Parent fixture.
		auto bingo = original;
		const string bingoParentId = "KOUKUSAYDON_G1_PATTERN_129";
		const string bingoChildId = "KOUKUSAYDON_G1_PATTERN_108";
		auto& bingoParent = find(bingo, bingoParentId);
		const auto bingoDuration = lifetime(find(bingo, bingoChildId));
		const string loopId = bingoParentId + ".pattern.1";
		bingoParent.Stages.front().strActionId = bingoParentId + ".parent-owner";
		bingoParent.strLoopStartPatternOccurrenceId = loopId;
		bingoParent.PatternOccurrences = {{loopId, bingoChildId, 0u, bingoDuration, false}};
		bingoParent.iNextPatternOccurrenceOrdinal = 2u;
		bingoParent.iDurationMs = bingoDuration;
		bingoParent.LogicOccurrences.front().iDurationMs = bingoDuration;
		install(bingo);

		const auto bingoBefore = EditorPattern(workbench, bingoParentId);

		RequireEditorStep(
			workbench.Set_PatternDuration(bingoChildId, bingoDuration + 300u, status),
			status,
			"extend complete child of Bingo Loop Parent");

		const auto& bingoAfter = EditorPattern(workbench, bingoParentId);

		verifyParent(bingoBefore, bingoAfter);
		Require(
			bingoAfter.strLoopStartPatternOccurrenceId == loopId && bingoAfter.iDurationMs == bingoDuration + 300u &&
				bingoAfter.LogicOccurrences.size() == 1u && bingoAfter.LogicOccurrences.front().iStartMs == 0u &&
				bingoAfter.LogicOccurrences.front().iDurationMs == bingoAfter.iDurationMs,
			"Bingo Loop Parent lost continuous board coverage or its loop start identity");
		RequireEditorRoundtrip(workbench);
		cout << "ParentTiming Bingo Loop Parent / continuous board / loop identity + Save/Reload PASS\n";

		// Keep a pre-existing gap, and consume both occurrences of the same
		// source child. Fixed-window Parents deliberately keep their timing.
		auto gaps = original;
		auto& gapParent = find(gaps, parentId);
		const auto oldEnd = gapParent.iDurationMs;

		for (auto& row : gapParent.PatternOccurrences)
		{
			if (row.iStartMs >= 19355u)
			{
				row.iStartMs += 75u;
			}
		}

		gapParent.iDurationMs += 75u;

		const auto extendEnd = [&](auto& lane)
		{
			for (auto& row : lane)
			{
				if (uint64_t(row.iStartMs) + row.iDurationMs == oldEnd)
				{
					row.iDurationMs += 75u;
				}
			}
		};

		extendEnd(gapParent.LogicOccurrences);
		extendEnd(gapParent.WorldOccurrences);
		extendEnd(gapParent.PresentationOccurrences);
		auto& fixed = find(gaps, "KOUKUSAYDON_G1_PATTERN_93");
		fixed.bPlayChildrenSequentially = false;
		install(gaps);

		const auto fixedBefore = EditorPattern(workbench, fixed.strPatternId);
		const string repeatedId = "KOUKUSAYDON_G1_PATTERN_124";

		RequireEditorStep(
			workbench.Set_PatternDuration(repeatedId, lifetime(EditorPattern(workbench, repeatedId)) + 100u, status),
			status,
			"extend twice-referenced child");
		verifyParent(gapParent, EditorPattern(workbench, parentId));

		auto expectedFixed = fixedBefore;
		expectedFixed.strAuthoringStatus = EditorPattern(workbench, fixed.strPatternId).strAuthoringStatus;
		Require(expectedFixed == EditorPattern(workbench, fixed.strPatternId), "fixed Parent timing was rewritten");
		RequireEditorRoundtrip(workbench);
		cout << "ParentTiming gap / repeated source / fixed windows preserved PASS\n";

		install(original);

		const auto assertRejected = [&](auto candidate, const char* contains)
		{
			const auto before = workbench.Get_Composition();
			const auto generation = workbench.Get_DraftGeneration();

			Require(
				!CKoukuSaydonWorkbenchTestAccess::Commit(workbench, std::move(candidate), status),
				"conflicting edit unexpectedly succeeded");
			Require(status.find(contains) != string::npos, "rejected edit lacks precise diagnostic");
			Require(
				workbench.Get_Composition() == before && workbench.Get_DraftGeneration() == generation,
				"failed Parent edit changed the live draft");
		};
		auto conflicting = original;

		find(conflicting, childId).iDurationMs = 9500u;
		find(conflicting, parentId).PatternOccurrences.back().iDurationMs -= 1u;
		assertRejected(conflicting, "both edited");
		conflicting = original;
		find(conflicting, childId).iDurationMs = 9500u;
		find(conflicting, parentId).WorldOccurrences.front().iDurationMs -= 1u;
		assertRejected(conflicting, "also edited");

		const auto beforeOverflow = workbench.Get_Composition();

		Require(
			!workbench.Set_PatternDuration(childId, 600000u, status) && status.find("600000") != string::npos &&
				workbench.Get_Composition() == beforeOverflow,
			"overflow was not rejected atomically");

		auto shortEnd = original;
		auto& lateWorld = find(shortEnd, parentId).WorldOccurrences.front();
		lateWorld.iStartMs = find(shortEnd, parentId).iDurationMs - 100u;
		lateWorld.iDurationMs = 100u;
		install(shortEnd);

		const auto beforeShort = workbench.Get_Composition();

		Require(
			!workbench.Set_PatternDuration(childId, 9500u, status) && status.find("precedes row") != string::npos &&
				workbench.Get_Composition() == beforeShort,
			"end before a common row was not rejected atomically");
		cout << "ParentTiming same-candidate conflicts / overflow / too-short end atomic rejection PASS\n";

		install(original);

		const string frontId = "KOUKUSAYDON_G1_PATTERN_50";
		const auto rotation =
			std::find_if(original.Logics.begin(), original.Logics.end(), Is_StationaryBossTrackTrigger);

		Require(rotation != original.Logics.end(), "instant facing Logic missing from real catalog");
		string occurrenceId;

		RequireEditorStep(
			workbench.Append_LogicBox(frontId, rotation->strLogicId, 0u, 1000u, occurrenceId, status),
			status,
			"append nearest-player facing to actual front actor");

		const auto& front = EditorPattern(workbench, frontId);
		const auto inserted = ranges::find(
			front.LogicOccurrences,
			occurrenceId,
			&Client::KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE::strOccurrenceId);

		Require(
			inserted != front.LogicOccurrences.end() && inserted->iDurationMs == 34u,
			"directional facing Trigger did not get an instant window");

		for (const auto& pattern : original.Patterns)
		{
			if (pattern.strPatternId != frontId)
			{
				Require(
					EditorPattern(workbench, pattern.strPatternId) == pattern,
					"front facing edit changed another actor");
			}
		}

		RequireEditorRoundtrip(workbench);

		auto invalidFront = EditorPattern(workbench, frontId);
		invalidFront.LogicOccurrences.back().iDurationMs = 35u;
		Require(
			!CKoukuSaydonCompositionDocument::Validate_CrossDirectionChildLogic(
				workbench.Get_Composition(),
				invalidFront,
				status),
			"direction actor allowed a non-instant facing window");
		invalidFront = EditorPattern(workbench, frontId);
		invalidFront.LogicOccurrences.back().OnSuccessLogicIds.push_back(original.Logics.front().strLogicId);
		Require(
			!CKoukuSaydonCompositionDocument::Validate_CrossDirectionChildLogic(
				workbench.Get_Composition(),
				invalidFront,
				status),
			"direction actor allowed facing outcomes");
		cout << "ParentTiming front-only facing append / narrow validation / Save/Reload PASS\n";
		return 0;
	}
	catch (const exception& error)
	{
		cerr << "KoukuSequentialParentTimingContractTests FAIL: " << error.what() << '\n';
		return 1;
	}
}

// 호출 위치 · Main.cpp의 main
// 검사 조건 중 EditorPattern(workbench, patternId).Stages == originalStages가 참인지 확인해 이 경로의 회귀를 검출한다.
int Run_KoukuIndependentRowClockContractTests()
{
	try
	{
		using namespace Client;
		const auto sourceRoot = CProjectDataRoot::Get();

		const auto scratchRoot =
			filesystem::temp_directory_path() /
			("LostArkKoukuIndependentRows-" + to_string(GetCurrentProcessId()) + "-" + to_string(GetTickCount64()));
		SCOPED_TEST_DIRECTORY cleanup(scratchRoot);
		const auto dataRoot = scratchRoot / "Data";
		const auto relative = filesystem::path("KoukuSaydon/KoukuSaydonComposition.json");
		const auto sourcePath = dataRoot / relative;

		Require(CopyFixture(sourceRoot / relative, sourcePath), "copy independent row fixture");

		for (const char* profile : {"MN_RPCT_05", "MN_RPCT_06", "MN_RPCT_07", "MN_RPCZ_00"})
		{
			const auto reference =
				filesystem::path("Animation/Reference/KoukuSaydon") / (string(profile) + ".actionreference.json");

			Require(CopyFixture(sourceRoot / reference, dataRoot / reference), "copy source Action reference");
		}

		SCOPED_ENVIRONMENT_VARIABLE environment(L"LOSTARK_PROJECT_DATA_ROOT");

		Require(environment.Set(dataRoot), "select scratch row clock owner");
		CKoukuCompositionWorkbench workbenchHost;
		auto& workbench = workbenchHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);
		string status, patternId;

		RequireEditorStep(workbench.Reload(status), status, "load row fixture");
		RequireEditorStep(workbench.Select_ActorProfile("MN_RPCT_05", status), status, "select source actor");
		RequireEditorStep(
			workbench.Create_Pattern("Independent row clocks", "NORMAL", patternId, status),
			status,
			"create row fixture");
		RequireEditorStep(
			workbench.Append_ActionAsStages(patternId, "MN_RPCT_05", 4219811u, status),
			status,
			"append original 4333ms animation");

		const auto originalStages = EditorPattern(workbench, patternId).Stages;

		RequireEditorStep(workbench.Set_PatternDuration(patternId, 9000u, status), status, "extend row clock only");
		Require(EditorPattern(workbench, patternId).Stages == originalStages, "full lifetime changed Stage clocks");
		RequireEditorRoundtrip(workbench);

		auto document = workbench.Get_Composition();
		auto& pattern =
			*ranges::find(document.Patterns, patternId, &Client::KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);

		for (const auto kind : {KOUKU_SAYDON_PRESENTATION_KIND::SOUND, KOUKU_SAYDON_PRESENTATION_KIND::EFFECT})
		{
			const auto resource = ranges::find(
				document.PresentationResources,
				kind,
				&Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE::eKind);

			Require(resource != document.PresentationResources.end(), "real source has no sound/effect row resource");
			KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE row;
			row.strOccurrenceId =
				patternId + ".presentation." + to_string(pattern.iNextPresentationOccurrenceOrdinal++);
			row.strResourceId = resource->strResourceId;
			row.iStartMs = 500u;
			row.iDurationMs = 7500u;
			pattern.PresentationOccurrences.push_back(row);
		}

		Require(
			WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(document)),
			"install scratch long rows");
		RequireEditorStep(workbench.Reload(status), status, "reload independent sound/effect rows");

		const auto previousRows = EditorPattern(workbench, patternId).PresentationOccurrences;
		const auto stageId = EditorPattern(workbench, patternId).Stages.front().strStageId;

		RequireEditorStep(
			workbench.Set_StageDuration(patternId, stageId, 1000u, status),
			status,
			"shorten Stage beneath long sound/effect");
		Require(
			EditorPattern(workbench, patternId).Stages.front().iDurationMs == 1000u &&
				EditorPattern(workbench, patternId).PresentationOccurrences == previousRows,
			"Stage resize truncated or moved a row");
		RequireEditorStep(
			workbench.Set_PatternDuration(patternId, 10000u, status),
			status,
			"extend independent timeline again");
		RequireEditorRoundtrip(workbench);
		KOUKU_SAYDON_COMPOSITION_DOCUMENT expanded;

		RequireEditorStep(
			CKoukuSaydonCompositionDocument::Try_ExpandPatternDocument(
				workbench.Get_Composition(),
				patternId,
				expanded,
				status),
			status,
			"expand saved short Stage with long rows");

		const auto result =
			ranges::find(expanded.Patterns, patternId, &Client::KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);

		Require(
			result != expanded.Patterns.end() && result->Stages.size() == 1u &&
				result->Stages.front().iDurationMs == 1000u && result->iDurationMs == 10000u &&
				result->PresentationOccurrences == previousRows,
			"saved preview expansion synthesized a waiting Stage or changed row lifetimes");
		RequireEditorStep(
			workbench.Set_StageDuration(patternId, stageId, 9500u, status),
			status,
			"extend Stage beyond shorter rows");
		Require(
			EditorPattern(workbench, patternId).Stages.front().iDurationMs == 9500u &&
				EditorPattern(workbench, patternId).PresentationOccurrences == previousRows,
			"longer Stage was limited by sound/effect row ends");
		RequireEditorRoundtrip(workbench);
		cout
			<< "KoukuIndependentRowClockContractTests: Stage shrink/extend, sound/effect tails, independent lifetime, Save/reopen and actual preview expansion PASS\n";
		return 0;
	}
	catch (const exception& error)
	{
		cerr << "KoukuIndependentRowClockContractTests: FAIL: " << error.what() << '\n';
		return 1;
	}
}

// 호출 위치 · Main.cpp의 main
// 검사 조건 중 bingoFlow != bingoSource.PatternFlows.end()가 참인지 확인해 이 경로의 회귀를 검출한다.
int Run_KoukuFixedDamageContractTests()
{
	try
	{
		using namespace Client;
		const auto sourceRoot = CProjectDataRoot::Get();

		const auto scratchRoot =
			filesystem::temp_directory_path() /
			("LostArkKoukuFixedDamage-" + to_string(GetCurrentProcessId()) + "-" + to_string(GetTickCount64()));
		SCOPED_TEST_DIRECTORY cleanup(scratchRoot);
		const auto dataRoot = scratchRoot / "Data";
		const auto relative = filesystem::path("KoukuSaydon/KoukuSaydonComposition.json");
		const auto sourcePath = dataRoot / relative;
		const auto originalSource = ReadText(sourceRoot / relative);

		for (const char* profile : {"MN_RPCT_05", "MN_RPCT_06", "MN_RPCT_07", "MN_RPCZ_00"})
		{
			const auto reference =
				filesystem::path("Animation/Reference/KoukuSaydon") / (string(profile) + ".actionreference.json");

			Require(
				CopyFixture(sourceRoot / reference, dataRoot / reference),
				"copy fixed damage source Action reference");
		}

		KOUKU_SAYDON_COMPOSITION_DOCUMENT source;
		string status;

		RequireEditorStep(
			CKoukuSaydonCompositionDocument::Parse_Text(originalSource, source, status),
			status,
			"parse fixed damage source");

		// Keep old drafts readable, while preserving the explicit saved Bingo control reference.
		auto bingoSource = source;
		auto bingoFlow =
			ranges::find(bingoSource.PatternFlows, "BINGO", &Client::KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW::strGateId);

		Require(bingoFlow != bingoSource.PatternFlows.end(), "Bingo control fixture needs a saved Flow");
		bingoFlow->strBingoSpecialPatternId = "KOUKUSAYDON_G1_PATTERN_107";
		RequireEditorStep(
			CKoukuSaydonCompositionDocument::Validate_BingoSpecialPatternTarget(
				bingoSource,
				bingoFlow->strBingoSpecialPatternId,
				status),
			status,
			"validate actual finite Bingo special Parent");
		KOUKU_SAYDON_COMPOSITION_DOCUMENT bingoParsed;

		RequireEditorStep(
			CKoukuSaydonCompositionDocument::Parse_Text(
				CKoukuSaydonCompositionDocument::Serialize(bingoSource),
				bingoParsed,
				status),
			status,
			"roundtrip Bingo special reference");
		Require(bingoParsed == bingoSource, "Bingo special stable reference changed during save/reopen");

		const auto bingoGood = bingoParsed;
		bingoFlow->strBingoSpecialPatternId = "missing.bingo.special";
		Require(
			!CKoukuSaydonCompositionDocument::Parse_Text(
				CKoukuSaydonCompositionDocument::Serialize(bingoSource),
				bingoParsed,
				status) &&
				bingoParsed == bingoGood,
			"invalid Bingo reference must preserve the last good document");
		bingoFlow->strBingoSpecialPatternId.clear();
		RequireEditorStep(
			CKoukuSaydonCompositionDocument::Parse_Text(
				CKoukuSaydonCompositionDocument::Serialize(bingoSource),
				bingoParsed,
				status),
			status,
			"allow an unassigned Bingo draft");

		const auto found = std::find_if(source.Patterns.begin(), source.Patterns.end(), Is_LoadedPattern);

		Require(found != source.Patterns.end(), "fixed damage needs an admitted actor fixture");
		KOUKU_SAYDON_COMPOSITION_PATTERN pattern;
		pattern.strPatternId = found->strPatternId;
		pattern.strActorProfileId = found->strActorProfileId;
		pattern.strGateId = found->strGateId;
		pattern.strTargetBossPlacementId = found->strTargetBossPlacementId;
		pattern.strDisplayName = "Fixed damage roundtrip";
		pattern.strAuthoringStatus = "DRAFT";
		pattern.strCategory = "NORMAL";
		pattern.iDurationMs = 10000u;

		const auto patternId = pattern.strPatternId;
		source.Patterns.clear();
		source.Folders.clear();
		source.Bundles.clear();
		source.PlayAllPatternIds.clear();
		source.PatternFlows.clear();
		source.Logics.clear();
		source.Summons.clear();
		source.Worlds.clear();
		source.SceneProfiles.clear();
		source.PresentationResources.clear();
		KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE resource;
		resource.strResourceId = "koukusaydon.g1.presentation." + to_string(source.iNextPresentationResourceOrdinal++);
		resource.strDisplayName = "Fixed damage cylinder";
		resource.eKind = KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER;
		resource.Collider.strShape = "CYLINDER";
		resource.Collider.fRadiusM = 2.0;
		resource.Collider.HalfExtents = {2.0, 3.0, 2.0};
		source.PresentationResources.push_back(resource);

		// 판단 1. 고정 피해 표본 두 개를 독립 발생으로 만든다. 같은 패턴에서 한 발생의 값을 고쳐도 다른 피해 정의까지 따라 변하지 않는지 볼 수 있다.
		for (unsigned i = 0u; i < 2u; ++i)
		{
			KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE box;
			box.strOccurrenceId =
				patternId + ".presentation." + to_string(pattern.iNextPresentationOccurrenceOrdinal++);
			box.strResourceId = resource.strResourceId;
			box.iStartMs = 100u + i * 1000u;
			box.iDurationMs = 700u;
			pattern.PresentationOccurrences.push_back(box);
		}

		const auto firstId = pattern.PresentationOccurrences[0].strOccurrenceId;
		const auto secondId = pattern.PresentationOccurrences[1].strOccurrenceId;
		source.Patterns.push_back(pattern);
		{
			// Exercise the existing codec/editor on an isolated board fixture, without publishing live Data.
			auto boardFixture = source;
			KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION board;
			board.strLogicId = "koukusaydon.g1.logic." + to_string(boardFixture.iNextLogicOrdinal++);
			board.strDisplayName = "Editable Bingo board";
			board.strLogicType = "DURATION";
			board.strJudgementKind = "BINGO_BOARD";
			boardFixture.Logics.push_back(board);
			auto& owner = boardFixture.Patterns.front();

			for (const auto start : {100u, 5000u})
			{
				KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE occurrence;
				occurrence.strOccurrenceId = patternId + ".logic." + to_string(owner.iNextLogicOccurrenceOrdinal++);
				occurrence.strLogicId = board.strLogicId;
				occurrence.iStartMs = start;
				occurrence.iDurationMs = 1000u;
				owner.LogicOccurrences.push_back(occurrence);
			}

			const auto windows = owner.LogicOccurrences;
			const auto defaultText = CKoukuSaydonCompositionDocument::Serialize(boardFixture);
			auto legacyText = defaultText;

			for (const auto& field : array<pair<const char*, const char*>, 7>{
					 {{"bingoActiveMode", "\"ENCOUNTER\""},
					  {"bingoFirstBombDelayMs", "30000"},
					  {"bingoBombIntervalMs", "20000"},
					  {"bingoBombMarkMs", "6000"},
					  {"bingoBombDropDelayMs", "2000"},
					  {"bingoBombFuseMs", "4000"},
					  {"bingoInitialMarkedCells", "2"}}})
			{
				const auto row = string(",\n      \"") + field.first + "\": " + field.second;
				const auto at = legacyText.find(row);

				Require(at != string::npos, "Bingo codec omitted an explicit setting");
				legacyText.erase(at, row.size());
			}

			KOUKU_SAYDON_COMPOSITION_DOCUMENT decoded;

			RequireEditorStep(
				CKoukuSaydonCompositionDocument::Parse_Text(legacyText, decoded, status),
				status,
				"read legacy Bingo defaults");
			Require(
				decoded == boardFixture,
				"legacy Bingo defaults changed the first 30 second bomb or occurrence windows");
			board.Bingo.strBingoActiveMode = "WINDOW";
			board.Bingo.iBingoFirstBombDelayMs = 0u;
			board.Bingo.iBingoBombIntervalMs = 1000u;
			board.Bingo.iBingoBombMarkMs = 1000u;
			board.Bingo.iBingoBombDropDelayMs = 500u;
			board.Bingo.iBingoBombFuseMs = 250u;
			board.Bingo.iBingoInitialMarkedCells = 0u;
			boardFixture.Logics.front() = board;
			RequireEditorStep(
				CKoukuSaydonCompositionDocument::Parse_Text(
					CKoukuSaydonCompositionDocument::Serialize(boardFixture),
					decoded,
					status),
				status,
				"roundtrip custom Bingo WINDOW settings");
			Require(decoded == boardFixture, "Bingo roundtrip lost settings or independent activation windows");

			const auto good = decoded;
			const auto reject = [&](const auto& change, const char* message)
			{
				auto invalid = boardFixture;

				change(invalid.Logics.front());
				Require(
					!CKoukuSaydonCompositionDocument::Parse_Text(
						CKoukuSaydonCompositionDocument::Serialize(invalid),
						decoded,
						status) &&
						decoded == good,
					message);
			};

			reject(
				[](auto& value)
				{
					value.Bingo.strBingoActiveMode = "AUTO";
				},
				"unknown Bingo mode must preserve the last good document");
			reject(
				[](auto& value)
				{
					value.Bingo.iBingoFirstBombDelayMs = 600001u;
				},
				"Bingo first delay overflow was accepted");
			reject(
				[](auto& value)
				{
					value.Bingo.iBingoBombIntervalMs = 0u;
				},
				"zero Bingo interval was accepted");
			reject(
				[](auto& value)
				{
					value.Bingo.iBingoBombMarkMs = 0u;
				},
				"zero Bingo mark duration was accepted");
			reject(
				[](auto& value)
				{
					value.Bingo.iBingoBombDropDelayMs = 0u;
				},
				"zero Bingo drop delay was accepted");
			reject(
				[](auto& value)
				{
					value.Bingo.iBingoBombFuseMs = 249u;
				},
				"Bingo fuse below visual precision was accepted");
			reject(
				[](auto& value)
				{
					value.Bingo.iBingoBombFuseMs = 80001u;
				},
				"Bingo fuse above visual precision was accepted");
			reject(
				[](auto& value)
				{
					value.Bingo.iBingoInitialMarkedCells = 26u;
				},
				"Bingo initial cells exceeded board capacity");
			reject(
				[](auto& value)
				{
					value.Bingo.iBingoBombIntervalMs = 400u;
				},
				"Bingo bomb scheduling exceeded four slots");
			reject(
				[](auto& value)
				{
					value.Bingo.iBingoBombIntervalMs = 100u;
					value.Bingo.iBingoBombMarkMs = 1u;
					value.Bingo.iBingoBombDropDelayMs = 1u;
					value.Bingo.iBingoBombFuseMs = 398u;
				},
				"Bingo 30 Hz rounded phases exceeded four slots despite an exact millisecond fit");

			auto foreignText = defaultText;
			const string kind = "\"judgementKind\": \"BINGO_BOARD\"";
			foreignText.replace(foreignText.find(kind), kind.size(), "\"judgementKind\": \"CARD_DICE_BIND\"");
			Require(
				!CKoukuSaydonCompositionDocument::Parse_Text(foreignText, decoded, status) && decoded == good,
				"default-valued Bingo fields on another kind were accepted");

			auto typedText = CKoukuSaydonCompositionDocument::Serialize(boardFixture);
			const string mark = "\"bingoBombMarkMs\": 1000";
			typedText.replace(typedText.find(mark), mark.size(), "\"bingoBombMarkMs\": \"1000\"");
			Require(
				!CKoukuSaydonCompositionDocument::Parse_Text(typedText, decoded, status) && decoded == good,
				"text Bingo milliseconds were accepted");

			auto upper = boardFixture;
			upper.Logics.front().Bingo.iBingoFirstBombDelayMs = 600000u;
			upper.Logics.front().Bingo.iBingoBombIntervalMs = 320000u;
			upper.Logics.front().Bingo.iBingoBombMarkMs = 600000u;
			upper.Logics.front().Bingo.iBingoBombDropDelayMs = 600000u;
			upper.Logics.front().Bingo.iBingoBombFuseMs = 80000u;
			upper.Logics.front().Bingo.iBingoInitialMarkedCells = 25u;
			RequireEditorStep(
				CKoukuSaydonCompositionDocument::Parse_Text(
					CKoukuSaydonCompositionDocument::Serialize(upper),
					decoded,
					status),
				status,
				"accept Bingo bounds and exact four-slot capacity");
			Require(decoded == upper, "Bingo upper bounds changed during roundtrip");
			Require(
				WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(boardFixture)),
				"write isolated Bingo fixture");
			SCOPED_ENVIRONMENT_VARIABLE boardEnvironment(L"LOSTARK_PROJECT_DATA_ROOT");

			Require(boardEnvironment.Set(dataRoot), "select isolated Bingo root");
			CKoukuCompositionWorkbench boardEditorHost;
			auto& boardEditor = boardEditorHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

			RequireEditorStep(boardEditor.Reload(status), status, "load Bingo fixture");
			board.Bingo.iBingoFirstBombDelayMs = 1750u;
			board.Bingo.iBingoInitialMarkedCells = 7u;
			RequireEditorStep(
				boardEditor.Set_LogicDefinitionValues(board.strLogicId, board, status),
				status,
				"edit shared Bingo settings");
			Require(
				boardEditor.Get_Composition().Logics.front() == board &&
					EditorPattern(boardEditor, patternId).LogicOccurrences == windows,
				"shared Bingo Apply changed occurrence identities or windows");
			RequireEditorRoundtrip(boardEditor);
			Require(
				boardEditor.Get_Composition().Logics.front() == board &&
					EditorPattern(boardEditor, patternId).LogicOccurrences == windows,
				"Bingo Save/Reopen lost shared settings or activation windows");

			const auto saved = boardEditor.Get_Composition();
			const auto savedBytes = ReadText(sourcePath);
			auto invalid = board;
			invalid.Bingo.iBingoBombIntervalMs = 1u;
			Require(
				!boardEditor.Set_LogicDefinitionValues(board.strLogicId, invalid, status) &&
					boardEditor.Get_Composition() == saved && ReadText(sourcePath) == savedBytes,
				"invalid Bingo Apply partially committed the draft or disk");

			auto parentFixture = boardFixture;
			parentFixture.PresentationResources.clear();
			auto& control = parentFixture.Patterns.front();
			control.strGateId = "BINGO";
			control.strActorProfileId = "MN_RPCT_05";
			control.strTargetBossPlacementId = "boss.koukusaydon.bingo.saydon";
			control.PresentationOccurrences.clear();
			control.Stages.clear();
			control.iDurationMs = 34u;
			control.LogicOccurrences.resize(1u);
			control.LogicOccurrences.front().iStartMs = 0u;
			control.LogicOccurrences.front().iDurationMs = 34u;

			const auto controlId = control.strPatternId,
					   controlBoxId = control.LogicOccurrences.front().strOccurrenceId;
			auto normal = control;
			KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION ordinary;
			ordinary.strLogicId = "koukusaydon.g1.logic." + to_string(parentFixture.iNextLogicOrdinal++);
			ordinary.strDisplayName = "Ordinary timed rule";
			ordinary.strLogicType = "DURATION";
			ordinary.strJudgementKind = "EXTERNAL_SIGNAL";
			parentFixture.Logics.push_back(ordinary);
			vector<string> normalIds;

			for (unsigned i = 0u; i < 2u; ++i)
			{
				normal.strPatternId = "KOUKUSAYDON_G1_PATTERN_" + to_string(parentFixture.iNextPatternOrdinal++);
				normal.strDisplayName = "Bingo normal " + to_string(i + 1u);
				normal.iDurationMs = 1000u;
				normal.LogicOccurrences.front().strOccurrenceId = normal.strPatternId + ".logic.1";
				normal.LogicOccurrences.front().strLogicId = ordinary.strLogicId;
				normal.LogicOccurrences.front().iDurationMs = 1000u;
				normal.iNextLogicOccurrenceOrdinal = 2u;
				normalIds.push_back(normal.strPatternId);
				parentFixture.Patterns.push_back(normal);
			}

			KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW parentFlow;
			parentFlow.strFlowId = "contract.bingo.flow";
			parentFlow.strGateId = "BINGO";
			parentFlow.strDisplayName = "Bingo Parent fixture";
			parentFlow.Entries = {
				{"contract.board", "PATTERN", controlId, 0u},
				{"contract.opening", "PATTERN", normalIds[0], 0u},
				{"contract.repeat", "PATTERN", normalIds[1], 100u}};
			parentFlow.strLoopStartEntryId = "contract.repeat";
			parentFixture.PatternFlows = {parentFlow};
			Require(
				WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(parentFixture)),
				"write isolated Bingo Parent fixture");
			CKoukuCompositionWorkbench parentEditorHost;
			auto& parentEditor = parentEditorHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

			RequireEditorStep(parentEditor.Reload(status), status, "load Bingo Parent fixture");

			const auto beforeSelect = parentEditor.Get_Composition();

			RequireEditorStep(parentEditor.Select_BingoParent(status), status, "select Bingo Complete Parent");
			Require(
				parentEditor.Get_Composition() == beforeSelect && !parentEditor.Is_Dirty() &&
					CKoukuSaydonWorkbenchTestAccess::Selection(parentEditor) == KOUKU_PATTERN_SELECTION::BINGO_PARENT &&
					parentEditor.Get_SelectedPatternId() == controlId &&
					CKoukuSaydonWorkbenchTestAccess::SelectedLogicBox(parentEditor) == controlBoxId,
				"Bingo Parent selection changed data or failed to focus its common board Logic");

			auto editedFlow = parentFlow;
			std::swap(editedFlow.Entries[1], editedFlow.Entries[2]);
			editedFlow.Entries[1].iWaitAfterMs = 750u;
			editedFlow.strLoopStartEntryId = editedFlow.Entries[2].strEntryId;
			RequireEditorStep(
				parentEditor.Set_BingoFlow(editedFlow, status),
				status,
				"edit Bingo Flow order, wait and loop marker");
			Require(
				parentEditor.Get_Composition().PatternFlows.front() == editedFlow &&
					parentEditor.Get_Composition().Patterns == beforeSelect.Patterns,
				"Bingo Flow edit retimed or changed its referenced Patterns");
			RequireEditorStep(parentEditor.Undo_Edit(status), status, "undo Bingo Flow edit");
			Require(
				parentEditor.Get_Composition() == beforeSelect,
				"Bingo Flow Undo did not restore the saved document");
			RequireEditorStep(parentEditor.Redo_Edit(status), status, "redo Bingo Flow edit");
			Require(
				parentEditor.Get_Composition().PatternFlows.front() == editedFlow,
				"Bingo Flow Redo lost order, wait or stable loop marker");
			RequireEditorRoundtrip(parentEditor);
			Require(
				parentEditor.Get_Composition().PatternFlows.front() == editedFlow,
				"Bingo Flow Save/Reopen lost edits");

			const auto flowGood = parentEditor.Get_Composition();
			const auto flowBytes = ReadText(sourcePath);
			auto invalidFlow = editedFlow;
			invalidFlow.Entries[1].strTargetId = "KOUKUSAYDON_G1_PATTERN_999999";
			Require(
				!parentEditor.Set_BingoFlow(invalidFlow, status) && parentEditor.Get_Composition() == flowGood &&
					ReadText(sourcePath) == flowBytes,
				"missing Bingo Flow target partially committed");
			invalidFlow = editedFlow;
			invalidFlow.strLoopStartEntryId = "contract.missing";
			Require(
				!parentEditor.Set_BingoFlow(invalidFlow, status) && parentEditor.Get_Composition() == flowGood,
				"missing Bingo loop marker partially committed");
			invalidFlow = editedFlow;
			invalidFlow.strFlowId = "contract.other";
			Require(
				!parentEditor.Set_BingoFlow(invalidFlow, status) && parentEditor.Get_Composition() == flowGood,
				"Bingo Flow identity replacement was accepted");
			RequireEditorStep(parentEditor.Select_BingoParent(status), status, "reselect Bingo Parent after reopen");
			RequireEditorStep(
				parentEditor.Set_LogicBoxWindow(controlId, controlBoxId, 1500u, 45000u, status),
				status,
				"extend the pure Bingo board activation beyond its original marker");

			const auto extended = parentEditor.Get_Composition();

			Require(
				EditorPattern(parentEditor, controlId).iDurationMs == 46500u &&
					EditorPattern(parentEditor, controlId).LogicOccurrences.front().iStartMs == 1500u &&
					EditorPattern(parentEditor, controlId).LogicOccurrences.front().iDurationMs == 45000u &&
					extended.PatternFlows == flowGood.PatternFlows && extended.Patterns[1] == flowGood.Patterns[1] &&
					extended.Patterns[2] == flowGood.Patterns[2],
				"common board activation extension changed normal Pattern timing or Flow order");

			const auto& normalBox = EditorPattern(parentEditor, normalIds[0]).LogicOccurrences.front();

			Require(
				!parentEditor.Set_LogicBoxWindow(normalIds[0], normalBox.strOccurrenceId, 0u, 1001u, status) &&
					parentEditor.Get_Composition() == extended,
				"ordinary Logic incorrectly inherited Bingo board lifetime extension");
			Require(
				!parentEditor.Set_LogicBoxWindow(controlId, controlBoxId, 600000u, 1u, status) &&
					parentEditor.Get_Composition() == extended,
				"Bingo activation exceeded the editor lifetime bound");
			RequireEditorRoundtrip(parentEditor);
			Require(
				EditorPattern(parentEditor, controlId).iDurationMs == 46500u &&
					parentEditor.Get_Composition().PatternFlows.front() == editedFlow,
				"Bingo Parent Save/Reopen lost activation duration or Flow edits");

			auto disabledBoard = parentEditor.Get_Composition();
			disabledBoard.Patterns.front().LogicOccurrences.front().bEnabled = false;
			Require(
				WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(disabledBoard)),
				"write disabled long Bingo board fixture");
			RequireEditorStep(parentEditor.Reload(status), status, "load disabled long Bingo board");
			RequireEditorStep(parentEditor.Select_BingoParent(status), status, "select disabled common board");
			Require(
				parentEditor.Get_SelectedPatternId() == controlId &&
					CKoukuSaydonWorkbenchTestAccess::SelectedLogicBox(parentEditor) == controlBoxId,
				"disabled common board became unavailable to the Parent editor");
			RequireEditorStep(
				parentEditor.Set_LogicBoxWindow(controlId, controlBoxId, 1800u, 48000u, status),
				status,
				"extend disabled common board while preserving its enable state");

			const auto& disabledBox = EditorPattern(parentEditor, controlId).LogicOccurrences.front();

			Require(
				!disabledBox.bEnabled && disabledBox.iStartMs == 1800u && disabledBox.iDurationMs == 48000u &&
					EditorPattern(parentEditor, controlId).iDurationMs == 49800u &&
					parentEditor.Get_Composition().PatternFlows == disabledBoard.PatternFlows &&
					parentEditor.Get_Composition().Patterns[1] == disabledBoard.Patterns[1] &&
					parentEditor.Get_Composition().Patterns[2] == disabledBoard.Patterns[2],
				"disabled board extension enabled gameplay or changed normal Pattern timing");
			RequireEditorRoundtrip(parentEditor);
			Require(
				!EditorPattern(parentEditor, controlId).LogicOccurrences.front().bEnabled &&
					EditorPattern(parentEditor, controlId).iDurationMs == 49800u &&
					EditorPattern(parentEditor, controlId).LogicOccurrences.front().iStartMs == 1800u &&
					EditorPattern(parentEditor, controlId).LogicOccurrences.front().iDurationMs == 48000u,
				"disabled board Save/Reopen lost its retained activation window");
		}
		KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION attack;
		attack.strLogicId = "koukusaydon.g1.logic." + to_string(source.iNextLogicOrdinal++);
		attack.strDisplayName = "Airborne hit codec";
		attack.strLogicType = "TRIGGER";
		attack.strTriggerKind = "ALBION_BLUE_CIRCLE";
		attack.PlayerEffects.iCountPerPlayer = 1u;
		attack.PlayerEffects.iEffectLifetimeMs = 7000u;
		LostArk::Shared::ATTACK_HIT_TEMPLATE hit;
		hit.strHitId = "contract.rise";
		hit.iAtMs = 500u;
		hit.fRiseHeightM = 3.25;
		hit.iPushMs = 1200u;
		attack.Tracking.FixedHits = {hit};
		source.Logics.push_back(attack);
		KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION legacyContact;
		legacyContact.strLogicId = "koukusaydon.g1.logic." + to_string(source.iNextLogicOrdinal++);
		legacyContact.strDisplayName = "Legacy grab contact";
		legacyContact.strLogicType = "TRIGGER";
		legacyContact.strTriggerKind = "ENTER_AREA";

		auto damageContact = legacyContact;
		damageContact.strLogicId = "koukusaydon.g1.logic." + to_string(source.iNextLogicOrdinal++);
		damageContact.strDisplayName = "User-owned damage contact";
		damageContact.Contact.strColliderDamageContactRole = "DAMAGE";

		auto knockbackContact = damageContact;
		knockbackContact.strLogicId = "koukusaydon.g1.logic." + to_string(source.iNextLogicOrdinal++);
		knockbackContact.strDisplayName = "User-owned knockback contact";
		knockbackContact.Contact.strColliderDamageContactRole = "KNOCKBACK";
		source.Logics.insert(source.Logics.end(), {legacyContact, damageContact, knockbackContact});
		Require(
			WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(source)),
			"write isolated fixed damage fixture");
		SCOPED_ENVIRONMENT_VARIABLE environment(L"LOSTARK_PROJECT_DATA_ROOT");

		Require(environment.Set(dataRoot), "select isolated fixed damage root");
		CKoukuCompositionWorkbench workbenchHost;
		auto& workbench = workbenchHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

		RequireEditorStep(workbench.Reload(status), status, "load fixed damage fixture");

		const auto box = [&](const string& id)
		{
			const auto& owner = EditorPattern(workbench, patternId);

			return *ranges::find(
				owner.PresentationOccurrences,
				id,
				&Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE::strOccurrenceId);
		};
		const auto result = [&](const string& id)
		{
			const auto placed = box(id);
			const auto& owner = EditorPattern(workbench, patternId);
			const auto window = ranges::find(
				owner.LogicOccurrences,
				placed.Anchor.strLogicOccurrenceId,
				&Client::KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE::strOccurrenceId);

			Require(
				window != owner.LogicOccurrences.end() && window->OnSuccessLogicIds.size() == 1u,
				"Collider has no unique damage Result");

			const auto& logics = workbench.Get_Composition().Logics;

			return *std::find_if(
				logics.begin(),
				logics.end(),
				[&](const auto& row)
				{
					return row.strLogicId == window->OnSuccessLogicIds.front();
				});
		};
		const auto window = [&](const string& id)
		{
			const auto placed = box(id);
			const auto& owner = EditorPattern(workbench, patternId);
			const auto found = ranges::find(
				owner.LogicOccurrences,
				placed.Anchor.strLogicOccurrenceId,
				&Client::KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE::strOccurrenceId);

			Require(found != owner.LogicOccurrences.end(), "damage contact window is missing");
			return *found;
		};
		const auto trigger = [&](const string& id)
		{
			const auto linked = window(id);
			const auto& values = workbench.Get_Composition().Logics;
			const auto found =
				ranges::find(values, linked.strLogicId, &Client::KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION::strLogicId);

			Require(found != values.end(), "damage contact definition is missing");
			return *found;
		};

		RequireEditorStep(
			workbench.Set_ColliderTriggerDamage(patternId, box(firstId), 10u, status),
			status,
			"seed first percent Collider");
		Require(
			trigger(firstId) == damageContact,
			"SetDamage reused a role-less grab template instead of the user-owned DAMAGE contact");
		RequireEditorStep(
			workbench.Set_ColliderTriggerDamage(patternId, box(secondId), 10u, status),
			status,
			"seed shared percent Result");

		const auto shared = result(secondId);

		Require(
			result(firstId).strLogicId == shared.strLogicId,
			"same percent damage should reuse a Result before editing");
		RequireEditorRoundtrip(workbench);

		const auto generation = workbench.Get_DraftGeneration();
		KOUKU_COLLIDER_DAMAGE_SETTINGS fixed;
		fixed.bFixedDamage = true;
		fixed.iDamageAmount = 500;
		fixed.fPushHeightM = 4.0;
		fixed.iPushMs = 1500u;
		fixed.bPushBallistic = true;
		fixed.bForcePush = true;
		CKoukuSaydonWorkbenchTestAccess::PrimeDamageDirty(workbench);
		RequireEditorStep(
			workbench.Set_ColliderTriggerDamage(patternId, box(firstId), fixed, status),
			status,
			"set fixed500 with vertical launch");

		const auto exact = result(firstId);

		Require(
			trigger(firstId) == knockbackContact && trigger(secondId) == damageContact,
			"vertical launch did not select KNOCKBACK or changed another window's DAMAGE contact");
		Require(
			exact.strOutcomeKind == "FIXED_DAMAGE" && exact.Outcome.iDamageAmount == 500u &&
				exact.Outcome.iPercent == 0u && exact.Push.fPushHeightM == 4.0 && exact.Push.fPushRangeM == 0.0 &&
				exact.Push.iPushMs == 1500u && exact.Push.bPushBallistic && exact.Push.bForcePush &&
				!exact.Push.bPushCanLeaveArena,
			"fixed damage lost amount, pure vertical flight or bounded landing");
		Require(result(secondId) == shared, "fixed damage mutated the other Collider's shared percent Result");
		Require(
			workbench.Is_Dirty() && workbench.Get_DraftGeneration() == generation + 1u &&
				!CKoukuSaydonWorkbenchTestAccess::DamageDirty(workbench),
			"SetDamage lost document Dirty/generation or left pending UI values after commit");

		const auto ordinal = workbench.Get_Composition().iNextLogicOrdinal;

		RequireEditorStep(
			workbench.Set_ColliderTriggerDamage(patternId, box(firstId), fixed, status),
			status,
			"reapply exact fixed damage");
		Require(
			workbench.Get_Composition().iNextLogicOrdinal == ordinal,
			"exact fixed damage reapply duplicated definitions");
		RequireEditorRoundtrip(workbench);
		Require(result(firstId) == exact, "fixed damage Save/Reopen changed its authoritative values");

		const auto valid = workbench.Get_Composition();
		const auto disk = ReadText(sourcePath);
		auto invalid = fixed;
		invalid.iDamageAmount = 0;
		Require(
			!workbench.Set_ColliderTriggerDamage(patternId, box(firstId), invalid, status) &&
				workbench.Get_Composition() == valid && ReadText(sourcePath) == disk,
			"zero fixed damage partially committed");
		invalid = fixed;
		invalid.iPushMs = 0;
		Require(
			!workbench.Set_ColliderTriggerDamage(patternId, box(firstId), invalid, status) &&
				workbench.Get_Composition() == valid,
			"unpaired flight values partially committed");

		auto invalidAttack = attack;
		invalidAttack.Tracking.FixedHits[0].fRiseHeightM = 0.0;
		Require(
			!workbench.Set_LogicDefinitionValues(attack.strLogicId, invalidAttack, status) &&
				workbench.Get_Composition() == valid,
			"attack push time without rise height partially committed");
		attack.Tracking.FixedHits[0].fRiseHeightM = 4.75;
		attack.Tracking.FixedHits[0].iPushMs = 1345u;
		RequireEditorStep(
			workbench.Set_LogicDefinitionValues(attack.strLogicId, attack, status),
			status,
			"edit attack rise and flight time");
		RequireEditorRoundtrip(workbench);

		const auto& values = workbench.Get_Composition().Logics;
		const auto reopenedAttack =
			ranges::find(values, attack.strLogicId, &Client::KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION::strLogicId);

		Require(
			reopenedAttack != values.end() && reopenedAttack->Tracking.FixedHits == attack.Tracking.FixedHits,
			"AttackHits riseHeightM/pushMs Save/Reopen lost exact values");
		fixed.bFixedDamage = false;
		fixed.iPercent = 17;
		RequireEditorStep(
			workbench.Set_ColliderTriggerDamage(patternId, box(firstId), fixed, status),
			status,
			"switch fixed damage back to percent");
		Require(
			result(firstId).strOutcomeKind == "MAX_HP_PERCENT_DAMAGE" && result(firstId).Outcome.iPercent == 17u &&
				result(firstId).Outcome.iDamageAmount == 0u,
			"percent switch retained forbidden fixed HP amount");
		RequireEditorRoundtrip(workbench);

		// Legacy pure contact windows retain their stable ID while adopting the explicit role.
		const auto stableWindowId = window(firstId).strOccurrenceId;
		auto legacyDocument = workbench.Get_Composition();
		auto& legacyPattern = legacyDocument.Patterns.front();
		auto legacyWindow = ranges::find(
			legacyPattern.LogicOccurrences,
			stableWindowId,
			&Client::KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE::strOccurrenceId);

		legacyWindow->strLogicId = legacyContact.strLogicId;

		const auto previousWindowCount = legacyPattern.LogicOccurrences.size();

		Require(
			WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(legacyDocument)),
			"stage legacy contact window");
		RequireEditorStep(workbench.Reload(status), status, "reload legacy contact window");
		KOUKU_COLLIDER_DAMAGE_SETTINGS plainDamage;
		plainDamage.iPercent = 11;
		RequireEditorStep(
			workbench.Set_ColliderTriggerDamage(patternId, box(firstId), plainDamage, status),
			status,
			"replace pure legacy contact with DAMAGE role");
		Require(
			window(firstId).strOccurrenceId == stableWindowId && trigger(firstId) == damageContact &&
				EditorPattern(workbench, patternId).LogicOccurrences.size() == previousWindowCount,
			"legacy contact migration changed its window ID or added a second window");
		plainDamage.bRearmOnExit = true;
		RequireEditorStep(
			workbench.Set_ColliderTriggerDamage(patternId, box(firstId), plainDamage, status),
			status,
			"create a rearming DAMAGE role");

		const auto generatedContact = trigger(firstId);

		Require(
			generatedContact.Contact.strColliderDamageContactRole == "DAMAGE" &&
				generatedContact.Contact.bRearmOnExit &&
				generatedContact.strDisplayName ==
					"\xED\x8A\xB8\xEB\xA6\xAC\xEA\xB1\xB0\x5F\xEB\x8C\x80\xEB\xAF\xB8\xEC\xA7\x80",
			"generated contact lost its explicit role or default UTF-8 display name");
		RequireEditorRoundtrip(workbench);
		Require(trigger(firstId) == generatedContact, "Save/reopen lost the generated damage role");

		// Non-damage Success and Hold ownership must not be silently replaced by an automatic contact.
		auto protectedDocument = workbench.Get_Composition();
		auto& protectedPattern = protectedDocument.Patterns.front();
		auto protectedWindow = ranges::find(
			protectedPattern.LogicOccurrences,
			stableWindowId,
			&Client::KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE::strOccurrenceId);

		protectedWindow->strLogicId = legacyContact.strLogicId;
		KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION wipe;
		wipe.strLogicId = "koukusaydon.g1.logic." + to_string(protectedDocument.iNextLogicOrdinal++);
		wipe.strDisplayName = "Independent Success mechanic";
		wipe.strLogicType = "RESULT";
		wipe.strOutcomeKind = "INSTANT_DEATH";
		protectedDocument.Logics.push_back(wipe);
		protectedWindow->OnSuccessLogicIds.push_back(wipe.strLogicId);
		Require(
			WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(protectedDocument)),
			"stage non-damage Success contact");
		RequireEditorStep(workbench.Reload(status), status, "reload non-damage Success contact");
		plainDamage.bRearmOnExit = false;
		plainDamage.iPercent = 12;
		RequireEditorStep(
			workbench.Set_ColliderTriggerDamage(patternId, box(firstId), plainDamage, status),
			status,
			"edit damage alongside an independent Success");
		Require(
			trigger(firstId) == legacyContact && window(firstId).strOccurrenceId == stableWindowId &&
				window(firstId).OnSuccessLogicIds.size() == 2u &&
				window(firstId).OnSuccessLogicIds.back() == wipe.strLogicId,
			"SetDamage replaced a contact that owns a non-damage Success");
		RequireEditorRoundtrip(workbench);
		protectedDocument = workbench.Get_Composition();
		auto& holdPattern = protectedDocument.Patterns.front();
		auto heldWindow = ranges::find(
			holdPattern.LogicOccurrences,
			stableWindowId,
			&Client::KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE::strOccurrenceId);

		heldWindow->OnSuccessLogicIds.pop_back();
		KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION hold;
		hold.strLogicId = "koukusaydon.g1.logic." + to_string(protectedDocument.iNextLogicOrdinal++);
		hold.strDisplayName = "Capture lifetime";
		hold.strLogicType = "DURATION";
		hold.strJudgementKind = "ATTACHMENT_HOLD";
		protectedDocument.Logics.push_back(hold);
		KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE holdWindow;
		holdWindow.strOccurrenceId = patternId + ".logic." + to_string(holdPattern.iNextLogicOccurrenceOrdinal++);
		holdWindow.strLogicId = hold.strLogicId;
		holdWindow.iDurationMs = 10000u;
		heldWindow->strHoldLogicOccurrenceId = holdWindow.strOccurrenceId;
		holdPattern.LogicOccurrences.push_back(holdWindow);
		Require(
			WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(protectedDocument)),
			"stage held contact");
		RequireEditorStep(workbench.Reload(status), status, "reload held contact");
		plainDamage.iPercent = 13;
		RequireEditorStep(
			workbench.Set_ColliderTriggerDamage(patternId, box(firstId), plainDamage, status),
			status,
			"edit damage without replacing Hold contact");
		Require(
			trigger(firstId) == legacyContact &&
				window(firstId).strHoldLogicOccurrenceId == holdWindow.strOccurrenceId &&
				EditorPattern(workbench, patternId).LogicOccurrences.back() == holdWindow,
			"SetDamage replaced or retimed the existing Hold mechanic");
		RequireEditorRoundtrip(workbench);
		protectedDocument = workbench.Get_Composition();
		KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION capture;
		capture.strLogicId = "koukusaydon.g1.logic." + to_string(protectedDocument.iNextLogicOrdinal++);
		capture.strDisplayName = "Actual grab";
		capture.strLogicType = "RESULT";
		capture.strOutcomeKind = "CAPTURE_PLAYER";
		capture.Attachment.strAttachmentSlot = "BOSS_LEFT_HAND";
		capture.Attachment.GripLocalOffset = {.1, .2, .3};
		protectedDocument.Logics.push_back(capture);
		auto& capturePattern = protectedDocument.Patterns.front();
		auto captureWindow = ranges::find(
			capturePattern.LogicOccurrences,
			stableWindowId,
			&Client::KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE::strOccurrenceId);

		captureWindow->OnSuccessLogicIds = {capture.strLogicId};
		Require(
			WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(protectedDocument)),
			"stage actual capture contact");
		RequireEditorStep(workbench.Reload(status), status, "reload actual capture contact");

		const auto captureBefore = workbench.Get_Composition();
		const auto captureDisk = ReadText(sourcePath);

		Require(
			!workbench.Set_ColliderTriggerDamage(patternId, box(firstId), plainDamage, status) &&
				workbench.Get_Composition() == captureBefore && ReadText(sourcePath) == captureDisk,
			"damage Apply changed an actual exclusive capture/hold mechanic");
		Require(ReadText(sourceRoot / relative) == originalSource, "focused test changed live authoring source");

		// Use the same typed commit as inline Box Detail, then save/reopen with
		// fractional card-rain settings. No UI or live authoring is involved.
		string tuningId;

		RequireEditorStep(
			workbench.Create_Logic("Duration contact tuning", "DURATION", tuningId, status),
			status,
			"create duration tuning");
		KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION tuning;
		tuning.strLogicType = "DURATION";
		tuning.strJudgementKind = "AREA_OVERLAP";
		tuning.Contact.iRepeatIntervalMs = 100u;
		RequireEditorStep(
			workbench.Set_LogicDefinitionValues(tuningId, tuning, status),
			status,
			"apply duration 100 ms pulse");

		const auto goodTuning = workbench.Get_Composition();
		tuning.Contact.iRepeatIntervalMs = 1u;
		Require(
			!workbench.Set_LogicDefinitionValues(tuningId, tuning, status) && workbench.Get_Composition() == goodTuning,
			"invalid duration tick partially committed");
		string zoneId;

		RequireEditorStep(
			workbench.Create_Logic("Exact occupant safe zone", "DURATION", zoneId, status),
			status,
			"create exact zone");

		for (const uint32_t required : {0u, 1u, 2u, 4u})
		{
			tuning = {};
			tuning.strLogicType = "DURATION";
			tuning.strJudgementKind = "INVULNERABILITY_ZONE";
			tuning.Judgement.iThreshold = required;
			RequireEditorStep(
				workbench.Set_LogicDefinitionValues(zoneId, tuning, status),
				status,
				"apply exact zone occupancy");
			RequireEditorRoundtrip(workbench);

			const auto& saved = workbench.Get_Composition().Logics;
			const auto found =
				ranges::find(saved, zoneId, &Client::KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION::strLogicId);

			Require(
				found != saved.end() && found->Judgement.iThreshold == required,
				"zone exact count changed on save/reload");
		}

		const auto validZone = workbench.Get_Composition();
		const auto validZoneDisk = ReadText(sourcePath);
		tuning.Judgement.iThreshold = 5u;
		Require(
			!workbench.Set_LogicDefinitionValues(zoneId, tuning, status) && workbench.Get_Composition() == validZone &&
				ReadText(sourcePath) == validZoneDisk,
			"invalid zone count partially changed memory or disk");
		string soldierId;

		RequireEditorStep(
			workbench.Create_Logic("Card soldier tuning", "TRIGGER", soldierId, status),
			status,
			"create soldier tuning");
		tuning = {};
		tuning.strLogicType = "TRIGGER";
		tuning.strTriggerKind = "CARD_RAIN_SOLDIERS";
		tuning.Soldiers.SoldierCounts = {2u, 0u, 5u};
		tuning.Soldiers.fSpawnRadiusMinM = 2.125;
		tuning.Soldiers.fSpawnRadiusMaxM = 6.375;
		tuning.Soldiers.iSoldierMaxHp = 69000u;
		tuning.Soldiers.iSoldierDamage = 13200u;
		RequireEditorStep(
			workbench.Set_LogicDefinitionValues(soldierId, tuning, status),
			status,
			"apply fractional soldier radius");
		RequireEditorRoundtrip(workbench);

		const auto& storedLogics = workbench.Get_Composition().Logics;
		const auto storedSoldiers =
			ranges::find(storedLogics, soldierId, &Client::KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION::strLogicId);

		Require(
			storedSoldiers != storedLogics.end() &&
				storedSoldiers->Soldiers.SoldierCounts == array<uint32_t, 3u>{2u, 0u, 5u} &&
				storedSoldiers->Soldiers.fSpawnRadiusMinM == 2.125 &&
				storedSoldiers->Soldiers.fSpawnRadiusMaxM == 6.375 &&
				storedSoldiers->Soldiers.iSoldierMaxHp == 69000u && storedSoldiers->Soldiers.iSoldierDamage == 13200u,
			"soldier count/radius/HP/damage changed during Save/Reopen");

		const auto goodSoldiers = workbench.Get_Composition();
		tuning.Soldiers.iSoldierDamage = 2000000001u;
		Require(
			!workbench.Set_LogicDefinitionValues(soldierId, tuning, status) &&
				workbench.Get_Composition() == goodSoldiers,
			"out-of-range soldier damage partially committed");
		tuning.Soldiers.iSoldierDamage = 13200u;
		tuning.strTriggerKind = "BINGO_DETONATION";
		tuning.Soldiers.SoldierCounts = {1u, 1u, 1u};
		tuning.Soldiers.fSpawnRadiusMinM = 3.0;
		tuning.Soldiers.fSpawnRadiusMaxM = 6.0;
		Require(
			!workbench.Set_LogicDefinitionValues(soldierId, tuning, status) &&
				workbench.Get_Composition() == goodSoldiers,
			"card-rain HP/damage escaped into another mechanic");

		const auto storedPulse =
			ranges::find(storedLogics, tuningId, &Client::KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION::strLogicId);

		Require(
			storedPulse != storedLogics.end() && storedPulse->Contact.iRepeatIntervalMs == 100u,
			"duration pulse changed during Save/Reopen");

		for (const char* kind : {"BOSS_TRACK_TARGET", "BINGO_DETONATION"})
		{
			tuning = {};
			tuning.strLogicType = "TRIGGER";
			tuning.strTriggerKind = kind;
			RequireEditorStep(
				workbench.Set_LogicDefinitionValues(soldierId, tuning, status),
				status,
				"apply instantaneous mechanic Trigger");
			RequireEditorRoundtrip(workbench);
		}

		tuning = {};
		tuning.strLogicType = "DURATION";
		tuning.strJudgementKind = "BINGO_COMPLETED_LINES";
		tuning.Judgement.iThreshold = 3u;
		RequireEditorStep(
			workbench.Set_LogicDefinitionValues(tuningId, tuning, status),
			status,
			"apply three completed Bingo lines");
		RequireEditorRoundtrip(workbench);

		const auto bingoValid = workbench.Get_Composition();
		tuning.Judgement.iThreshold = 11u;
		Require(
			!workbench.Set_LogicDefinitionValues(tuningId, tuning, status) && workbench.Get_Composition() == bingoValid,
			"invalid Bingo line count partially committed");
		string invulnerableId;

		RequireEditorStep(
			workbench.Create_Logic("Timed player invulnerability", "RESULT", invulnerableId, status),
			status,
			"create invulnerability Result");
		tuning = {};
		tuning.strLogicType = "RESULT";
		tuning.strOutcomeKind = "PLAYER_INVULNERABILITY";
		tuning.Outcome.iDurationMs = 30000u;
		RequireEditorStep(
			workbench.Set_LogicDefinitionValues(invulnerableId, tuning, status),
			status,
			"apply 30 second invulnerability");
		RequireEditorRoundtrip(workbench);

		// 다른 Pattern의 피해 수정도 합법적인 단일 Effect 그룹을 보존해야 한다.
		// 현재 Logic이 쓰지 않는 편집 그룹도 Save/Reload의 stable ID 계약에 포함된다.
		auto grouped = workbench.Get_Composition();
		KOUKU_SAYDON_COMPOSITION_PATTERN semantic;
		semantic.strPatternId = "KOUKUSAYDON_G1_PATTERN_" + to_string(grouped.iNextPatternOrdinal++);
		semantic.strDisplayName = "Semantic singleton groups";
		semantic.strAuthoringStatus = "DRAFT";
		semantic.strCategory = "NORMAL";
		semantic.iDurationMs = 10000u;
		semantic.strActorProfileId = pattern.strActorProfileId;
		semantic.strGateId = pattern.strGateId;
		semantic.strTargetBossPlacementId = pattern.strTargetBossPlacementId;
		KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE effect;
		effect.strResourceId = "koukusaydon.g1.presentation." + to_string(grouped.iNextPresentationResourceOrdinal++);
		effect.strDisplayName = "Semantic group Effect";
		effect.strAssetId = "contract.semantic.effect";
		effect.strResourceKind = "LEAF";
		effect.strDefaultAnchorKind = "MAP";
		grouped.PresentationResources.push_back(effect);

		const string selectedGroup = semantic.strPatternId + ".effectgroup.selected";
		const string fixedGroup = semantic.strPatternId + ".effectgroup.fixed";
		const string uiGroup = semantic.strPatternId + ".effectgroup.ui";

		for (const auto& groupId : {selectedGroup, fixedGroup, uiGroup})
		{
			KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE row;
			row.strOccurrenceId =
				semantic.strPatternId + ".presentation." + to_string(semantic.iNextPresentationOccurrenceOrdinal++);
			row.strResourceId = effect.strResourceId;
			row.Anchor.strAnchorKind = "MAP";
			row.Anchor.bFollowBoss = false;
			row.strSelectionGroupId = groupId;
			row.iStartMs = 500u;
			row.iDurationMs = 700u;
			semantic.PresentationOccurrences.push_back(row);
		}

		KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION selected;
		selected.strLogicId = "koukusaydon.g1.logic." + to_string(grouped.iNextLogicOrdinal++);
		selected.strDisplayName = "Selected group owner";
		selected.strLogicType = "TRIGGER";
		selected.strTriggerKind = "ALBION_AIRBORNE";
		selected.Airborne.strAirbornePhase = "SELECT_PLAYER";
		selected.Airborne.strAirborneTargetPositionPolicy = "SELECT";
		selected.SelectedFlight.strSelectedEffectGroupId = selectedGroup;

		auto unplaced = selected;
		unplaced.strLogicId = "koukusaydon.g1.logic." + to_string(grouped.iNextLogicOrdinal++);
		unplaced.strDisplayName = "Unplaced catalog definition";
		unplaced.SelectedFlight.strSelectedEffectGroupId = uiGroup;
		KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION fixedOwner;
		fixedOwner.strLogicId = "koukusaydon.g1.logic." + to_string(grouped.iNextLogicOrdinal++);
		fixedOwner.strDisplayName = "Disabled fixed group owner";
		fixedOwner.strLogicType = "DURATION";
		fixedOwner.strJudgementKind = "SHOWTIME_PLAYER_TARGETS";
		fixedOwner.Tracking.strFixedSelectionGroupId = fixedGroup;
		fixedOwner.Tracking.iSpawnIntervalMs = 500u;
		fixedOwner.Tracking.fFollowSpeedScale = 1.0;
		grouped.Logics.insert(grouped.Logics.end(), {selected, fixedOwner, unplaced});

		for (const auto& owner : {selected, fixedOwner})
		{
			KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE window;
			window.strOccurrenceId =
				semantic.strPatternId + ".logic." + to_string(semantic.iNextLogicOccurrenceOrdinal++);
			window.strLogicId = owner.strLogicId;
			window.iDurationMs = 2000u;
			window.bEnabled = owner.strLogicId == selected.strLogicId;
			semantic.LogicOccurrences.push_back(window);
		}

		grouped.Patterns.push_back(semantic);
		Require(
			WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(grouped)),
			"stage semantic singleton fixture");
		RequireEditorStep(workbench.Reload(status), status, "load semantic singleton fixture");

		const auto& semanticError = EditorPattern(workbench, semantic.strPatternId).strLoadError;

		RequireEditorStep(semanticError.empty(), semanticError, "semantic singleton fixture admission");
		KOUKU_COLLIDER_DAMAGE_SETTINGS vertical;
		vertical.iPercent = 10;
		vertical.fPushHeightM = 3.0;
		vertical.iPushMs = 500u;
		vertical.bPushBallistic = vertical.bForcePush = true;

		const auto singletonGeneration = workbench.Get_DraftGeneration();

		RequireEditorStep(
			workbench.Set_ColliderTriggerDamage(patternId, box(secondId), vertical, status),
			status,
			"apply unrelated vertical damage with semantic singletons");
		Require(
			workbench.Is_Dirty() && workbench.Get_DraftGeneration() == singletonGeneration + 1u,
			"semantic singleton preservation did not commit Dirty/generation");

		const auto& preservedGroups = EditorPattern(workbench, semantic.strPatternId).PresentationOccurrences;

		Require(
			preservedGroups[0].strSelectionGroupId == selectedGroup &&
				preservedGroups[1].strSelectionGroupId == fixedGroup &&
				preservedGroups[2].strSelectionGroupId == uiGroup,
			"unrelated Apply dissolved a valid one-row Effect group");
		RequireEditorRoundtrip(workbench);
		Require(
			EditorPattern(workbench, semantic.strPatternId).PresentationOccurrences[2].strSelectionGroupId == uiGroup,
			"Save/Reopen dissolved the unreferenced one-row Effect group");

		const auto singletonGood = workbench.Get_Composition();
		const auto singletonDisk = ReadText(sourcePath);
		const auto singletonSavedGeneration = workbench.Get_DraftGeneration();
		auto missingGroup = selected;
		missingGroup.SelectedFlight.strSelectedEffectGroupId += ".missing";
		Require(
			!workbench.Set_LogicDefinitionValues(selected.strLogicId, missingGroup, status) &&
				status.find("Selected Effect group is missing") != string::npos &&
				workbench.Get_Composition() == singletonGood && !workbench.Is_Dirty() &&
				workbench.Get_DraftGeneration() == singletonSavedGeneration && ReadText(sourcePath) == singletonDisk,
			"a genuinely missing semantic group committed or changed the last good source");
		Require(ReadText(sourceRoot / relative) == originalSource, "tuning contract changed live authoring source");
		cout
			<< "KoukuFixedDamageContractTests: fixed500/pure-vertical-flight/shared-Result-COW/typed-damage-contact-role/legacy-window-rewire/Hold-capture-Success-preservation/Dirty-generation/commit-reset/invalid-rollback/AttackHits-rise-time/Save-Reopen/percent-switch/semantic-singleton-ownership/one-row-Effect-group-preservation/missing-group-rollback/live-source-preservation passed\n";
		return 0;
	}
	catch (const exception& error)
	{
		cerr << "KoukuFixedDamageContractTests: FAIL: " << error.what() << '\n';
		return 1;
	}
}

// 호출 위치 · Main.cpp의 main
// 검사 조건 중 trim == untrimmed가 참인지 확인해 이 경로의 회귀를 검출한다.
int Run_KoukuSoundTimelineContractTests()
{
	try
	{
		using namespace Client;
		using ACCESS = CKoukuSaydonWorkbenchTestAccess;
		KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE trim;
		trim.iStartMs = 100u;
		trim.iDurationMs = 9000u;

		const auto untrimmed = trim;
		CKoukuSaydonActionWorkbench::Trim_PresentationWindow(trim, 3000, true, 12000u, 9000u, true);
		Require(
			trim.iStartMs == 3100u && trim.iDurationMs == 6000u && trim.Effect.iEffectSourceStartMs == 3000u &&
				trim.Sound.iSoundSourceStartMs == 0u,
			"Effect front trim restarted the source or changed Sound Source In");

		const auto trimmed = trim;
		CKoukuSaydonActionWorkbench::Trim_PresentationWindow(trim, -3000, true, 12000u, 9000u, true);
		Require(trim == untrimmed, "Effect reverse front trim did not restore the original window");
		trim = untrimmed;
		trim.iDurationMs = 4500u;
		trim.Effect.bFitEffectToDuration = true;

		const auto fitted = trim;
		CKoukuSaydonActionWorkbench::Trim_PresentationWindow(trim, 1500, true, 12000u, 9000u, true);
		Require(
			trim.iStartMs == 1600u && trim.iDurationMs == 3000u && trim.Effect.iEffectSourceStartMs == 3000u,
			"Fitted Effect front trim did not preserve the 2x source clock");
		CKoukuSaydonActionWorkbench::Trim_PresentationWindow(trim, -1500, true, 12000u, 9000u, true);
		Require(trim == fitted, "Fitted Effect reverse trim did not restore the source window");
		trim = untrimmed;
		trim.iDurationMs = 5000u;
		trim.Sound.iSoundSourceStartMs = 200u;
		trim.Effect.iFadeInMs = 20u;
		trim.Effect.iFadeOutMs = 30u;
		trim.Sound.fVolume = .4;

		const auto soundBefore = trim;
		CKoukuSaydonActionWorkbench::Trim_PresentationWindow(trim, 3000, true, 12000u, 9000u, false);
		Require(
			trim.iStartMs == 3100u && trim.iDurationMs == 2000u && trim.Sound.iSoundSourceStartMs == 3200u &&
				trim.Effect.iEffectSourceStartMs == 0u && trim.Effect.iFadeInMs == soundBefore.Effect.iFadeInMs &&
				trim.Effect.iFadeOutMs == soundBefore.Effect.iFadeOutMs &&
				trim.Sound.fVolume == soundBefore.Sound.fVolume,
			"Sound front trim changed source-independent properties");
		CKoukuSaydonActionWorkbench::Trim_PresentationWindow(trim, 10000, false, 12000u, 9000u, false);
		Require(
			trim.iDurationMs == 5800u && trim.Sound.iSoundSourceStartMs == 3200u,
			"Sound end trim escaped its source lifetime");

		const auto sourceRoot = CProjectDataRoot::Get();

		const auto scratchRoot =
			filesystem::temp_directory_path() /
			("LostArkKoukuSoundTimeline-" + to_string(GetCurrentProcessId()) + "-" + to_string(GetTickCount64()));
		SCOPED_TEST_DIRECTORY cleanup(scratchRoot);
		const auto dataRoot = scratchRoot / "Data";
		const auto relative = filesystem::path("KoukuSaydon/KoukuSaydonComposition.json");
		const auto sourcePath = dataRoot / relative;
		const auto originalSource = ReadText(sourceRoot / relative);

		for (const char* profile : {"MN_RPCT_05", "MN_RPCT_06", "MN_RPCT_07", "MN_RPCZ_00"})
		{
			const auto reference =
				filesystem::path("Animation/Reference/KoukuSaydon") / (string(profile) + ".actionreference.json");

			Require(
				CopyFixture(sourceRoot / reference, dataRoot / reference),
				"copy Sound timeline source Action reference");
		}

		KOUKU_SAYDON_COMPOSITION_DOCUMENT source;
		string status;

		RequireEditorStep(
			CKoukuSaydonCompositionDocument::Parse_Text(originalSource, source, status),
			status,
			"parse Sound timeline source");

		const auto admitted = std::find_if(source.Patterns.begin(), source.Patterns.end(), Is_LoadedPattern);

		Require(admitted != source.Patterns.end(), "Sound timeline needs an admitted actor fixture");
		KOUKU_SAYDON_COMPOSITION_PATTERN pattern;
		pattern.strPatternId = admitted->strPatternId;
		pattern.strActorProfileId = admitted->strActorProfileId;
		pattern.strGateId = admitted->strGateId;
		pattern.strTargetBossPlacementId = admitted->strTargetBossPlacementId;
		pattern.strDisplayName = "Sound timeline and Effect trim";
		pattern.strAuthoringStatus = "DRAFT";
		pattern.strCategory = "NORMAL";
		pattern.iDurationMs = 12000u;

		const auto patternId = pattern.strPatternId;
		source.Patterns.clear();
		source.Folders.clear();
		source.Bundles.clear();
		source.PlayAllPatternIds.clear();
		source.PatternFlows.clear();
		source.Logics.clear();
		source.Summons.clear();
		source.Worlds.clear();
		source.SceneProfiles.clear();
		source.PresentationResources.clear();
		KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE sound;
		sound.strResourceId = "koukusaydon.g1.presentation." + to_string(source.iNextPresentationResourceOrdinal++);
		sound.strDisplayName = "Sound timeline fixture";
		sound.eKind = KOUKU_SAYDON_PRESENTATION_KIND::SOUND;
		sound.strAssetId = "Sound/fixture.wav";
		sound.iDurationMs = 9000u;

		auto effect = sound;
		effect.strResourceId = "koukusaydon.g1.presentation." + to_string(source.iNextPresentationResourceOrdinal++);
		effect.strDisplayName = "Effect trim fixture";
		effect.eKind = KOUKU_SAYDON_PRESENTATION_KIND::EFFECT;
		effect.strAssetId = "effect.timeline.fixture";
		effect.strResourceKind = "V1_EFFECT";

		auto collider = sound;
		collider.strResourceId = "koukusaydon.g1.presentation." + to_string(source.iNextPresentationResourceOrdinal++);
		collider.strDisplayName = "Collider move fixture";
		collider.eKind = KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER;
		collider.strAssetId.clear();
		source.PresentationResources = {sound, effect, collider};
		vector<string> soundIds, colliderIds;

		// 판단 1. 사운드 occurrence를 여러 개 만들어 타임라인에서 선택·수정한 소리가 다른 소리의 시간이나 ID를 덮지 않는지 비교한다.
		for (unsigned i = 0u; i < 3u; ++i)
		{
			KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE box;
			box.strOccurrenceId =
				patternId + ".presentation." + to_string(pattern.iNextPresentationOccurrenceOrdinal++);
			box.strResourceId = sound.strResourceId;
			box.iStartMs = 1000u + i * 1500u;
			box.iDurationMs = 500u + i * 100u;
			box.Sound.iSoundSourceStartMs = 100u + i * 200u;
			box.Effect.iFadeInMs = 20u;
			box.Effect.iFadeOutMs = 30u;
			box.Sound.fVolume = .2 + i * .2;

			if (i == 1u)
			{
				box.Anchor.strAnchorKind = "MAP";
				box.Anchor.bFollowBoss = false;
			}

			soundIds.push_back(box.strOccurrenceId);
			pattern.PresentationOccurrences.push_back(box);
		}

		auto effectBox = trimmed;
		effectBox.strOccurrenceId =
			patternId + ".presentation." + to_string(pattern.iNextPresentationOccurrenceOrdinal++);
		effectBox.strResourceId = effect.strResourceId;

		const auto effectId = effectBox.strOccurrenceId;
		pattern.PresentationOccurrences.push_back(effectBox);
		KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION contact;
		contact.strLogicId = "koukusaydon.g1.logic." + to_string(source.iNextLogicOrdinal++);
		contact.strDisplayName = "Collider contact fixture";
		contact.strLogicType = "TRIGGER";
		contact.strTriggerKind = "ENTER_AREA";
		contact.Contact.iRepeatIntervalMs = 200u;
		KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION damage;
		damage.strLogicId = "koukusaydon.g1.logic." + to_string(source.iNextLogicOrdinal++);
		damage.strDisplayName = "Collider damage fixture";
		damage.strLogicType = "RESULT";
		damage.strOutcomeKind = "MAX_HP_PERCENT_DAMAGE";
		damage.Outcome.iPercent = 7u;
		source.Logics = {contact, damage};
		KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE contactBox;
		contactBox.strOccurrenceId = patternId + ".logic." + to_string(pattern.iNextLogicOccurrenceOrdinal++);
		contactBox.strLogicId = contact.strLogicId;
		contactBox.iStartMs = 1200u;
		contactBox.iDurationMs = 400u;
		contactBox.OnSuccessLogicIds = {damage.strLogicId};
		pattern.LogicOccurrences = {contactBox};

		for (unsigned i = 0u; i < 2u; ++i)
		{
			KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE box;
			box.strOccurrenceId =
				patternId + ".presentation." + to_string(pattern.iNextPresentationOccurrenceOrdinal++);
			box.strResourceId = collider.strResourceId;
			box.iStartMs = contactBox.iStartMs;
			box.iDurationMs = contactBox.iDurationMs;
			box.Anchor.strLogicOccurrenceId = contactBox.strOccurrenceId;
			box.Transform.PositionOffset[0] = double(i);
			colliderIds.push_back(box.strOccurrenceId);
			pattern.PresentationOccurrences.push_back(box);
		}

		source.Patterns.push_back(pattern);
		Require(
			WriteText(sourcePath, CKoukuSaydonCompositionDocument::Serialize(source)),
			"write isolated Sound timeline fixture");
		SCOPED_ENVIRONMENT_VARIABLE environment(L"LOSTARK_PROJECT_DATA_ROOT");

		Require(environment.Set(dataRoot), "select isolated Sound timeline root");
		CKoukuCompositionWorkbench workbenchHost;
		auto& workbench = workbenchHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);

		RequireEditorStep(workbench.Reload(status), status, "load Sound timeline fixture");
		RequireEditorStep(workbench.Select_PatternById(patternId, status), status, "select Sound timeline Pattern");

		const auto box = [&](const string& id)
		{
			const auto& owner = EditorPattern(workbench, patternId);
			const auto found = ranges::find(
				owner.PresentationOccurrences,
				id,
				&Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE::strOccurrenceId);

			Require(found != owner.PresentationOccurrences.end(), "timeline fixture box disappeared");
			return *found;
		};
		const auto verifyMove = [&](const int64_t requested, const int64_t expected)
		{
			const auto before = EditorPattern(workbench, patternId);
			const auto selected = ACCESS::SelectedBoxes(workbench);

			RequireEditorStep(
				ACCESS::Move(workbench, patternId, selected, requested, workbench.Get_DraftGeneration(), status),
				status,
				"move native timeline selection");

			for (auto old : before.PresentationOccurrences)
			{
				if (std::find(selected.begin(), selected.end(), old.strOccurrenceId) != selected.end())
				{
					old.iStartMs = static_cast<uint32_t>(int64_t(old.iStartMs) + expected);
				}

				Require(
					box(old.strOccurrenceId) == old,
					"timeline body move changed duration, source-in, fade, volume, anchor or unselected row");
			}
		};
		const auto initial = workbench.Get_Composition();

		Require(
			!workbench.Set_SoundSelectionGroup(patternId, {soundIds.front()}, true, status) &&
				workbench.Get_Composition() == initial,
			"singleton Sound group partially committed");
		ACCESS::Select(workbench, soundIds[0], false);
		ACCESS::Select(workbench, soundIds[1], true);
		ACCESS::Select(workbench, soundIds[2], true);
		Require(ACCESS::SelectedBoxes(workbench) == soundIds, "Sound Ctrl/Shift selection lost boxes");
		RequireEditorStep(
			workbench.Set_SoundSelectionGroup(patternId, soundIds, true, status),
			status,
			"group selected Sounds");

		const auto groupId = box(soundIds.front()).strSelectionGroupId;

		Require(!groupId.empty(), "Sound selection group ID is missing");

		for (size_t i = 0u; i < soundIds.size(); ++i)
		{
			auto expected = pattern.PresentationOccurrences[i];
			expected.strSelectionGroupId = groupId;
			Require(box(soundIds[i]) == expected, "Sound Set Group changed an anchor, clock or source property");
		}

		ACCESS::Select(workbench, soundIds.front(), false);
		Require(
			ACCESS::SelectedBoxes(workbench).size() == soundIds.size(),
			"one Sound group click did not expand all members");

		const auto staleGeneration = workbench.Get_DraftGeneration();

		verifyMove(400, 400);

		const auto moved = workbench.Get_Composition();

		Require(
			!ACCESS::Move(workbench, patternId, ACCESS::SelectedBoxes(workbench), 10, staleGeneration, status) &&
				workbench.Get_Composition() == moved,
			"stale Sound drag generation partially committed");
		verifyMove(-100000, -1400);
		verifyMove(100000, 8300);
		verifyMove(-6000, -6000);
		ACCESS::Select(workbench, effectId, true);
		Require(ACCESS::SelectedBoxes(workbench).size() == 4u, "mixed Effect/Sound selection lost the Sound group");

		const auto mixed = workbench.Get_Composition();

		Require(
			!workbench.Set_SoundSelectionGroup(patternId, ACCESS::SelectedBoxes(workbench), true, status) &&
				workbench.Get_Composition() == mixed,
			"mixed permanent Sound group partially committed");
		verifyMove(500, 500);
		ACCESS::Select(workbench, soundIds[1], true);
		Require(
			ACCESS::SelectedBoxes(workbench) == vector<string>{effectId},
			"Ctrl-toggle did not remove the whole Sound group");
		ACCESS::Select(workbench, soundIds[2], true);
		Require(ACCESS::SelectedBoxes(workbench).size() == 4u, "Ctrl-toggle did not restore the whole Sound group");
		RequireEditorRoundtrip(workbench);
		Require(
			box(effectId).Effect.iEffectSourceStartMs == 3000u && box(effectId).iDurationMs == 6000u,
			"Effect trimmed source window was lost during Save/reopen");
		ACCESS::Select(workbench, soundIds.front(), false);
		Require(ACCESS::SelectedBoxes(workbench).size() == 3u, "reopened Sound group did not expand");
		RequireEditorStep(
			workbench.Set_SoundSelectionGroup(patternId, {soundIds.front()}, false, status),
			status,
			"ungroup all Sound members");

		for (const auto& id : soundIds)
		{
			Require(box(id).strSelectionGroupId.empty(), "Sound Ungroup left a member grouped");
		}

		ACCESS::Select(workbench, soundIds.front(), false);
		Require(
			ACCESS::SelectedBoxes(workbench) == vector<string>{soundIds.front()},
			"ungrouped Sound selection still expands");
		RequireEditorStep(
			workbench.Set_ColliderSelectionGroup(patternId, colliderIds, true, status),
			status,
			"group linked Collider regression rows");
		ACCESS::Select(workbench, colliderIds.front(), false);
		verifyMove(300, 300);
		Require(
			EditorPattern(workbench, patternId).LogicOccurrences.front().iStartMs == contactBox.iStartMs + 300u,
			"Collider group drag did not move its shared Logic window exactly once");
		// 서로 다른 lane의 완전한 그룹을 함께 옮길 때 공유 Logic은 한 번만 이동한다.
		RequireEditorStep(
			workbench.Set_EffectSelectionGroup(patternId, {effectId}, true, status),
			status,
			"group one mixed-selection Effect");
		RequireEditorStep(
			workbench.Set_SoundSelectionGroup(patternId, soundIds, true, status),
			status,
			"regroup mixed-selection Sounds");
		ACCESS::Select(workbench, colliderIds.front(), false);
		ACCESS::Select(workbench, effectId, true);
		ACCESS::Select(workbench, soundIds.front(), true);
		Require(
			ACCESS::SelectedBoxes(workbench).size() == 6u,
			"mixed Collider/Effect/Sound selection lost a complete group");

		const auto mixedIds = ACCESS::SelectedBoxes(workbench);

		verifyMove(100, 100);
		Require(
			ACCESS::SelectedBoxes(workbench) == mixedIds &&
				EditorPattern(workbench, patternId).LogicOccurrences.front().iStartMs == contactBox.iStartMs + 400u,
			"mixed groups lost selection or moved the shared Logic more than once");
		RequireEditorRoundtrip(workbench);

		const auto colliderMixed = workbench.Get_Composition();
		auto incompleteIds = mixedIds;
		incompleteIds.erase(std::find(incompleteIds.begin(), incompleteIds.end(), colliderIds.back()));
		Require(
			!ACCESS::Move(workbench, patternId, incompleteIds, 100, workbench.Get_DraftGeneration(), status) &&
				workbench.Get_Composition() == colliderMixed,
			"incomplete Collider group moved a shared Logic outside the selection");

		auto invalid = box(effectId);
		invalid.Effect.iEffectSourceStartMs = effect.iDurationMs;
		Require(
			!workbench.Set_PresentationBox(patternId, invalid, status) && workbench.Get_Composition() == colliderMixed,
			"Effect Source In at source end partially committed");
		invalid = box(soundIds.front());
		invalid.Effect.iEffectSourceStartMs = 1u;
		Require(
			!workbench.Set_PresentationBox(patternId, invalid, status) && workbench.Get_Composition() == colliderMixed,
			"Sound accepted an Effect source clock");

		auto clocked = box(effectId);
		clocked.Effect.iEffectSourceStartMs = 0u;
		clocked.Anchor.strAnchorKind = "MAP";
		clocked.Anchor.bFollowBoss = false;
		clocked.Effect.EffectSourceTimeKeys = {{0., 0.}, {2000., 1000.}, {6000., 5000.}};
		RequireEditorStep(
			workbench.Set_PresentationBox(patternId, clocked, status),
			status,
			"apply original scene source clock");
		Require(
			clocked.Effect_SourceTimeMs(1000.) == 500. && clocked.Effect_SourceTimeMs(3000.) == 2000. &&
				clocked.Effect_SourceTimeMs(9000.) == 5000. && clocked.Effect_ElapsedTimeMs(500.) == 1000. &&
				clocked.Effect_ElapsedTimeMs(-500.) == -1000. && clocked.Effect_ElapsedTimeMs(6000.) == 7000.,
			"Original Effect clock sampling/inverse capture boundary is incorrect");
		RequireEditorRoundtrip(workbench);
		Require(box(effectId) == clocked, "Original source clock changed during native Save/reopen");

		const auto beforeClockTrim = clocked;
		CKoukuSaydonActionWorkbench::Trim_PresentationWindow(clocked, 1000, true, 12000u, effect.iDurationMs, true);
		Require(
			clocked.iStartMs == beforeClockTrim.iStartMs + 1000u && clocked.iDurationMs == 5000u &&
				clocked.Effect_SourceTimeMs(0.) == 500. && clocked.Effect_SourceTimeMs(2000.) == 2000.,
			"Original clock front trim restarted particles or lost source slope");
		CKoukuSaydonActionWorkbench::Trim_PresentationWindow(clocked, -1000, false, 12000u, effect.iDurationMs, true);
		Require(
			clocked.iDurationMs == 4000u && clocked.Effect_SourceTimeMs(4000.) == 4000. &&
				clocked.Has_ValidEffectSourceTimeKeys(effect.iDurationMs),
			"Original clock end trim lost source endpoint");
		RequireEditorStep(
			workbench.Set_PresentationBox(patternId, clocked, status),
			status,
			"apply trimmed source clock");

		const auto clockGood = workbench.Get_Composition();

		for (unsigned malformed = 0; malformed < 6; ++malformed)
		{
			invalid = clocked;

			if (malformed == 0)
			{
				invalid.Effect.EffectSourceTimeKeys[1][0] = 0.;
			}

			if (malformed == 1)
			{
				invalid.Effect.EffectSourceTimeKeys.back()[1] = effect.iDurationMs + 1.;
			}

			if (malformed == 2)
			{
				invalid.iDurationMs += 1;
			}

			if (malformed == 3)
			{
				invalid.Anchor.bFollowBoss = true;
			}

			if (malformed == 4)
			{
				invalid.Effect.iEffectSourceStartMs = 1;
			}

			if (malformed == 5)
			{
				invalid.Effect.bFitEffectToDuration = true;
			}

			Require(
				!workbench.Set_PresentationBox(patternId, invalid, status) && workbench.Get_Composition() == clockGood,
				"Malformed original scene clock changed previous native draft");
		}

		RequireEditorRoundtrip(workbench);
		Require(box(effectId) == clocked, "Trimmed original clock changed during native Save/reopen");
		Require(
			ReadText(sourceRoot / relative) == originalSource,
			"Sound timeline fixture changed live authoring source");
		cout
			<< "KoukuSoundTimelineContractTests: Sound group/select/toggle/ungroup, mixed Effect+Sound move, boundary clamps, stale rollback, Collider Logic closure, Effect/Sound trim, fitted source clock and Save/reopen PASS\n";
		return 0;
	}
	catch (const exception& error)
	{
		cerr << "KoukuSoundTimelineContractTests: FAIL: " << error.what() << '\n';
		return 1;
	}
}

static bool Has_LoadedLogicOccurrences(const Client::KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	return pattern.strLoadError.empty() && !pattern.LogicOccurrences.empty();
}

// 실제 쿠크 저작본의 모든 Pattern을 공용 시퀀서의 시간축 모델로 옮겨, 원본 occurrence와 박스가 1:1로 대응하는지 검사한다.
// Stage 시각·Stage 안 Animation 절대 시각·Logic 결과 칸·Presentation 종류별 트랙·카테고리 지원 트랙과
// 선택만 바뀌면 문서 세대를 올리지 않는 캐시 계약을 함께 확인한다. 문서와 저장 파일은 바꾸지 않는다.
// 호출 위치 · Main.cpp의 main
// 검사 조건 중 timeline.strItemId == pattern.strPatternId가 참인지 확인해 이 경로의 회귀를 검출한다.
int Run_KoukuCompositionTimelineContractTests()
{
	try
	{
		using namespace Client;
		using ACCESS = CKoukuSaydonWorkbenchTestAccess;
		CKoukuCompositionWorkbench workbenchHost;
		auto& workbench = workbenchHost.Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);
		string status;

		RequireEditorStep(workbench.Reload(status), status, "load KoukuSaydon composition");

		const KOUKU_SAYDON_COMPOSITION_DOCUMENT document = workbench.Get_Composition();

		const auto findBox = [](const COMPOSITION_TIMELINE& timeline, const string& id) -> const COMPOSITION_BOX*
		{
			const auto found = ranges::find(timeline.Boxes, id, &Client::COMPOSITION_BOX::strBoxId);

			return found == timeline.Boxes.end() ? nullptr : &*found;
		};
		const auto presentationTrack = [](const KOUKU_SAYDON_PRESENTATION_KIND kind)
		{
			switch (kind)
			{
			case KOUKU_SAYDON_PRESENTATION_KIND::EFFECT:
				return COMPOSITION_TRACK::EFFECT;
			case KOUKU_SAYDON_PRESENTATION_KIND::SOUND:
				return COMPOSITION_TRACK::SOUND;
			case KOUKU_SAYDON_PRESENTATION_KIND::CAMERA:
				return COMPOSITION_TRACK::CAMERA;
			case KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER:
				return COMPOSITION_TRACK::COLLIDER;
			case KOUKU_SAYDON_PRESENTATION_KIND::LIGHT:
				return COMPOSITION_TRACK::LIGHT;
			case KOUKU_SAYDON_PRESENTATION_KIND::WORLD:
				return COMPOSITION_TRACK::WORLD;
			case KOUKU_SAYDON_PRESENTATION_KIND::SCENE_PROFILE:
				return COMPOSITION_TRACK::SCENE_PROFILE;
			case KOUKU_SAYDON_PRESENTATION_KIND::SUBTITLE:
				return COMPOSITION_TRACK::SUBTITLE;
			}

			return COMPOSITION_TRACK::EFFECT;
		};

		size_t patternCount = 0u, stageCount = 0u, boxCount = 0u, logicCount = 0u, presentationCount = 0u;
		array<size_t, COMPOSITION_TRACK_COUNT> trackCounts{};

		for (const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern : document.Patterns)
		{
			if (!pattern.strLoadError.empty())
			{
				continue;
			}

			const COMPOSITION_TIMELINE& timeline = ACCESS::BuildCompositionTimeline(workbench, pattern);
			const string context = "Pattern " + pattern.strPatternId + ": ";

			Require(timeline.strItemId == pattern.strPatternId, (context + "timeline item is another Pattern").c_str());
			Require(timeline.Stages.size() == pattern.Stages.size(), (context + "Stage count differs").c_str());

			// 박스 ID는 한 시간축 안에서 유일하다. 카테고리는 실린 모든 트랙을 지원해야 한다.
			set<string> ids;
			const uint32_t trackMask = Get_CompositionCategoryInfo(timeline.eCategory).iTrackMask;

			for (const COMPOSITION_BOX& box : timeline.Boxes)
			{
				Require(ids.insert(box.strBoxId).second, (context + "duplicate box ID " + box.strBoxId).c_str());
				Require(
					0u != (trackMask & Get_CompositionTrackBit(box.eTrack)),
					(context + "box on a track the category does not list: " + box.strBoxId).c_str());
				++trackCounts[static_cast<size_t>(box.eTrack)];
			}

			// Stage 시작은 앞 Stage 길이의 합이고 Stage 안 Animation은 Stage 시작 + offset이다.
			uint32_t stageStartMs = 0u;

			for (size_t index = 0u; index < pattern.Stages.size(); ++index)
			{
				const KOUKU_SAYDON_COMPOSITION_STAGE& stage = pattern.Stages[index];

				Require(
					timeline.Stages[index].strStageId == stage.strStageId &&
						timeline.Stages[index].iStartMs == stageStartMs &&
						timeline.Stages[index].iDurationMs == stage.iDurationMs,
					(context + "Stage clock differs").c_str());

				for (const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& occurrence : stage.AnimationOccurrences)
				{
					const COMPOSITION_BOX* box = findBox(timeline, occurrence.strOccurrenceId);

					Require(
						nullptr != box && box->eTrack == COMPOSITION_TRACK::ANIMATION &&
							box->strStageId == stage.strStageId &&
							box->iStartMs == stageStartMs + occurrence.iStartOffsetMs &&
							box->iDurationMs == occurrence.iPlayMs,
						(context + "Animation box clock differs: " + occurrence.strOccurrenceId).c_str());
				}

				stageStartMs += stage.iDurationMs;
			}

			stageCount += pattern.Stages.size();

			// Logic: 시각과 결과 칸(Success·Fail·Timeout의 RESULT Logic ID)이 그대로 실린다.
			for (const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE& occurrence : pattern.LogicOccurrences)
			{
				const COMPOSITION_BOX* box = findBox(timeline, occurrence.strOccurrenceId);

				Require(
					nullptr != box && box->eTrack == COMPOSITION_TRACK::LOGIC &&
						box->strResourceId == occurrence.strLogicId && box->iStartMs == occurrence.iStartMs &&
						box->iDurationMs == occurrence.iDurationMs &&
						box->Results.SuccessResultIds == occurrence.OnSuccessLogicIds &&
						box->Results.FailResultIds == occurrence.OnFailLogicIds &&
						box->Results.TimeoutResultIds == occurrence.OnTimeoutLogicIds &&
						(occurrence.bEnabled == (0u == (box->iFlags & COMPOSITION_BOX_DISABLED))),
					(context + "Logic box differs: " + occurrence.strOccurrenceId).c_str());
			}

			logicCount += pattern.LogicOccurrences.size();

			// Pattern 기준 시각을 쓰는 나머지 행
			const auto requireTimed =
				[&](const string& id, const COMPOSITION_TRACK track, const uint32_t start, const uint32_t duration)
			{
				const COMPOSITION_BOX* box = findBox(timeline, id);

				Require(
					nullptr != box && box->eTrack == track && box->iStartMs == start && box->iDurationMs == duration,
					(context + "timed box differs: " + id).c_str());
			};

			for (const auto& occurrence : pattern.SummonOccurrences)
			{
				requireTimed(
					occurrence.strOccurrenceId,
					COMPOSITION_TRACK::SUMMON,
					occurrence.iStartMs,
					occurrence.iDurationMs);
			}

			for (const auto& occurrence : pattern.WorldOccurrences)
			{
				requireTimed(
					occurrence.strOccurrenceId,
					COMPOSITION_TRACK::WORLD,
					occurrence.iStartMs,
					occurrence.iDurationMs);
			}

			for (const auto& occurrence : pattern.SceneProfileOccurrences)
			{
				requireTimed(
					occurrence.strOccurrenceId,
					COMPOSITION_TRACK::SCENE_PROFILE,
					occurrence.iStartMs,
					occurrence.iDurationMs);
			}

			for (const auto& occurrence : pattern.PatternOccurrences)
			{
				requireTimed(
					occurrence.strOccurrenceId,
					COMPOSITION_TRACK::PATTERN,
					occurrence.iStartMs,
					occurrence.iDurationMs);
			}

			// 판단 1. Presentation: 공유 리소스 종류가 트랙을 정한다. 리소스를 찾지 못한 occurrence는 싣지 않는다.
			for (const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& occurrence : pattern.PresentationOccurrences)
			{
				const auto resource = ranges::find(
					document.PresentationResources,
					occurrence.strResourceId,
					&Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE::strResourceId);
				const COMPOSITION_BOX* box = findBox(timeline, occurrence.strOccurrenceId);

				if (resource == document.PresentationResources.end())
				{
					Require(
						nullptr == box,
						(context + "Presentation without a resource was drawn: " + occurrence.strOccurrenceId).c_str());
					continue;
				}

				Require(
					nullptr != box && box->eTrack == presentationTrack(resource->eKind) &&
						box->strResourceId == occurrence.strResourceId && box->iStartMs == occurrence.iStartMs &&
						box->iDurationMs == occurrence.iDurationMs &&
						box->strGroupId == occurrence.strSelectionGroupId &&
						box->strLinkedBoxId == occurrence.Anchor.strLogicOccurrenceId,
					(context + "Presentation box differs: " + occurrence.strOccurrenceId).c_str());
				++presentationCount;
			}

			boxCount += timeline.Boxes.size();
			++patternCount;
		}

		Require(patternCount > 0u, "no admitted KoukuSaydon Pattern was available");

		// 선택만 바뀌면 문서 세대를 올리지 않고 선택 플래그만 다시 칠한다. 같은 입력이면 다시 만들지 않는다.
		const auto withLogic =
			std::find_if(document.Patterns.begin(), document.Patterns.end(), Has_LoadedLogicOccurrences);

		Require(withLogic != document.Patterns.end(), "no admitted Pattern with a Logic box");
		(void)ACCESS::BuildCompositionTimeline(workbench, *withLogic);

		const uint64_t revision = ACCESS::CompositionDocumentRevision(workbench);
		(void)ACCESS::BuildCompositionTimeline(workbench, *withLogic);
		Require(
			ACCESS::CompositionDocumentRevision(workbench) == revision,
			"an unchanged Pattern rebuilt its document revision");

		const string logicId = withLogic->LogicOccurrences.front().strOccurrenceId;
		ACCESS::Select(workbench, logicId, false);

		const COMPOSITION_TIMELINE& selected = ACCESS::BuildCompositionTimeline(workbench, *withLogic);
		const COMPOSITION_BOX* selectedBox = findBox(selected, logicId);

		Require(
			ACCESS::CompositionDocumentRevision(workbench) == revision && nullptr != selectedBox &&
				0u != (selectedBox->iFlags & COMPOSITION_BOX_SELECTED),
			"selection change rebuilt the document revision or lost the selected flag");

		cout << "KoukuCompositionTimelineContractTests: " << patternCount << " Patterns, " << stageCount << " Stages, "
			 << boxCount << " boxes (" << logicCount << " Logic, " << presentationCount << " Presentation; Animation "
			 << trackCounts[static_cast<size_t>(COMPOSITION_TRACK::ANIMATION)] << ", Effect "
			 << trackCounts[static_cast<size_t>(COMPOSITION_TRACK::EFFECT)] << ", Sound "
			 << trackCounts[static_cast<size_t>(COMPOSITION_TRACK::SOUND)] << ", Collider "
			 << trackCounts[static_cast<size_t>(COMPOSITION_TRACK::COLLIDER)] << ", Camera "
			 << trackCounts[static_cast<size_t>(COMPOSITION_TRACK::CAMERA)]
			 << ") mapped to common tracks and selection-only rebuild PASS\n";
		return 0;
	}
	catch (const exception& error)
	{
		cerr << "KoukuCompositionTimelineContractTests: FAIL: " << error.what() << '\n';
		return 1;
	}
}
