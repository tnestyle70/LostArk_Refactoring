#pragma once

#include "Client_StdDefines.h"

// 이펙트·캐릭터·보스·월드 오브젝트·시퀀스·무비가 같은 시퀀서로 보이도록 카테고리·트랙·Stage·박스·시간축의 공통 모델을 정의한다.

#include "Engine_Macro.h"
#include "CompositionWorkbenchTypes.h"

NS_BEGIN(Client)

// 게시할 때 이 행이 가는 곳이다. SERVER는 판정, CLIENT는 표현, BOTH는 양쪽이 같은 시계를 읽는다.
enum class COMPOSITION_TRACK_SIDE : uint8_t
{
	SERVER,
	CLIENT,
	BOTH
};

// IM_COL32와 같은 비트 배치(A, B, G, R)다. 모델 헤더가 ImGui를 포함하지 않도록 직접 묶는다.
// 직접 호출 위치 · <COMPOSITION_PRESENTATION_BOX_COLOR 초기값>(CompositionModel.h), <COMPOSITION_PRESENTATION_LABEL_COLOR 초기값>(CompositionModel.h), <COMPOSITION_TRACKS 초기값>(CompositionModel.h).
constexpr uint32_t Pack_CompositionColor(
	const uint32_t r, const uint32_t g, const uint32_t b, const uint32_t a = 255u) noexcept
{
	return (a << 24u) | (b << 16u) | (g << 8u) | r;
}

// 트랙 하나의 화면 이름·색·게시 대상이다. 모든 시퀀서가 이 표 한 곳에서 이름과 색을 읽는다.
struct COMPOSITION_TRACK_INFO final
{
	COMPOSITION_TRACK eTrack;
	const char* pLabel;
	uint32_t iBoxColor;
	uint32_t iLabelColor;
	COMPOSITION_TRACK_SIDE eSide;
};

// 기존 쿠크·발탄 시퀀서의 색을 그대로 쓴다. 표현 계열(이펙트·사운드·카메라 등)은 같은 청록색을 공유한다.
inline constexpr uint32_t COMPOSITION_PRESENTATION_BOX_COLOR = Pack_CompositionColor(94u, 165u, 151u);
inline constexpr uint32_t COMPOSITION_PRESENTATION_LABEL_COLOR = Pack_CompositionColor(180u, 210u, 200u);

