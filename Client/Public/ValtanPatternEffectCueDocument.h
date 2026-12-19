#pragma once

// 발탄 패턴의 이펙트 cue와 반복·크기·부착 정책 및 게시 문서 검증·조회 인터페이스를 선언한다.

#include "Loading_CharacterEffectCue.h"
#include "Client_Defines.h"

NS_BEGIN(Client)

class CEncounterPatternReference;
struct BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT;

// ONCE는 행동에서 한 번, EACH_LOOP는 연결한 클립을 반복할 때마다 한 번 발생한다.
enum class VALTAN_PATTERN_EFFECT_REPEAT_POLICY : uint8_t
{
	ONCE,
	EACH_LOOP,
	END
};

// 같은 연출이라도 소유자 크기, 판정 범위, 아레나의 절대 크기 중 어느 기준으로 그릴지 구분한다.
enum class VALTAN_PATTERN_EFFECT_SCALE_POLICY : uint8_t
{
	OWNER_RELATIVE,
	GAMEPLAY_FOOTPRINT,
	ARENA_ABSOLUTE,
	END
};

// Valtan.patterneffectcues.json의 cues 한 행이다. 문서가 닫힌 뒤에도 행동별 목록에서 쓰므로 값과 ID를 소유한다.
struct VALTAN_PATTERN_EFFECT_CUE final
{
	// bindingId는 저장한 행, occurrenceId는 재생할 발생을 가리킨다. 실제 재생 시에는 회차도 함께 구분한다.
	string strBindingId;
	string strOccurrenceId;

	// 서버 단계와 재생할 행동을 찾는 키다. 클립을 여러 번 배치했을 때 clipOccurrenceId로 한 자리를 고른다.
	string strPatternId;
	string strStageId;
	string strActionId;
	string strClipOccurrenceId;

	// 무엇을 어느 좌표계에 그릴지 결정한다. CValtan::Spawn_DuePatternEffectCues가 이 값으로 생성 요청을 채운다.
	string strEffectAssetId;
	// 디버그에서만 선택하는 대체 자산이다. 시간과 부착 정보는 같은 행의 값을 사용한다.
	string strV1EffectAssetId;
	string strAnchorSlotId = "root";
	EFFECT_TRANSFORM_DESC LocalTransform{};
	EFFECT_FOLLOW_POLICY eFollowPolicy = EFFECT_FOLLOW_POLICY::FOLLOW;
	EFFECT_STOP_POLICY eStopPolicy = EFFECT_STOP_POLICY::NATURAL;
	VALTAN_PATTERN_EFFECT_REPEAT_POLICY eRepeatPolicy = VALTAN_PATTERN_EFFECT_REPEAT_POLICY::ONCE;
	VALTAN_PATTERN_EFFECT_SCALE_POLICY eScalePolicy = VALTAN_PATTERN_EFFECT_SCALE_POLICY::OWNER_RELATIVE;
	float3_t vWorldScale{1.f, 1.f, 1.f};
	bool_t bHasExplicitScalePolicy = false;

	// 단위는 ms다. 기본은 클립 원본의 절대 시각이며 V1과 STAGE_CLOCK은 서버 단계 시작부터의 경과 시간이다.
	uint32_t iStartMs = 0u;
	uint32_t iEndMs = 0u;
	// 발생할 때 이펙트 자체를 재생할 위치다. 명시한 0과 생략을 분리해 기존 전체 복원 자산의 시작 위치를 보존한다.
	uint32_t iPlaybackOffsetMs = 0u;
	bool_t bHasPlaybackOffset = false;
	// 자연 종료이면 false다. 이때 iEndMs 값으로 재생 길이를 계산하지 않는다.
	bool_t bHasSourceEnd = false;
	bool_t bUsesLegacyStageWallTime = false;
	// V4의 STAGE_CLOCK은 stageOffsetMs를 iStartMs로 읽으며 애니메이션 유무와 무관하게 한 번 발생한다.
	bool_t bUsesStageClock = false;

	// JSON 단계 ID를 전투 정의에 대조해 얻은 값이다. 현재 단계의 큐를 골라내고 시작 시각이 단계 안인지 검사한다.
	uint32_t iStageIndex = 0u;
	uint32_t iStageDurationMs = 0u;
};

// 문서 단위로 검증한 결과다. 한 행이라도 실패하면 이전 문서와 재생 목록은 유지한다.
struct VALTAN_PATTERN_EFFECT_CUE_DOCUMENT final
{
	uint32_t iFormatVersion = 1u;
	string strOwnerArchetypeId;
	vector<VALTAN_PATTERN_EFFECT_CUE> Cues;
};

// 읽기 전용 제품 문서를 해석한다. 편집기에서 초안 파일 소유권을 저장하는 ValtanPatternAuthoringEffectDocument와 구분한다.
class CValtanPatternEffectCueDocument final
{
public:
	// 중앙 좌표는 고정한다. facing은 서버가 확정한 방향, target-follow는 최신 서버 방향을 적용한다.
	static bool_t Try_BuildArenaCenterAnchor(
		string_view strAnchorSlotId,
		const float3_t& vArenaCenter,
		f32_t fLockedFacingYawDegrees,
		float4x4_t& OutAnchor);
	static std::filesystem::path Resolve_Path();
	static std::filesystem::path Resolve_V1AliasPath();
	static bool_t Parse_Text(
		string_view Text,
		const CEncounterPatternReference& Encounter,
		VALTAN_PATTERN_EFFECT_CUE_DOCUMENT& InOutDocument,
		string& strOutStatus);
	// 호출 위치 · ValtanCanonicalGraphContractTests.cpp의 VerifyStageClockEffectCueCanCoexistWithAnimation
	static bool_t Parse_Text(
		string_view Text,
		const CEncounterPatternReference& Encounter,
		const BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& AnimationBindings,
		VALTAN_PATTERN_EFFECT_CUE_DOCUMENT& InOutDocument,
		string& strOutStatus);
	// ValtanPatternTree가 조회하는 제품 자료다. 저작 원본 Data/Valtan/Valtan.presentation.json에서 생성된다.
	static bool_t Load_ReadOnlyProduct(VALTAN_PATTERN_EFFECT_CUE_DOCUMENT& InOutDocument, string& strOutStatus);
	// 제품 준비와 CValtan의 재로딩은 기본 자산이 런타임 목록에 모두 있어야 기존 문서를 교체한다.
	static bool_t Load_ForProductPrewarm(VALTAN_PATTERN_EFFECT_CUE_DOCUMENT& InOutDocument, string& strOutStatus);
};

NS_END
