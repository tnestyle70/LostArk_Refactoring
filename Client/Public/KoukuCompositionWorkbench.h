#pragma once

#include "DeveloperToolCommands.h"
#include "Client_Defines.h"
#include "KoukuCinematicAnimationCatalog.h"
#include "KoukuCompositionResources.h"

NS_BEGIN(Client)
class CKoukuCompositionEditor;
using CKoukuSaydonActionWorkbench = CKoukuCompositionEditor;
class CWorldSequenceDocument;
struct KOUKU_SAYDON_COMPOSITION_PATTERN;
struct KOUKU_SAYDON_WORLD_PLACEMENT;
struct KOUKU_WORLD_ANIMATION_EDIT;
struct KOUKU_WORLD_SEQUENCE_RESOURCE;
struct COMPOSITION_SEQUENCER_FRAME;
struct COMPOSITION_SEQUENCER_EDIT;
struct ANIMATION_MODEL_TARGET_VIEW;
enum class ANIMATION_BONE_TARGET : uint8_t;
enum class COMPOSITION_WORKBENCH_PANE : uint8_t;

// 같은 편집 형식을 쓰는 두 저작 파일의 수명과 파일 선택을 구분한다.
enum class KOUKU_COMPOSITION_WORKSPACE : uint8_t
{
	PATTERN,
	SEQUENCE
};

// 시퀀서와 MapTool은 같은 문서 편집기를 빌린다. 두 문서를 동시에 참조할 수 있으므로
// 프레임을 그릴 때마다 대상 문서를 인자로 받고 작업 중인 문서를 전역 선택값으로 두지 않는다.
class CKoukuCompositionWorkbench final
{
public:
	CKoukuCompositionWorkbench& operator=(const CKoukuCompositionWorkbench&) = delete;
	CKoukuCompositionWorkbench();
	CKoukuCompositionWorkbench(const CKoukuCompositionWorkbench&) = delete;
	~CKoukuCompositionWorkbench();

	CKoukuCompositionEditor& Open_Document(KOUKU_COMPOSITION_WORKSPACE workspace);
	CKoukuCompositionEditor* Find_Document(KOUKU_COMPOSITION_WORKSPACE workspace) const noexcept;
	void Close_Document(KOUKU_COMPOSITION_WORKSPACE workspace);

	// Resources 갱신 시 한 번 호출한다. 열린 문서의 검색 결과만 비우고 초안과 이력은 유지한다.
	const KOUKU_COMPOSITION_RESOURCES& Resources() const noexcept
	{
		return m_Resources;
	}
	void Set_PresentationResources(
		vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE> resources, string status, vector<string> profileIds);
	void Set_AnimationResources(
		vector<COMPOSITION_ANIMATION_RESOURCE> clips,
		string clipStatus,
		vector<COMPOSITION_ANIMATION_SEQUENCE_RESOURCE> sequences,
		string sequenceStatus,
		bool sequencesLoaded);

	using WORLD_HISTORY_DOCUMENT = shared_ptr<const CWorldSequenceDocument>;
	using WORLD_PLACEMENT = function<bool(KOUKU_SAYDON_WORLD_PLACEMENT&, string&)>;

	// 두 문서의 모델, 미리보기와 월드 편집 이력은 같은 개발 도구가 관리한다.
	void Set_AuthoringCommands(ISequencerAuthoringCommands& commands)
	{
		m_pAuthoring = &commands;
	}
	void Set_WorldPlacementResolver(WORLD_PLACEMENT resolver);
	void Set_WorldSequenceResources(vector<KOUKU_WORLD_SEQUENCE_RESOURCE> resources, string status);

private:
	friend class CKoukuCompositionEditor;
	void Set_ResolvedV1Duration(const string& assetId, uint32_t durationMs);
	void Begin_Frame(CKoukuCompositionEditor& document);
	void Render_Pane(CKoukuCompositionEditor& document, COMPOSITION_WORKBENCH_PANE pane);
	void End_Frame(CKoukuCompositionEditor& document);
	void Draw_Timeline(
		CKoukuCompositionEditor& document, const COMPOSITION_SEQUENCER_FRAME& frame, const string& patternId);
	// 시네마틱 목록은 설치 리소스에서 읽는다. 검색·선택·Append 대상은 각 문서가 소유한다.
	const vector<KOUKU_CINEMATIC_ANIMATION_GROUP>& Cinematic_Groups();
	KOUKU_COMPOSITION_RESOURCES m_Resources;

	// 각 문서의 시간축은 목록의 세대가 달라지면 자기 World 행 배치를 다시 만든다.
	vector<KOUKU_WORLD_SEQUENCE_RESOURCE> m_WorldSequenceResources;
	string m_strWorldSequenceResourceStatus;
	uint64_t m_iWorldSequenceResourceGeneration = 0;
	ISequencerAuthoringCommands* m_pAuthoring = nullptr;
	WORLD_PLACEMENT m_WorldPlacementResolver;
	vector<KOUKU_CINEMATIC_ANIMATION_GROUP> m_CinematicGroups;
	string m_strCinematicStatus;
	bool m_bCinematicCatalogLoaded = false;
	// 그리는 호출 동안 로컬로 옮겨 둔다. 다른 창이 다음에 그릴 때 할당한 공간을 재사용한다.
	vector<COMPOSITION_SEQUENCER_EDIT> m_TimelineEdits;

	// 문서가 공통 서비스보다 먼저 소멸하도록 마지막에 선언한다. 열 때만 큰 편집 상태를 만든다.
	unique_ptr<CKoukuCompositionEditor> m_Pattern;
	unique_ptr<CKoukuCompositionEditor> m_Sequence;

};
NS_END
