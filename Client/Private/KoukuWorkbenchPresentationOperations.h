#pragma once

// 카메라ㆍEffectㆍSoundㆍ월드 배치의 원본 선택과 편집에 필요한 내부 계약이다. 문서 행과 화면 캐시는 호출자가 소유한다.
#include "KoukuSaydonActionWorkbench_Internal.h"
#include "Client_StdDefines.h"
#include "Level_KoukuSaydonArena.h"

NS_BEGIN(Client)
struct EFFECT_ELEMENT_DESC;
NS_END

NS_BEGIN(Client::KoukuWorkbenchCamera)
// 같은 stable shot을 재생하는 Composition 박스와 Area AUTO trigger를 수집한다.
// 재구성 때만 호출하며 resource ID view는 document가 살아 있는 이 호출 안에서만 차용한다.
// 같은 ID의 잘못된 중복 정의도 기존 결과 개수·순서를 유지해 공유 편집 잠금 판정을 바꾸지 않는다.
vector<string> Camera_Consumers(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const string_view shotId,
	const bool patternOnly,
	const string_view sequenceInstanceId);
NS_END

NS_BEGIN(Client::KoukuWorkbenchPresentation)
// Resources에서 사용하는 stable 표시 ID다. source row의 index나 포인터를 저장 ID로 쓰지 않는다.
// 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 KoukuWorkbenchPresentation::Refresh_CameraResourceView
string Presentation_SourceId(const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& item);

// Camera 창은 Area의 최신 shot을 읽되 목록에 쓰는 ID/name/duration만 비교한다.
// Track의 모든 key나 전체 Effect inventory를 매 프레임 복사하지 않는다. cache가 값을
// 소유하며 index와 분류는 같은 교체에서 다시 만든다. ALT V/외부 inventory Refresh는
// 호출자가 valid를 해제한다. 실패한 Area 로드는 기존 inventory fallback을 계속 표시한다.
template <class VIEW_CACHE, class RECOVERY_RESOURCES>
void Refresh_CameraResourceView(
	VIEW_CACHE& cache,
	vector<size_t>& bossRows,
	map<string, vector<size_t>>& recoveryRows,
	const vector<CLevel_KoukuSaydonArena::KOUKU_CAMERA_SHOT>* shots,
	const RECOVERY_RESOURCES& recoveries,
	const vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE>& inventory);

// 저장된 occurrence가 없는 Resources 단독 Preview와 새 박스에만 실제 연출의 자막 배치를 적용한다.
// 기존 occurrence의 사용자 offset/scale은 호출자가 복사한 그대로 유지한다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Queue_PresentationPreview
void Apply_DefaultSubtitleLayout(
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& resource,
	KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& row);

// V1 리소스 길이를 갱신할 때 element의 재생 종료 초를 밀리초로 올림한다.
// 유한하지 않거나 음수인 종료값은 실패 표시 0으로 돌려주고 유효한 길이는 편집기 시간 범위로 제한한다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 KoukuWorkbenchPresentation::Refresh_V1ResourceDuration (반환값을 elementMs에 저장)
uint32_t V1_ElementDurationMs(const EFFECT_ELEMENT_DESC& element);

// 리소스 생성/추가/preview 요청이 V1 원본의 현재 길이를 확인할 때 사용한다.
// catalog 문서와 element는 호출 동안만 차용하며 계산이 끝난 뒤 resource.iDurationMs만 교체한다.
// 파일/element가 없거나 계산이 실패하면 입력 resource의 이전 길이를 보존하고 상태를 반환한다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Stage_PresentationSource
bool Refresh_V1ResourceDuration(KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& resource, string& outStatus);

// 피킹 결과와 Effect anchor 전환에서 사용하는 공통 초기화다. 전달된 편집 사본을 MAP 위치로
// 바꾸면서 이전 bone/World 참조를 지운다. 문서 commit이나 preview 요청은 호출자가 결정한다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Queue_SequenceEffectPreview (position에 row.Transform.PositionOffset 전달)
void Set_FixedWorldEffectPlacement(
	KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& edit, const array<double, 3u>& position);

// 시작·길이는 선택된 배치의 편집 사본에만 쓴다. 속도 곡선이 있으면 원본 시간과의 대응을 보존하며 자른다.
// 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Render_PresentationBoxDetails
void Edit_PresentationBoxTime(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& definition,
	KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& edit);

// 원본 재생 구간과 반복/맞춤 옵션을 편집한다. 패턴의 다른 배치나 공유 이펙트 정의는 변경하지 않는다.
// 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Render_PresentationBoxDetails
void Edit_EffectSourcePlayback(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& definition,
	KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& edit);

// 페이드와 디졸브의 UI 비활성 조건을 함께 유지한다. 이 함수는 미리보기나 저장을 시작하지 않는다.
// 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Render_PresentationBoxDetails
void Edit_EffectFade(KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& edit);

// WAV의 원본 길이와 남은 패턴 시간으로 선택한 배치의 재생 구간을 제한한다.
// 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Render_PresentationBoxDetails
void Edit_SoundSourcePlayback(
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& definition,
	const uint32_t nativeMs,
	const uint32_t patternMs,
	KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& edit);
NS_END

NS_BEGIN(Client::KoukuWorkbenchPreview)
// 호출 위치 · KoukuSaydonActionWorkbench_Preview.cpp의 CKoukuSaydonActionWorkbench::Request_SelectedServerPlay
bool Is_EmptyParentTimeline(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern);
NS_END

NS_BEGIN(Client::KoukuWorkbenchWorldScene)
/* Summon과 같은 규칙으로 typed 박스와 격리 Pattern에 보존된 원문을 함께 확인한다.
	   인자의 lane 박스 목록과 참조 key에 해당하는 사용 관계를 수집한다. */
// definitionId와 JSON key는 호출 동안 읽기만 하는 입력이다. outUnresolved는 선택적 출력이므로 nullptr을 허용하며, 조회 불가능을 참조 0개와 구분해 삭제 판단에 넘긴다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench_WorldScene.cpp의 KoukuWorkbenchWorldScene::Count_WorldReferences
size_t Count_LaneReferences(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const string_view definitionId,
	const char_t* const occurrencesKey,
	const char_t* const referenceKey,
	bool_t* const outUnresolved);

// 호출 위치 · KoukuSaydonActionWorkbench_WorldScene.cpp의 CKoukuSaydonActionWorkbench::Delete_World (반환값을 references에 저장)
// Count_LaneReferences에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
size_t Count_WorldReferences(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const string_view worldId,
	bool_t* const outUnresolved = nullptr);

// 대표 호출 위치 · KoukuSaydonActionWorkbench_WorldScene.cpp의 CKoukuSaydonActionWorkbench::Render_SceneProfileResources
size_t Count_SceneProfileReferences(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const string_view sceneProfileId,
	bool_t* const outUnresolved = nullptr);

// 대표 호출 위치 · KoukuSaydonActionWorkbench_WorldScene.cpp의 CKoukuSaydonActionWorkbench::Append_WorldBox
bool_t Append_WorldCompanionEffect(
	KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION& world,
	const KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE& owner,
	string& status);
NS_END
