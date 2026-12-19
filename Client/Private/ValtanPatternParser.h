#pragma once

#include "ValtanPatternTree.h"
#include "Client_StdDefines.h"
#include "Loading_BossValtanAnimationBinding.h"
#include "DataJson.h"

NS_BEGIN(Client::ValtanPatternReading)
// 분리 원본을 결합하면서 사용하는 내부 참조 값이다. JSON 객체 포인터나 Server 실행 객체를 보관하지 않는다.
// ValtanPatternTree.cpp의 ValtanPatternReading::Apply_MasterDocument에서 참조하는 자료형이다.
struct MASTER_EFFECT_REFERENCE final
{
	string strType;
	string strId;
	bool_t bUsesStageClock = false;
	uint32_t iStageOffsetMs = 0u;
	string strClipOccurrenceId;
	string strMappingBasis;
	uint32_t iSourceStartMs = 0u;
	uint32_t iSourceEndMs = 0u;
	bool_t bHasSourceEnd = false;
};

// 한 stage의 저작 gameplay와 presentation을 값으로 결합하는 임시 구조다. 공개 뷰를 교체하기 전에 검사한다.
// ValtanPatternTree.cpp의 ValtanPatternReading::Apply_MasterDocument에서 지역 선언에 쓰고, ValtanPatternReading::Equal_MasterStageGameplay에서 매개변수로 받는다.
struct MASTER_STAGE final
{
	string strStageId;
	string strSequenceRole;
	string strActionId;
	string strStageKind;
	uint32_t iDurationMs = 0u;
	f32_t fVerticalOffsetM = 0.f;
	uint32_t iRepeatCount = 0u;
	string strAnimationEndPolicy;
	bool_t bSuppressAnimation = false;
	bool_t bHasBodyHiddenWindow = false;
	uint32_t iBodyHiddenFromMs = 0u;
	uint32_t iBodyHiddenToMs = 0u;
	string strHitShape;
	f32_t fHitOuterRadius = 0.f;
	f32_t fHitInnerRadius = 0.f;
	f32_t fHitAngleDegrees = 0.f;
	f32_t fHitLength = 0.f;
	f32_t fHitHalfWidth = 0.f;
	uint32_t iHitCount = 0u;
	uint32_t iHitIntervalMs = 0u;
	uint32_t iHitDelayMs = 0u;
	// 타격 시각은 단계 시작에서 잰 ms를 원본 순서로 보관한다. 개별 타격을 순회하며 비교하므로 같은 패턴의 여러 타격을
	// 단일 지연값으로 합치지 않는다.
	vector<uint32_t> HitOffsetsMs;
	vector<LostArk::Shared::ATTACK_HIT_TEMPLATE> AttackContacts;
	bool_t bHasHitAnchor = false;
	string strHitAnchorKind = "BOSS_CURRENT";
	f32_t fHitAnchorForwardOffsetM = 0.f;
	f32_t fHitAnchorRightOffsetM = 0.f;
	f32_t fHitAnchorYawOffsetDegrees = 0.f;
	bool_t bHasHitActivation = false;
	uint32_t iHitActivationStartMs = 0u;
	uint32_t iHitActivationLifetimeMs = 0u;
	string strServerDamageProfileId;
	string strPlayerResponse = "DAMAGE";
	string strAttachmentSlot = "NONE";
	optional<Client::PLAYER_HAND_GRIP_LOCAL_OFFSET> GripLocalOffset;
	string strPartDamagePolicy = "NORMAL";
	optional<Client::VALTAN_COUNTER_PROXY_VIEW> CounterProxy;
	optional<Client::VALTAN_BOSS_RESPONSE_VIEW> BossResponse;
	f32_t fPushRangeM = 0.f;
	uint32_t iPushMs = 0u;
	bool_t bKnockdown = false;
	uint32_t iDownMs = 0u;
	string strAimTargetPolicy;
	bool_t bHasAimEnd = false;
	uint32_t iAimEndMs = 0u;
	bool_t bHasAimResponseScale = false;
	f32_t fAimResponseScale = 1.f;
	optional<Client::VALTAN_STAGE_MOTION_VIEW> Motion;
	vector<Client::VALTAN_STAGE_ACTION_VIEW> Actions;
	vector<Client::VALTAN_STAGE_BRANCH_VIEW> Branches;
	// 한 원본 클립도 단계 안에서 여러 번 나타날 수 있다. 발생별 구간과 순서를 vector에 보존해야 제품의 같은 순번과
	// 대조할 수 있다.
	vector<Client::VALTAN_CLIP_OCCURRENCE_VIEW> Occurrences;
	vector<Client::VALTAN_PRODUCT_EFFECT_CUE_VIEW> AuthoredCues;
	vector<MASTER_EFFECT_REFERENCE> EffectReferences;
	bool_t bHasStageEffectV2Bindings = false;
	vector<Client::VALTAN_CAMERA_INVOCATION_VIEW> CameraInvocations;
	vector<Client::BOSS_STAGE_SCENE_PROFILE_OCCURRENCE> SceneProfileOccurrences;
	vector<Client::BOSS_STAGE_LIGHT_OCCURRENCE> LightOccurrences;
};
// 하나의 패턴 저작 정의와 출처, stage를 소유한다. 실행 중 HP나 분기 상태를 가진 Server 패턴 인스턴스는 아니다.
// ValtanPatternTree.cpp의 ValtanPatternReading::CValtanPatternParser::Parse_SplitMasterDocument에서 지역 선언에 쓰는 형식이다.
struct MASTER_PATTERN final
{
	string strPatternId;
	string strCategory;
	uint32_t iMinimumPhase = 0u;
	uint32_t iMaximumPhase = 0u;
	string strTargetPolicy;
	string strAimPolicy;
	string strDisplayName;
	string strActionId;
	vector<uint32_t> SourceActionIds;
	string strSelectionMode;
	int32_t iMinimumHealthBar = 0;
	int32_t iMaximumHealthBar = 0;
	int32_t iTriggerHealthBar = 0;
	uint32_t iTriggerOrder = 0u;
	string strArmorRequirement;
	string strPhaseRequirement;
	bool_t bInvulnerableWhileRunning = false;
	uint32_t iSelectionWeight = 0u;
	uint32_t iMaximumConsecutiveUses = 0u;
	f32_t fMinimumRange = 0.f;
	f32_t fMaximumRange = 0.f;
	f32_t fVerticalOffsetM = 0.f;
	optional<Client::VALTAN_PATTERN_SERVER_MOTION_VIEW> ServerMotion;
	optional<Client::VALTAN_PATTERN_FINALE_VIEW> Finale;
	uint32_t iSourceSequenceIndex = 0u;
	vector<Client::VALTAN_PRESENTATION_SOURCE_VIEW> PresentationSources;
	vector<Client::VALTAN_PATTERN_REACTION_VIEW> Reactions;
	vector<string> CameraCueIds;
	vector<Client::VALTAN_WORLD_EVENT_TRIGGER_REF_VIEW> WorldEventTriggerRefs;
	bool_t bManualServerTest = false;
	string strSourceAnimationChainId;
	uint32_t iAuthoringPhase = 0u;
	string strAdmissionState;
	// 원본의 단계 순서 자체가 진입과 다음 행동 연결의 검증 대상이다. 패턴마다 독립한 목록을 두고 단계 ID는 행 안에
	// 보존한다.
	vector<MASTER_STAGE> Stages;
};
// 편집 순서와 구간별 추적 ms를 값으로 보관한다. 같은 패턴 ID의 반복도 순서의 일부다.
// ValtanPatternTree.cpp의 ValtanPatternReading::Build_SplitDecisionProjection에서 지역 선언에 쓰는 형식이다.
struct MASTER_SCRIPTED_SEQUENCE_VIEW final
{
	string strSequenceId;
	string strMode;
	string strEntranceCinematicPatternId;
	uint32_t iInterStepPursuitMs = 0u;
	// 스크립트가 지정한 패턴 순서를 그대로 재생·대조한다. ID가 같아도 다른 순번에 다시 등장할 수 있으므로 집합으로
	// 줄이지 않는다.
	vector<string> PatternIds;
	// 패턴과 패턴 사이의 추적 ms를 경계 순서로 둔다. 패턴 n개면 간격은 n-1개이며, 같은 인덱스의 앞 패턴에서 다음
	// 패턴으로 갈 때 사용한다.
	vector<uint32_t> TransitionPursuitMs;
};

