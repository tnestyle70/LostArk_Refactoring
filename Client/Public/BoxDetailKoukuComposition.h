#pragma once

#include "Client_StdDefines.h"
#include "KoukuSaydonActionWorkbench_ColliderState.h"
#include "KoukuPresentationData.h"

NS_BEGIN(Client)

class CKoukuCompositionEditor;
struct KOUKU_SAYDON_COMPOSITION_DOCUMENT;
struct KOUKU_SAYDON_COMPOSITION_PATTERN;

// 문서 하나의 Box Detail 입력이다. 행은 stable ID로 찾고, ImGui 프레임 사이에는 값만 소유한다.
// 문서가 교체되거나 선택이 바뀌면 이전 Apply는 실행할 수 없다.
class CBoxDetailKoukuComposition final
{
	friend class CKoukuCompositionEditor;
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS) || defined(LOSTARK_VALTAN_AUDITION_SERVICE_HARNESS)
	friend struct CKoukuSaydonWorkbenchTestAccess;
#endif
public:
	// 시퀀서와 독립 창이 같은 진입점으로 계층, 복수 선택, 단일 트랙 순서대로 상세를 한 번 그린다.
	void Render(CKoukuCompositionEditor& editor);

private:
	// 선택한 행이 Collider이면 전용 화면을 소비한다. 나머지 트랙은 호출자가 계속 그린다.
	bool Render_SelectedCollider(
		CKoukuCompositionEditor& editor, const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, const string& occurrenceId);

	// 선택·세대와 표시값을 연결한다. 선택 후 Apply까지 문서 행의 주소를 저장하지 않는다.
	void Bind_Collider(
		const CKoukuCompositionEditor& editor,
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& box);
	// Commit 전후에 표시 중인 한 박스와 그 Logic·결과 정의만 비교한다. 다른 박스의 편집 입력은 보존한다.
	bool Has_SameColliderSource(
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& previous, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& next) const;
	void Invalidate_ColliderBinding();
	bool Apply_Collider(CKoukuCompositionEditor& editor, string& status);
	void Render_Collider(
		CKoukuCompositionEditor& editor,
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& box,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& definition);

	void Preview_Geometry(CKoukuCompositionEditor& editor, const string& patternId);
	bool Render_Motion(
		CKoukuCompositionEditor& editor,
		const string& patternId,
		const string& occurrenceId,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& definition);
	void Render_ContactPolicy(const CKoukuCompositionEditor& editor);
	bool Render_LogicConnection(
		CKoukuCompositionEditor& editor,
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& selected,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& definition);

	// 일반 Presentation과 Collider가 같은 배치 입력을 쓴다. 미리보기·저장 시 placement만 따로 동기화한다.
	KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE m_PresentationEdit;
	KOUKU_COLLIDER_PANEL_STATE m_Collider;
	string m_strPatternId;
	uint64_t m_iGeneration = 0;
};
NS_END