inline constexpr array<COMPOSITION_TRACK_INFO, COMPOSITION_TRACK_COUNT> COMPOSITION_TRACKS = {{
	{COMPOSITION_TRACK::STAGE,
	 "Stages",
	 Pack_CompositionColor(96u, 96u, 112u),
	 Pack_CompositionColor(255u, 255u, 255u),
	 COMPOSITION_TRACK_SIDE::BOTH},
	{COMPOSITION_TRACK::ANIMATION,
	 "Animation",
	 Pack_CompositionColor(72u, 128u, 200u),
	 Pack_CompositionColor(240u, 188u, 98u),
	 COMPOSITION_TRACK_SIDE::CLIENT},
	{COMPOSITION_TRACK::LOGIC,
	 "Logic",
	 Pack_CompositionColor(196u, 118u, 64u),
	 Pack_CompositionColor(236u, 170u, 110u),
	 COMPOSITION_TRACK_SIDE::SERVER},
	{COMPOSITION_TRACK::SUMMON,
	 "Summon",
	 Pack_CompositionColor(88u, 156u, 116u),
	 Pack_CompositionColor(150u, 220u, 180u),
	 COMPOSITION_TRACK_SIDE::SERVER},
	{COMPOSITION_TRACK::WORLD,
	 "World",
	 Pack_CompositionColor(84u, 132u, 196u),
	 Pack_CompositionColor(150u, 190u, 240u),
	 COMPOSITION_TRACK_SIDE::BOTH},
	{COMPOSITION_TRACK::SCENE_PROFILE,
	 "Scene Profile",
	 Pack_CompositionColor(156u, 108u, 196u),
	 Pack_CompositionColor(200u, 170u, 240u),
	 COMPOSITION_TRACK_SIDE::CLIENT},
	{COMPOSITION_TRACK::EFFECT,
	 "Effect",
	 COMPOSITION_PRESENTATION_BOX_COLOR,
	 COMPOSITION_PRESENTATION_LABEL_COLOR,
	 COMPOSITION_TRACK_SIDE::CLIENT},
	{COMPOSITION_TRACK::SOUND,
	 "Sound",
	 COMPOSITION_PRESENTATION_BOX_COLOR,
	 COMPOSITION_PRESENTATION_LABEL_COLOR,
	 COMPOSITION_TRACK_SIDE::CLIENT},
	{COMPOSITION_TRACK::CAMERA,
	 "Camera",
	 COMPOSITION_PRESENTATION_BOX_COLOR,
	 COMPOSITION_PRESENTATION_LABEL_COLOR,
	 COMPOSITION_TRACK_SIDE::CLIENT},
	{COMPOSITION_TRACK::COLLIDER,
	 "Collider",
	 COMPOSITION_PRESENTATION_BOX_COLOR,
	 COMPOSITION_PRESENTATION_LABEL_COLOR,
	 COMPOSITION_TRACK_SIDE::SERVER},
	{COMPOSITION_TRACK::LIGHT,
	 "Light",
	 COMPOSITION_PRESENTATION_BOX_COLOR,
	 COMPOSITION_PRESENTATION_LABEL_COLOR,
	 COMPOSITION_TRACK_SIDE::CLIENT},
	{COMPOSITION_TRACK::SUBTITLE,
	 "Subtitle",
	 COMPOSITION_PRESENTATION_BOX_COLOR,
	 COMPOSITION_PRESENTATION_LABEL_COLOR,
	 COMPOSITION_TRACK_SIDE::CLIENT},
	{COMPOSITION_TRACK::MATERIAL,
	 "Material",
	 Pack_CompositionColor(170u, 120u, 92u),
	 Pack_CompositionColor(230u, 190u, 160u),
	 COMPOSITION_TRACK_SIDE::CLIENT},
	{COMPOSITION_TRACK::TRANSFORM,
	 "Transform",
	 Pack_CompositionColor(110u, 140u, 90u),
	 Pack_CompositionColor(190u, 220u, 160u),
	 COMPOSITION_TRACK_SIDE::CLIENT},
	{COMPOSITION_TRACK::TIME_CONTROL,
	 "Time Control",
	 Pack_CompositionColor(150u, 140u, 70u),
	 Pack_CompositionColor(230u, 220u, 150u),
	 COMPOSITION_TRACK_SIDE::CLIENT},
	{COMPOSITION_TRACK::SCREEN_POST,
	 "Screen Post",
	 Pack_CompositionColor(120u, 100u, 150u),
	 Pack_CompositionColor(200u, 185u, 230u),
	 COMPOSITION_TRACK_SIDE::CLIENT},
	{COMPOSITION_TRACK::COMBAT_OBJECT,
	 "Combat Object",
	 Pack_CompositionColor(180u, 92u, 92u),
	 Pack_CompositionColor(240u, 170u, 170u),
	 COMPOSITION_TRACK_SIDE::SERVER},
	{COMPOSITION_TRACK::PATTERN,
	 "Pattern",
	 Pack_CompositionColor(115u, 90u, 170u),
	 Pack_CompositionColor(180u, 160u, 240u),
	 COMPOSITION_TRACK_SIDE::SERVER},
}};

// 직접 호출 · CCharacterActionWorkbench::Render_Timeline(CharacterActionWorkbench.cpp)
// 트랙 열거값으로 고정 트랙 설명표의 항목을 조회한다. 값이 범위를 벗어나면 첫 번째 트랙 설명을 제공한다.
constexpr const COMPOSITION_TRACK_INFO& Get_CompositionTrackInfo(const COMPOSITION_TRACK eTrack) noexcept
{
	return COMPOSITION_TRACKS[static_cast<size_t>(eTrack) < COMPOSITION_TRACK_COUNT ? static_cast<size_t>(eTrack) : 0u];
}