// 일제 생성 event의 소유 패턴/stage와 typed 투영을 보관한다. 기존 action 뷰에 축약하지 않은 별도 결합 입력이다.
// ValtanPatternTree.cpp의 ValtanPatternReading::CValtanPatternParser::Parse_SplitMasterDocument에서 참조하는 자료형이다.
struct MASTER_VOLLEY_PROJECTION final
{
	string strEventId;
	string strPatternId;
	string strStageId;
	string strActionId;
	string strCombatObjectArchetypeId;
	DATA_JSON_VALUE ProductAction;
};

// 분리된 두 저작 문서를 검증해 모은 임시 문서다. map의 차용 포인터는 이 값의 수명 안에서만 사용한다.
// ValtanPatternTree.cpp의 CValtanPatternTree::Load_FromAuthoringPaths에서 지역 선언에 쓰고, ValtanPatternReading::Apply_MasterDocument에서 매개변수로 받는다.
struct MASTER_DOCUMENT final
{
	vector<string> RetiredPatternIds;
	MASTER_SCRIPTED_SEQUENCE_VIEW ScriptedSequence;
	Client::VALTAN_NORMAL_SELECTION_VIEW NormalSelection;
	vector<Client::VALTAN_SELECTION_SET_VIEW> SelectionSets;
	vector<Client::VALTAN_SELECTION_WINDOW_VIEW> SelectionWindows;
	vector<Client::VALTAN_MECHANIC_VIEW> Mechanics;
	vector<Client::VALTAN_MANUAL_TEST_VIEW> ManualTests;
	vector<Client::VALTAN_COUNTER_REACTION_LAYER_VIEW> CounterReactionLayers;
	vector<Client::VALTAN_INDEPENDENT_EFFECT_VIEW> IndependentEffects;
	vector<MASTER_VOLLEY_PROJECTION> VolleyProjections;
	vector<MASTER_PATTERN> Patterns;
};