// 리소스 탭은 행 이름을 공유하지만 표시 순서와 문서의 삽입 가능 범위는 별도다.
// 예를 들어 Collider가 Sound 앞에 오고, 캐릭터의 Pattern 탐색은 시퀀서 행 유무와 무관하다.
// 호출 위치 · COMPOSITION_RESOURCE_TAB::Supports
constexpr uint32_t Get_CompositionCategoryBit(const COMPOSITION_CATEGORY category) noexcept
{
	return 1u << static_cast<uint32_t>(category);
}

// CompositionResourceTree.cpp의 Begin_CompositionResourceTab의 매개변수 형식으로 쓰인다.
struct COMPOSITION_RESOURCE_TAB final
{
	// 호출 위치 · CompositionResourceTree.cpp의 Begin_CompositionResourceTab
	// 입력 category를 Get_CompositionCategoryBit에 전달한다.
	constexpr bool Supports(const COMPOSITION_CATEGORY category) const noexcept
	{
		return (iCategoryMask & Get_CompositionCategoryBit(category)) != 0u;
	}
	COMPOSITION_TRACK eTrack;
	uint32_t iCategoryMask;
};

// 같은 형식을 읽는 쿠크 패턴·독립 시퀀스는 같은 리소스 탭을 제공한다.
inline constexpr auto COMPOSITION_KOUKU_RESOURCE_MASK = Get_CompositionCategoryBit(COMPOSITION_CATEGORY::BOSS_KOUKU) |
														Get_CompositionCategoryBit(COMPOSITION_CATEGORY::SEQUENCE);
inline constexpr auto COMPOSITION_BOSS_RESOURCE_MASK =
	COMPOSITION_KOUKU_RESOURCE_MASK | Get_CompositionCategoryBit(COMPOSITION_CATEGORY::BOSS_VALTAN);
inline constexpr auto COMPOSITION_BOSS_CHARACTER_RESOURCE_MASK =
	COMPOSITION_BOSS_RESOURCE_MASK | Get_CompositionCategoryBit(COMPOSITION_CATEGORY::CHARACTER);

inline constexpr array<COMPOSITION_RESOURCE_TAB, 12> COMPOSITION_RESOURCE_TABS = {
	{{COMPOSITION_TRACK::ANIMATION, COMPOSITION_BOSS_CHARACTER_RESOURCE_MASK},
	 {COMPOSITION_TRACK::LOGIC, COMPOSITION_BOSS_CHARACTER_RESOURCE_MASK},
	 {COMPOSITION_TRACK::SUMMON, COMPOSITION_BOSS_RESOURCE_MASK},
	 {COMPOSITION_TRACK::WORLD, COMPOSITION_BOSS_RESOURCE_MASK},
	 {COMPOSITION_TRACK::SCENE_PROFILE, COMPOSITION_BOSS_RESOURCE_MASK},
	 {COMPOSITION_TRACK::EFFECT, COMPOSITION_BOSS_CHARACTER_RESOURCE_MASK},
	 {COMPOSITION_TRACK::COLLIDER, COMPOSITION_BOSS_CHARACTER_RESOURCE_MASK},
	 {COMPOSITION_TRACK::SOUND, COMPOSITION_BOSS_CHARACTER_RESOURCE_MASK},
	 {COMPOSITION_TRACK::CAMERA, COMPOSITION_BOSS_CHARACTER_RESOURCE_MASK},
	 {COMPOSITION_TRACK::LIGHT, COMPOSITION_BOSS_RESOURCE_MASK},
	 {COMPOSITION_TRACK::PATTERN, COMPOSITION_BOSS_CHARACTER_RESOURCE_MASK},
	 {COMPOSITION_TRACK::SUBTITLE, COMPOSITION_KOUKU_RESOURCE_MASK}}};

// 호출 위치 · BossCompositionDocumentContractTests.cpp의 Run_KoukuCompositionTimelineContractTests
// eTrack의 정수 순번만큼 1비트를 이동해 해당 항목의 단독 비트 마스크를 만든다.
constexpr uint32_t Get_CompositionTrackBit(const COMPOSITION_TRACK eTrack) noexcept
{
	return 1u << static_cast<uint32_t>(eTrack);
}

// 카테고리 하나의 화면 이름과 지원 트랙이다. 지원 트랙에 박스가 없으면 빈 행으로 보여 "아직 저작하지 않음"을 드러낸다.
struct COMPOSITION_CATEGORY_INFO final
{
	COMPOSITION_CATEGORY eCategory;
	const char* pLabel;
	uint32_t iTrackMask;
};

inline constexpr uint32_t COMPOSITION_BOSS_TRACKS =
	Get_CompositionTrackBit(COMPOSITION_TRACK::STAGE) | Get_CompositionTrackBit(COMPOSITION_TRACK::ANIMATION) |
	Get_CompositionTrackBit(COMPOSITION_TRACK::LOGIC) | Get_CompositionTrackBit(COMPOSITION_TRACK::SUMMON) |
	Get_CompositionTrackBit(COMPOSITION_TRACK::WORLD) | Get_CompositionTrackBit(COMPOSITION_TRACK::SCENE_PROFILE) |
	Get_CompositionTrackBit(COMPOSITION_TRACK::EFFECT) | Get_CompositionTrackBit(COMPOSITION_TRACK::SOUND) |
	Get_CompositionTrackBit(COMPOSITION_TRACK::CAMERA) | Get_CompositionTrackBit(COMPOSITION_TRACK::COLLIDER) |
	Get_CompositionTrackBit(COMPOSITION_TRACK::LIGHT);

inline constexpr uint32_t COMPOSITION_MODEL_ACTION_TRACKS =
	Get_CompositionTrackBit(COMPOSITION_TRACK::ANIMATION) | Get_CompositionTrackBit(COMPOSITION_TRACK::EFFECT) |
	Get_CompositionTrackBit(COMPOSITION_TRACK::SOUND) | Get_CompositionTrackBit(COMPOSITION_TRACK::CAMERA) |
	Get_CompositionTrackBit(COMPOSITION_TRACK::COLLIDER) | Get_CompositionTrackBit(COMPOSITION_TRACK::SCREEN_POST);

inline constexpr uint32_t COMPOSITION_WORLD_SEQUENCE_TRACKS =
	Get_CompositionTrackBit(COMPOSITION_TRACK::TRANSFORM) | Get_CompositionTrackBit(COMPOSITION_TRACK::ANIMATION) |
	Get_CompositionTrackBit(COMPOSITION_TRACK::MATERIAL) | Get_CompositionTrackBit(COMPOSITION_TRACK::EFFECT) |
	Get_CompositionTrackBit(COMPOSITION_TRACK::COLLIDER) | Get_CompositionTrackBit(COMPOSITION_TRACK::SOUND) |
	Get_CompositionTrackBit(COMPOSITION_TRACK::SUBTITLE);

inline constexpr array<COMPOSITION_CATEGORY_INFO, COMPOSITION_CATEGORY_COUNT> COMPOSITION_CATEGORIES = {{
	{COMPOSITION_CATEGORY::EFFECT, "Effect", COMPOSITION_MODEL_ACTION_TRACKS},
	{COMPOSITION_CATEGORY::CHARACTER,
	 "Character",
	 COMPOSITION_MODEL_ACTION_TRACKS | Get_CompositionTrackBit(COMPOSITION_TRACK::STAGE) |
		 Get_CompositionTrackBit(COMPOSITION_TRACK::LOGIC)},
	{COMPOSITION_CATEGORY::BOSS_VALTAN,
	 "Boss - Valtan",
	 COMPOSITION_BOSS_TRACKS | Get_CompositionTrackBit(COMPOSITION_TRACK::COMBAT_OBJECT)},
	{COMPOSITION_CATEGORY::BOSS_KOUKU,
	 "Boss - KoukuSaydon",
	 COMPOSITION_BOSS_TRACKS | Get_CompositionTrackBit(COMPOSITION_TRACK::SUBTITLE) |
		 Get_CompositionTrackBit(COMPOSITION_TRACK::PATTERN)},
	{COMPOSITION_CATEGORY::WORLD_OBJECT, "World Object", COMPOSITION_WORLD_SEQUENCE_TRACKS},
	{COMPOSITION_CATEGORY::SEQUENCE,
	 "Sequence",
	 COMPOSITION_BOSS_TRACKS | Get_CompositionTrackBit(COMPOSITION_TRACK::SUBTITLE) |
		 Get_CompositionTrackBit(COMPOSITION_TRACK::PATTERN)},
	{COMPOSITION_CATEGORY::MOVIE,
	 "Movie",
	 COMPOSITION_WORLD_SEQUENCE_TRACKS | Get_CompositionTrackBit(COMPOSITION_TRACK::CAMERA) |
		 Get_CompositionTrackBit(COMPOSITION_TRACK::TIME_CONTROL)},
}};