// Gameplay와 Presentation에서 읽은 임시 값을 같은 패턴·stage ID로 결합한다.
// 부분 실패한 행을 호출자에게 공개하기 전까지 Load의 지역 Master가 소유한다.
class CValtanPatternParser final
{
public:
	// 대표 호출 위치 · ValtanPatternTree.cpp의 CValtanPatternTree::Load_FromAuthoringPaths
	static bool_t Parse_SplitMasterDocument(
		const DATA_JSON_VALUE& Gameplay,
		const DATA_JSON_VALUE& Presentation,
		MASTER_DOCUMENT& Out,
		string& strOutError);

private:
	static bool_t Parse_MasterOccurrence(
		const DATA_JSON_VALUE& Value, Client::VALTAN_CLIP_OCCURRENCE_VIEW& Out, string& strOutError);
	static bool_t Parse_MasterStage(const DATA_JSON_VALUE& Value, MASTER_STAGE& Out, string& strOutError);
	static bool_t Parse_MasterPattern(const DATA_JSON_VALUE& Value, MASTER_PATTERN& Out, string& strOutError);
	static bool_t Parse_MasterIndependentEffect(
		const DATA_JSON_VALUE& Value, Client::VALTAN_INDEPENDENT_EFFECT_VIEW& Out, string& strOutError);
	static bool_t Parse_MasterNormalSelection(
		const DATA_JSON_VALUE& Value, Client::VALTAN_NORMAL_SELECTION_VIEW& Out, string& strOutError);
	static bool_t Parse_MasterCounterReactionLayer(
		const DATA_JSON_VALUE& Value, Client::VALTAN_COUNTER_REACTION_LAYER_VIEW& Out, string& strOutError);
	// 호출 위치 · ValtanPatternTree.cpp의 ValtanPatternReading::CValtanPatternParser::Parse_SplitMasterDocument
	static bool_t Parse_MasterDocument(
		const DATA_JSON_VALUE& Root,
		const set<string, std::less<>>& ScriptedEntryOnlyPatternIds,
		MASTER_DOCUMENT& Out,
		string& strOutError);
};
NS_END