// 직접 호출 · CCompositionSequencer::Rebuild_Layout(CompositionSequencer.cpp)
// 카테고리 열거값으로 고정 분류 설명표를 조회한다. 값이 범위를 벗어나면 첫 번째 카테고리 설명을 제공한다.
constexpr const COMPOSITION_CATEGORY_INFO& Get_CompositionCategoryInfo(const COMPOSITION_CATEGORY eCategory) noexcept
{
	return COMPOSITION_CATEGORIES
		[static_cast<size_t>(eCategory) < COMPOSITION_CATEGORY_COUNT ? static_cast<size_t>(eCategory) : 0u];
}

// 박스·Stage 상태 비트다. 세션이 문서와 현재 선택에서 계산해 싣고, 시퀀서는 읽기만 한다.
inline constexpr uint32_t COMPOSITION_BOX_SELECTED = 1u << 0u;
// 이동·자르기를 막는다. 선택과 상세 보기는 허용한다.
inline constexpr uint32_t COMPOSITION_BOX_READ_ONLY = 1u << 1u;
inline constexpr uint32_t COMPOSITION_BOX_NO_TRIM_START = 1u << 2u;
inline constexpr uint32_t COMPOSITION_BOX_NO_TRIM_END = 1u << 3u;
// 비활성 occurrence다. 흐리게 그린다.
inline constexpr uint32_t COMPOSITION_BOX_DISABLED = 1u << 4u;
// 선택 집합에 포함되지 않는 별도 선택 대상(예: 월드 액터 clip)이다. 클릭하면 그 박스 하나만 선택한다.
inline constexpr uint32_t COMPOSITION_BOX_EXCLUSIVE_SELECTION = 1u << 5u;
// Stage 상자에서 끝 손잡이로 길이를 바꿀 수 있다.
inline constexpr uint32_t COMPOSITION_STAGE_RESIZABLE = 1u << 6u;
// 선택한 Stage에 속해 함께 강조만 한다. 선택 개수와 선택 이동 대상에는 넣지 않는다.
inline constexpr uint32_t COMPOSITION_BOX_HIGHLIGHTED = 1u << 7u;
// 이 박스를 누르면 자르기·단독 이동 대신 현재 선택 전체(또는 그룹 전체)를 옮긴다. 세션이 자기 선택 규칙으로 정한다.
inline constexpr uint32_t COMPOSITION_BOX_MOVES_SELECTION = 1u << 8u;
// 가운데를 잡아도 옮기지 않는다. 자르기 손잡이만 허용한다.
inline constexpr uint32_t COMPOSITION_BOX_NO_MOVE = 1u << 9u;
// Stage 상자를 가운데로 잡아 시각을 옮길 수 있다.
inline constexpr uint32_t COMPOSITION_STAGE_MOVABLE = 1u << 10u;

// Stage 하나다. 시작 ms는 이전 Stage들의 길이 합이다.
// ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Build_CompositionTimeline에서 지역 선언에 쓰는 형식이다.
struct COMPOSITION_STAGE final
{
	string strStageId;
	string strLabel;
	// 비면 strLabel을 보여 준다.
	string strTooltip;
	uint32_t iStartMs = 0u;
	uint32_t iDurationMs = 0u;
	uint32_t iFlags = 0u;
};

// LOGIC 박스의 결과 칸이다. 값은 RESULT Logic 리소스 ID다. 허용되는 칸은 Logic 종류가 정한다.
struct COMPOSITION_LOGIC_RESULTS final
{
	vector<string> SuccessResultIds;
	vector<string> FailResultIds;
	vector<string> TimeoutResultIds;
};

// 시퀀서 박스 한 칸이다. 문서 occurrence의 표시·편집 요청용 사본이며 문서를 소유하지 않는다.
// ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Build_CompositionTimeline에서 지역 선언에 쓰고, BossCompositionDocumentContractTests.cpp의 Run_KoukuCompositionTimelineContractTests에서 매개변수로 받는다.
struct COMPOSITION_BOX final
{
	// 문서의 stable occurrence ID다. 선택과 편집 요청이 이 ID로 원본을 다시 찾는다.
	string strBoxId;
	COMPOSITION_TRACK eTrack = COMPOSITION_TRACK::ANIMATION;
	// 통합 리소스 ID다. 리소스 없이 직접 저작한 박스는 비워 둔다.
	string strResourceId;
	// 박스가 속한 Stage다. Stage 기준 시각을 쓰는 박스만 채운다.
	string strStageId;
	string strLabel;
	string strTooltip;
	// 같은 그룹은 함께 선택·이동하고 테두리로 묶어 그린다.
	string strGroupId;
	// 같은 트랙 안에서 따로 모을 행 묶음이다(예: 월드 액터별 clip). 비면 트랙 기본 묶음이다.
	string strLaneKey;
	string strLaneLabel;
	// 화면 시각(ms)이다. Stage 기준 박스도 Stage 시작을 더한 절대 시각으로 싣는다.
	uint32_t iStartMs = 0u;
	uint32_t iDurationMs = 0u;
	// 끝 뒤에 이어 그리는 꼬리(ms)다. 카메라 복귀처럼 길이 밖 표시만 늘린다.
	uint32_t iTailMs = 0u;
	uint32_t iFlags = 0u;
	// 0이면 트랙 표의 색을 쓴다.
	uint32_t iColor = 0u;
	COMPOSITION_LOGIC_RESULTS Results;
	// COLLIDER가 연결된 LOGIC 박스 ID다.
	string strLinkedBoxId;
	// 박스 안의 키 시각(절대 ms)이다. 키 편집은 각 세션의 상세 창이 맡는다.
	vector<uint32_t> KeyTimesMs;
};

// 시퀀서가 그리는 항목 하나의 시간축이다. 세션이 문서에서 만들고, 문서나 선택이 바뀌면 다시 만든다.
// ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Build_CompositionTimeline에서 지역 선언에 쓰고, BossCompositionDocumentContractTests.cpp의 Run_KoukuCompositionTimelineContractTests에서 매개변수로 받는다.
struct COMPOSITION_TIMELINE final
{
	// 대표 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Build_CompositionTimeline
	// strItemId, strItemLabel에 보관한 항목을 비운다.
	void Clear()
	{
		strItemId.clear();
		strItemLabel.clear();
		iDurationMs = 0u;
		Stages.clear();
		Boxes.clear();
	}

	// 타임라인의 박스들을 순회해 전달한 트랙에 속한 박스만 센다.
	size_t Count_Boxes(const COMPOSITION_TRACK eTrack) const noexcept
	{
		size_t iCount = 0u;
		for (const COMPOSITION_BOX& box : Boxes)
		{
			if (box.eTrack == eTrack)
			{
				++iCount;
			}
		}
		return iCount;
	}
	COMPOSITION_CATEGORY eCategory = COMPOSITION_CATEGORY::BOSS_KOUKU;
	string strItemId;
	string strItemLabel;
	uint32_t iDurationMs = 0u;
	// 박스 시각·구성이 바뀌면 증가하는 문서 세대다. 선택만 바뀌면 그대로 둔다.
	// 시퀀서는 이 값이 바뀔 때만 행 배치를 다시 계산하고, 드래그 중 값이 바뀌면 드래그를 취소한다.
	// 같은 세대에서는 세션이 Boxes를 같은 순서로 만들어야 한다(행 배치가 박스 순번을 차용한다).
	uint64_t iDocumentRevision = 0u;
	vector<COMPOSITION_STAGE> Stages;
	vector<COMPOSITION_BOX> Boxes;
};

NS_END
