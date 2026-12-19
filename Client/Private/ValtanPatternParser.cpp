// 발탄 편집 트리의 읽기 경계다. gameplay/presentation 저작 문서를 합치고 필요한 경로에서는 게시 Product와 대조한다.
// 이 파일은 Server 전투를 실행하거나 문서를 게시하지 않는다. 외부에 넘기는 뷰는 검증한 임시 값으로 교체한다.
// 아래 내부 parser는 출력을 중간까지 채울 수 있으므로 공개 Load의 임시 문서 안에서 사용한다.
// 공개 Load·표시 보조 함수와 결합 결과 뷰, admission 소유 상태를 구현한다.
#include "ValtanPatternTree.h"
#include "Client_StdDefines.h"

// Product 애니메이션 clip·binding 타입, clip 수 상한과 stage 환경 파서를 사용한다.
#include "Loading_BossValtanAnimationBinding.h"
// JSON 값의 타입별 읽기와 원본 문서 파싱·직렬화를 수행한다.
#include "DataJson.h"
// 기존 Encounter 참조 헤더의 포함 관계를 유지한다. 이 본문은 Encounter JSON을 직접 읽어 결합한다.
#include "EncounterPatternReference.h"
// Effect V2 binding을 읽어 패턴/stage 원본 범위와 연결한다.
#include "EffectV2_Document.h"
// Data 상대 경로를 저작 원본 경로로 해석하고 읽기 admission의 프로젝트 루트를 구한다.
#include "ProjectDataRoot.h"
// 게시된 발탄 Effect cue 문서와 scale/follow/stop 계약을 읽는다.
#include "ValtanPatternEffectCueDocument.h"
// scripted sequence 길이를 기존 Flow 문서의 MAX_SLOTS 제한과 맞춘다.
#include "ValtanPatternFlowDocument.h"

// ID 검색·중복/조건 집계·순서 정렬을 기존 목록 위에서 수행한다.

// 숫자의 유한성·정수 여부·절댓값 범위를 확인한다.
#include <cmath>
// 원본과 Product 파일을 binary 입력 스트림으로 읽는다.

// 패턴 후속 그래프의 깊이를 검사하는 재귀 callback을 보관한다.
// 표시용 순번과 JSON 숫자의 자릿수·정밀도를 지정한다.

// 허용·필수 JSON 필드 이름 묶음을 고정된 호출 인자로 전달한다.
// 정수/실수 변환 상한과 JSON 실수 직렬화 정밀도를 구한다.
// 표시 요약·JSON 숫자를 지역 설정의 소수점 표기와 분리한다.
#include <locale>
// stable ID의 정의·소유자·stage index를 결합하는 정렬 색인을 만든다.
// admission의 잠금 상태를 임시 unique_ptr로 준비해 성공한 객체에 넘긴다.

// 중복 ID와 방문 상태·참조 coverage를 검사한다.
// 표시 이름·패턴 요약·접촉 배열 JSON을 메모리 문자열로 구성한다.

// 필드 이름과 stable ID를 검사할 때 입력 문자열을 복사 없이 차용한다.
#include "ValtanPatternParser.h"
#include "ValtanPatternRules.h"

NS_BEGIN(Client::ValtanPatternReading)
// 종료되어야 하는 선택된 패턴에 적용하는 stage 그래프 검사다. action ID 색인과 인접 목록/진입 차수를 만든다.
// Kahn 방식으로 모든 노드를 소진할 수 있는지 확인한다. 명시적인 잡기 재시도 간선만 아래에서 제외한다.
// 호출 위치 · ValtanPatternReading::CValtanPatternParser::Parse_MasterDocument
bool_t Validate_FinitePatternStageGraph(const MASTER_PATTERN& Pattern, string& strOutError)
{
	map<string, size_t, std::less<>> StageByAction;

	for (size_t iStage = 0u; iStage < Pattern.Stages.size(); ++iStage)
	{
		// 판단 1. StageByAction의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!StageByAction.emplace(Pattern.Stages[iStage].strActionId, iStage).second)
		{
			strOutError = "finite stage graph has a duplicated action: " + Pattern.strPatternId;
			return false;
		}
	}

	vector<vector<size_t>> Successors(Pattern.Stages.size());
	vector<size_t> Incoming(Pattern.Stages.size(), 0u);

	for (size_t iStage = 0u; iStage < Pattern.Stages.size(); ++iStage)
	{
		const MASTER_STAGE& Stage = Pattern.Stages[iStage];
		const auto AddSuccessor = [&](const string& ActionId)
		{
			const auto Target = StageByAction.find(ActionId);

			// 판단 2. StageByAction의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
			if (StageByAction.end() == Target)
			{
				strOutError = "finite stage graph has a dangling action: " + Pattern.strPatternId + "/" + ActionId;
				return false;
			}

			// 판단 3. 잡기 패턴의 지정 재충전 분기는 Server가 반복을 소유한다. 이 좁은 예외만 유한 경로 검사에서 제외한다.
			if ((Pattern.strPatternId == "VALTAN_TRASH" || Pattern.strPatternId == "VALTAN_TRASH_CATCH_IF") &&
				(Stage.strStageId == "RETRY_EXHAUSTED" || Stage.strStageId == "CATCH_SLAM" ||
				 Stage.strStageId == "EXECUTE_TAIL") &&
				Pattern.Stages[Target->second].strStageId == "RECHARGE_WAIT_02" && Stage.Branches.size() == 1u &&
				Stage.Branches.front().strOutcome == "TIMEOUT")
			{
				return true;
			}

			Successors[iStage].push_back(Target->second);
			++Incoming[Target->second];
			return true;
		};
		const auto Timeout = std::find_if(
			Stage.Branches.begin(),
			Stage.Branches.end(),
			[](const Client::VALTAN_STAGE_BRANCH_VIEW& Branch)
			{
				return "TIMEOUT" == Branch.strOutcome;
			});

		// 판단 4. 분리 원본 검증에서 기본 연결은 TIMEOUT 대상과 같아야 한다.
		// TIMEOUT이 없으면 다음 stage의 순차 연결을 이 그래프에도 추가한다.
		if (Stage.Branches.end() == Timeout && iStage + 1u < Pattern.Stages.size() &&
			!AddSuccessor(Pattern.Stages[iStage + 1u].strActionId))
		{
			return false;
		}

		for (const Client::VALTAN_STAGE_BRANCH_VIEW& Branch : Stage.Branches)
		{
			if (Branch.strNextActionId.has_value() && !AddSuccessor(*Branch.strNextActionId))
			{
				return false;
			}
		}
	}

	// 도달하지 않는 대체 stage까지 진입 차수로 검사한다.
	// 이 검사는 재귀 호출이나 시간 상한에 의존하지 않고 순환 여부를 확인한다.
	vector<size_t> Ready;
	Ready.reserve(Pattern.Stages.size());

	for (size_t iStage = 0u; iStage < Incoming.size(); ++iStage)
	{
		if (0u == Incoming[iStage])
		{
			Ready.push_back(iStage);
		}
	}

	for (size_t iReady = 0u; iReady < Ready.size(); ++iReady)
	{
		// 판단 5. Ready에 넣을 값은 Successors[Ready[iReady]]의 각 항목에서 가져온다.
		for (const size_t iSuccessor : Successors[Ready[iReady]])
		{
			if (0u == --Incoming[iSuccessor])
			{
				Ready.push_back(iSuccessor);
			}
		}
	}

	if (Ready.size() != Pattern.Stages.size())
	{
		strOutError = "finite stage graph contains a cycle: " + Pattern.strPatternId;
		return false;
	}

	return true;
}
// 한 animation occurrence의 stable ID, clip 이름, 원본 ms와 재생 배율을 읽는다. 검증 후 값 필드를 채운다.
// 호출 위치 · ValtanPatternReading::CValtanPatternParser::Parse_MasterStage
bool_t CValtanPatternParser::Parse_MasterOccurrence(
	const DATA_JSON_VALUE& Value, Client::VALTAN_CLIP_OCCURRENCE_VIEW& Out, string& strOutError)
{
	if (!Has_ExactProperties(
			Value,
			{"clipOccurrenceId", "clip", "mappingBasis", "sourceStartMs", "playMs", "playRate", "repeatUntilStageEnd"}))
	{
		strOutError = "master animation occurrence has unexpected properties";
		return false;
	}

	const DATA_JSON_VALUE* pOccurrenceId = Required(Value, "clipOccurrenceId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pClip = Required(Value, "clip", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pBasis = Required(Value, "mappingBasis", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pSourceStart = Value.Find("sourceStartMs");
	const DATA_JSON_VALUE* pPlay = Value.Find("playMs");
	const DATA_JSON_VALUE* pRate = Value.Find("playRate");
	const DATA_JSON_VALUE* pRepeat = Required(Value, "repeatUntilStageEnd", DATA_JSON_TYPE::BOOLEAN);

	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (nullptr == pOccurrenceId || nullptr == pClip || nullptr == pBasis ||
		!Is_StableToken(pOccurrenceId->Get_String()) || !Is_StableToken(pClip->Get_String()) ||
		pBasis->Get_String().empty() || !Is_NonNegativeInteger(pSourceStart) || !Is_NonNegativeInteger(pPlay) ||
		!Is_FiniteNumber(pRate) || pRate->Get_Number() <= 0.05 || pRate->Get_Number() > 16.0 || nullptr == pRepeat)
	{
		strOutError = "master animation occurrence is invalid";
		return false;
	}

	Out.strClipOccurrenceId = pOccurrenceId->Get_String();
	Out.strClipName = pClip->Get_String();
	Out.strMappingBasis = pBasis->Get_String();
	Out.iSourceStartMs = static_cast<uint32_t>(pSourceStart->Get_Number());
	Out.iPlayMs = static_cast<uint32_t>(pPlay->Get_Number());
	Out.fPlayRate = static_cast<f32_t>(pRate->Get_Number());
	Out.bLoop = pRepeat->Get_Boolean();

	return true;
}

// 호환 Master stage의 gameplay 필수 필드와 잡기/action 입력 모양을 확인한다. 실제 Server 객체를 만들지 않는다.
// 호출 위치 · ValtanPatternReading::CValtanPatternParser::Parse_MasterStage
bool_t Validate_MasterStageGameplayShape(const DATA_JSON_VALUE& Value, string& strOutError)
{
	const initializer_list<string_view> NumericFields = {
		"hitOuterRadius",
		"hitInnerRadius",
		"hitAngleDegrees",
		"hitLength",
		"hitHalfWidth",
		"hitCount",
		"hitIntervalMs",
		"hitDelayMs",
		"pushRangeM",
		"pushMs",
		"downMs"};

	for (const string_view Field : NumericFields)
	{
		if (!Is_FiniteNumber(Value.Find(Field)))
		{
			strOutError = "master stage numeric field is invalid: " + string(Field);
			return false;
		}
	}

	const DATA_JSON_VALUE* pOffsets = Required(Value, "hitOffsetsMs", DATA_JSON_TYPE::ARRAY);
	const DATA_JSON_VALUE* pKnockdown = Required(Value, "knockdown", DATA_JSON_TYPE::BOOLEAN);
	const DATA_JSON_VALUE* pMotion = Value.Find("motion");
	const DATA_JSON_VALUE* pActions = Required(Value, "actions", DATA_JSON_TYPE::ARRAY);
	const DATA_JSON_VALUE* pPlayerResponse = Value.Find("playerResponse");
	const DATA_JSON_VALUE* pAttachmentSlot = Value.Find("attachmentSlot");
	const DATA_JSON_VALUE* pGripLocalOffset = Value.Find("gripLocalOffset");
	optional<Client::PLAYER_HAND_GRIP_LOCAL_OFFSET> GripLocalOffset;

	// 판단 1. pOffsets의 멤버 Get_Array에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pOffsets || nullptr == pKnockdown || nullptr == pMotion || nullptr == pActions ||
		(nullptr == pPlayerResponse) != (nullptr == pAttachmentSlot) ||
		(nullptr == pPlayerResponse) != (nullptr == pGripLocalOffset) ||
		!Read_PlayerHandGripLocalOffset(pGripLocalOffset, GripLocalOffset))
	{
		strOutError = "master stage gameplay fields are invalid";
		return false;
	}

	// 판단 2. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (nullptr != pPlayerResponse &&
		(!pPlayerResponse->Is_String() || !pAttachmentSlot->Is_String() || "CAPTURE" != pPlayerResponse->Get_String() ||
		 "BOSS_LEFT_HAND" != pAttachmentSlot->Get_String() || "NONE" == Read_String(Value, "hitShape") ||
		 0.0 != Read_Number(Value, "pushRangeM") || 0.0 != Read_Number(Value, "pushMs") || pKnockdown->Get_Boolean() ||
		 0.0 != Read_Number(Value, "downMs")))
	{
		strOutError = "master stage capture hit contract is invalid";
		return false;
	}

	// 판단 3. pOffsets->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& Offset : pOffsets->Get_Array())
	{
		if (!Is_NonNegativeInteger(&Offset))
		{
			strOutError = "master stage hitOffsetsMs is invalid";
			return false;
		}
	}

	if (!pMotion->Is_Null())
	{
		optional<Client::VALTAN_STAGE_MOTION_VIEW> Motion;

		if (!Read_StageMotion(pMotion, static_cast<uint32_t>(Read_Number(Value, "durationMs")), Motion))
		{
			strOutError = "master stage motion is invalid";
			return false;
		}
	}

	for (const DATA_JSON_VALUE& Action : pActions->Get_Array())
	{
		if ("RELEASE_GRABBED_PLAYERS" == Read_String(Action, "kind"))
		{
			// 예외 1. 붙잡힌 플레이어를 놓는 행동에는 트리거·행동·대상·해제 방식·속도·시간·회전 필드만 허용한다.
			// 예외 2. 트리거·대상·방식은 문자열, 속도와 회전은 유한한 수, 시간은 음이 아닌 정수여야 한다. 누락 또는 유형 오류면
			// 해제 행동 판독을 중단한다.
			if (!Has_ExactProperties(
					Action,
					{"trigger", "kind", "targetId", "releaseMode", "speedMps", "durationMs", "yawOffsetDegrees"}) ||
				nullptr == Required(Action, "trigger", DATA_JSON_TYPE::STRING) ||
				nullptr == Required(Action, "targetId", DATA_JSON_TYPE::STRING) ||
				nullptr == Required(Action, "releaseMode", DATA_JSON_TYPE::STRING) ||
				!Is_FiniteNumber(Action.Find("speedMps")) || !Is_NonNegativeInteger(Action.Find("durationMs")) ||
				!Is_FiniteNumber(Action.Find("yawOffsetDegrees")))
			{
				strOutError = "master grabbed-player release action is invalid";
				return false;
			}

			const string strTrigger = Read_String(Action, "trigger");
			const string strTargetId = Read_String(Action, "targetId");
			const string strReleaseMode = Read_String(Action, "releaseMode");
			const double fSpeedMps = Read_Number(Action, "speedMps");
			const double fDurationMs = Read_Number(Action, "durationMs");
			const double fYawOffsetDegrees = Read_Number(Action, "yawOffsetDegrees");
			const bool_t bHold =
				"HOLD" == strReleaseMode && 0.0 == fSpeedMps && 0.0 == fDurationMs && 0.0 == fYawOffsetDegrees;
			const bool_t bLaunch = ("OPPOSITE_KNOCKBACK" == strReleaseMode || "ARENA_EJECTION" == strReleaseMode) &&
								   fSpeedMps > 0.0 && fSpeedMps <= 50.0 && fDurationMs > 0.0 && fDurationMs <= 5000.0 &&
								   ("ARENA_EJECTION" == strReleaseMode || 0.0 == fYawOffsetDegrees);

			if (("ENTER" != strTrigger && "EXIT" != strTrigger) || "boss.attachment.left-hand" != strTargetId ||
				std::abs(fYawOffsetDegrees) > 180.0 || (!bHold && !bLaunch))
			{
				strOutError = "master grabbed-player release action is incoherent";
				return false;
			}

			continue;
		}

		if (!Has_ExactProperties(Action, {"trigger", "kind", "targetId", "value", "durationMs"}) ||
			nullptr == Required(Action, "trigger", DATA_JSON_TYPE::STRING) ||
			nullptr == Required(Action, "kind", DATA_JSON_TYPE::STRING) ||
			nullptr == Required(Action, "targetId", DATA_JSON_TYPE::STRING) || !Is_FiniteNumber(Action.Find("value")) ||
			!Is_NonNegativeInteger(Action.Find("durationMs")))
		{
			strOutError = "master stage action is invalid";
			return false;
		}
	}

	return true;
}

// camera 호출을 stage ms 범위 안에서 읽어 출력 목록에 추가한다. 함수가 기존 목록을 비우지는 않는다.
// 호출 위치 · ValtanPatternReading::CValtanPatternParser::Parse_MasterStage
bool_t Read_MasterCameraInvocations(
	const DATA_JSON_VALUE* pValue, const uint32_t iStageDurationMs, vector<Client::VALTAN_CAMERA_INVOCATION_VIEW>& Out)
{
	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 pValue의 JSON 형식을 먼저 확인한다.
	if (nullptr == pValue || !pValue->Is_Array())
	{
		return false;
	}

	set<string, std::less<>> InvocationIds;

	// 판단 2. pValue->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& Value : pValue->Get_Array())
	{
		if (!Has_ExactProperties(
				Value,
				{"cameraInvocationId", "cameraCueId", "trigger", "startOffsetMs", "durationPolicy", "durationMs"}))
		{
			return false;
		}

		const DATA_JSON_VALUE* pInvocationId = Required(Value, "cameraInvocationId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* pCueId = Required(Value, "cameraCueId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* pTrigger = Required(Value, "trigger", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* pDurationPolicy = Required(Value, "durationPolicy", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* pStartOffset = Value.Find("startOffsetMs");
		const DATA_JSON_VALUE* pDuration = Value.Find("durationMs");

		// 판단 2-1. InvocationIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (nullptr == pInvocationId || nullptr == pCueId || nullptr == pTrigger || nullptr == pDurationPolicy ||
			!Is_StableToken(pInvocationId->Get_String()) || !Is_StableToken(pCueId->Get_String()) ||
			"ENTER" != pTrigger->Get_String() || "EXPLICIT" != pDurationPolicy->Get_String() ||
			!Is_NonNegativeInteger(pStartOffset) || !Is_NonNegativeInteger(pDuration) ||
			!InvocationIds.insert(pInvocationId->Get_String()).second)
		{
			return false;
		}

		const uint64_t iEnd =
			static_cast<uint64_t>(pStartOffset->Get_Number()) + static_cast<uint64_t>(pDuration->Get_Number());

		if (iEnd > iStageDurationMs)
		{
			return false;
		}

		Client::VALTAN_CAMERA_INVOCATION_VIEW Invocation;
		Invocation.strCameraInvocationId = pInvocationId->Get_String();
		Invocation.strCameraCueId = pCueId->Get_String();
		Invocation.strTrigger = pTrigger->Get_String();
		Invocation.iStartOffsetMs = static_cast<uint32_t>(pStartOffset->Get_Number());
		Invocation.strDurationPolicy = pDurationPolicy->Get_String();
		Invocation.iDurationMs = static_cast<uint32_t>(pDuration->Get_Number());
		Out.push_back(std::move(Invocation));
	}

	return true;
}

// 호환 Master stage의 gameplay, 애니메이션, Effect 참조와 camera를 함께 읽는다.
// Out은 진행 중 채워지는 임시 값이며 실패 시 기존 stage를 보존하는 공개 저장 경계가 아니다.
// 호출 위치 · ValtanPatternReading::CValtanPatternParser::Parse_MasterPattern
bool_t CValtanPatternParser::Parse_MasterStage(const DATA_JSON_VALUE& Value, MASTER_STAGE& Out, string& strOutError)
{
	// 공통 stage 스키마와 잡기 응답 필드를 모두 가진 스키마 중 하나만 받는다.
	// 선택 필드가 아닌 미지의 속성이나 잡기 필드의 일부만 가진 조합은 거부한다.
	const bool_t bBaseShape = Has_ExactPropertiesWithOptional(
		Value,
		{"stageId",         "sequenceRole",     "actionId",       "stageKind",
		 "durationMs",      "hitShape",         "hitOuterRadius", "hitInnerRadius",
		 "hitAngleDegrees", "hitLength",        "hitHalfWidth",   "hitCount",
		 "hitIntervalMs",   "hitDelayMs",       "hitOffsetsMs",   "serverDamageProfileId",
		 "pushRangeM",      "pushMs",           "knockdown",      "downMs",
		 "motion",          "actions",          "branches",       "animation",
		 "effectRefs",      "cameraInvocations"},
		{"partDamagePolicy",
		 "counterProxy",
		 "bossResponse",
		 "hitAnchor",
		 "hitActivation",
		 "bodyVisibility",
		 "verticalOffsetM",
		 "sceneProfileOccurrences",
		 "lightOccurrences",
		 "attackContacts",
		 "aim"});
	const bool_t bCaptureShape = Has_ExactPropertiesWithOptional(
		Value,
		{"stageId",          "sequenceRole",   "actionId",        "stageKind",
		 "durationMs",       "hitShape",       "hitOuterRadius",  "hitInnerRadius",
		 "hitAngleDegrees",  "hitLength",      "hitHalfWidth",    "hitCount",
		 "hitIntervalMs",    "hitDelayMs",     "hitOffsetsMs",    "serverDamageProfileId",
		 "playerResponse",   "attachmentSlot", "gripLocalOffset", "pushRangeM",
		 "pushMs",           "knockdown",      "downMs",          "motion",
		 "actions",          "branches",       "animation",       "effectRefs",
		 "cameraInvocations"},
		{"partDamagePolicy",
		 "counterProxy",
		 "bossResponse",
		 "hitAnchor",
		 "hitActivation",
		 "bodyVisibility",
		 "verticalOffsetM",
		 "sceneProfileOccurrences",
		 "lightOccurrences",
		 "attackContacts",
		 "aim"});

	if (!bBaseShape && !bCaptureShape)
	{
		strOutError = "master stage has unexpected properties";
		return false;
	}

	// stage/role/action의 stable identity와 필수 배열·객체 타입을 확보한 뒤
	// 공통 gameplay 도형 검증을 호출한다. 아직 Out에 값을 게시하지 않는다.
	const DATA_JSON_VALUE* pStageId = Required(Value, "stageId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pRole = Required(Value, "sequenceRole", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pAction = Required(Value, "actionId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pKind = Required(Value, "stageKind", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pDuration = Value.Find("durationMs");
	const DATA_JSON_VALUE* pShape = Required(Value, "hitShape", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pDamage = Required(Value, "serverDamageProfileId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pAnimation = Required(Value, "animation", DATA_JSON_TYPE::OBJECT);
	const DATA_JSON_VALUE* pBranches = Required(Value, "branches", DATA_JSON_TYPE::ARRAY);
	const DATA_JSON_VALUE* pEffects = Required(Value, "effectRefs", DATA_JSON_TYPE::ARRAY);

	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (nullptr == pStageId || nullptr == pRole || nullptr == pAction || nullptr == pKind ||
		!Is_NonNegativeInteger(pDuration) || 0.0 == pDuration->Get_Number() || nullptr == pShape ||
		nullptr == pDamage || nullptr == pAnimation || nullptr == pBranches || nullptr == pEffects ||
		!Is_StableToken(pStageId->Get_String()) || !Is_StableToken(pRole->Get_String()) ||
		!Is_StableToken(pAction->Get_String()))
	{
		strOutError = "master stage identity is invalid";
		return false;
	}

	if (!Validate_MasterStageGameplayShape(Value, strOutError))
	{
		return false;
	}

	// animation의 NONE은 기존 본체 pose를 유지하는 표현이다.
	// 그 외에는 명시 occurrence 목록·반복 횟수·종료 정책을 함께 요구한다.
	const bool_t bSuppressAnimation = Has_ExactProperties(*pAnimation, {"mode"});
	const DATA_JSON_VALUE* pRepeatCount = nullptr;
	const DATA_JSON_VALUE* pEndPolicy = nullptr;
	const DATA_JSON_VALUE* pOccurrences = nullptr;

	if (bSuppressAnimation)
	{
		const DATA_JSON_VALUE* pMode = Required(*pAnimation, "mode", DATA_JSON_TYPE::STRING);

		if (nullptr == pMode || "NONE" != pMode->Get_String())
		{
			strOutError = "master stage animation mode is invalid";
			return false;
		}
	}
	else
	{
		if (!Has_ExactProperties(*pAnimation, {"repeatCount", "endPolicy", "occurrences"}))
		{
			strOutError = "master stage animation has unexpected properties";
			return false;
		}

		pRepeatCount = pAnimation->Find("repeatCount");
		pEndPolicy = Required(*pAnimation, "endPolicy", DATA_JSON_TYPE::STRING);
		pOccurrences = Required(*pAnimation, "occurrences", DATA_JSON_TYPE::ARRAY);

		if (!Is_NonNegativeInteger(pRepeatCount) || pRepeatCount->Get_Number() < 1.0 ||
			pRepeatCount->Get_Number() > MAX_BOSS_PATTERN_ANIMATION_CLIPS || nullptr == pOccurrences ||
			pOccurrences->Get_Array().empty() || nullptr == pEndPolicy ||
			("EXACT" != pEndPolicy->Get_String() && "HOLD_LAST_POSE" != pEndPolicy->Get_String() &&
			 "LOOP_TO_STAGE_END" != pEndPolicy->Get_String()) ||
			pOccurrences->Get_Array().size() > MAX_BOSS_PATTERN_ANIMATION_CLIPS)
		{
			strOutError = "master stage repeatCount/occurrences is invalid";
			return false;
		}
	}

	// 검사한 identity와 시간·애니메이션 정책을 임시 Out에 옮긴다.
	// 이 뒤 실패에서는 여기까지 채운 값이 남으므로 상위 parser가 임시 stage로 사용한다.
	Out.strStageId = pStageId->Get_String();
	Out.strSequenceRole = pRole->Get_String();
	Out.strActionId = pAction->Get_String();
	Out.strStageKind = pKind->Get_String();
	Out.iDurationMs = static_cast<uint32_t>(pDuration->Get_Number());

	const DATA_JSON_VALUE* pVerticalOffset = Value.Find("verticalOffsetM");

	if (nullptr != pVerticalOffset && (!Is_FiniteNumber(pVerticalOffset) || 0.0 == pVerticalOffset->Get_Number() ||
									   std::fabs(pVerticalOffset->Get_Number()) > 100.0))
	{
		strOutError = "master stage verticalOffsetM is invalid";
		return false;
	}

	Out.fVerticalOffsetM = nullptr == pVerticalOffset ? 0.f : static_cast<f32_t>(pVerticalOffset->Get_Number());
	Out.bSuppressAnimation = bSuppressAnimation;
	Out.iRepeatCount = bSuppressAnimation ? 0u : static_cast<uint32_t>(pRepeatCount->Get_Number());
	Out.strAnimationEndPolicy = bSuppressAnimation ? "NONE" : pEndPolicy->Get_String();

	if (!Read_StageBodyVisibility(
			Value.Find("bodyVisibility"),
			Out.iDurationMs,
			Out.bHasBodyHiddenWindow,
			Out.iBodyHiddenFromMs,
			Out.iBodyHiddenToMs))
	{
		strOutError = "master stage bodyVisibility is invalid";
		return false;
	}

	// 일반 피해와 잡기 응답을 구분해 손 부착 오프셋 존재 여부를 맞춘다.
	// 잡기 스키마가 아니면 DAMAGE/NONE 기본값을 사용한다.
	Out.strHitShape = pShape->Get_String();
	Out.strServerDamageProfileId = pDamage->Get_String();
	Out.strPlayerResponse = bCaptureShape ? Read_String(Value, "playerResponse") : "DAMAGE";
	Out.strAttachmentSlot = bCaptureShape ? Read_String(Value, "attachmentSlot") : "NONE";

	if (!Read_PlayerHandGripLocalOffset(Value.Find("gripLocalOffset"), Out.GripLocalOffset) ||
		(bCaptureShape != Out.GripLocalOffset.has_value()))
	{
		strOutError = "master stage gripLocalOffset is invalid";
		return false;
	}

	// 판단 2. 도형·hit 일정·밀어내기 수치를 먼저 읽고 이동·action·분기·응답·환경을 결합한다.
	// 각 reader가 Out을 채우므로 전체 조건식의 단락 평가와 호출 순서가 실패 경계를 결정한다.
	// 예외 1. 타격 형상의 치수와 타격 횟수·간격·지연, 접촉 목록을 해당 실수·정수·목록 형식으로 읽어야 한다.
	// 예외 2. 밀침·다운과 조준·이동·행동·카메라 호출도 같은 단계 후보에 속한다. 어느 부분이든 판독 실패하면 그 단계의
	// 게임플레이 값을 승인하지 않는다.
	if (!Read_RequiredFiniteFloat(Value, "hitOuterRadius", Out.fHitOuterRadius) ||
		!Read_RequiredFiniteFloat(Value, "hitInnerRadius", Out.fHitInnerRadius) ||
		!Read_RequiredFiniteFloat(Value, "hitAngleDegrees", Out.fHitAngleDegrees) ||
		!Read_RequiredFiniteFloat(Value, "hitLength", Out.fHitLength) ||
		!Read_RequiredFiniteFloat(Value, "hitHalfWidth", Out.fHitHalfWidth) ||
		!Read_RequiredUInt32(Value, "hitCount", Out.iHitCount) ||
		!Read_RequiredUInt32(Value, "hitIntervalMs", Out.iHitIntervalMs) ||
		!Read_RequiredUInt32(Value, "hitDelayMs", Out.iHitDelayMs) ||
		!Read_RequiredHitOffsets(Value, Out.HitOffsetsMs) ||
		!Client::Parse_ValtanStageAttackContacts(Value.Find("attackContacts"), Out.AttackContacts) ||
		!Read_RequiredFiniteFloat(Value, "pushRangeM", Out.fPushRangeM) ||
		!Read_RequiredUInt32(Value, "pushMs", Out.iPushMs) || !Read_RequiredUInt32(Value, "downMs", Out.iDownMs) ||
		!Read_StageAim(
			Value.Find("aim"),
			Out.iDurationMs,
			Out.strAimTargetPolicy,
			Out.bHasAimEnd,
			Out.iAimEndMs,
			Out.bHasAimResponseScale,
			Out.fAimResponseScale) ||
		!Read_StageMotion(Value.Find("motion"), Out.iDurationMs, Out.Motion) ||
		!Read_StageActions(Value.Find("actions"), Out.iDurationMs, Out.Actions) ||
		!Read_StageBranches(pBranches, Out.Branches) ||
		!Has_ValidNavigationBlockedCapture(Out.Branches, Out.strPlayerResponse) ||
		!Read_StageGameplayExtensions(Value, Out.strPartDamagePolicy, Out.CounterProxy, Out.BossResponse) ||
		!Read_StageHitAuthority(
			Value,
			Out.iDurationMs,
			Out.bHasHitAnchor,
			Out.strHitAnchorKind,
			Out.fHitAnchorForwardOffsetM,
			Out.fHitAnchorRightOffsetM,
			Out.fHitAnchorYawOffsetDegrees,
			Out.bHasHitActivation,
			Out.iHitActivationStartMs,
			Out.iHitActivationLifetimeMs) ||
		!Read_MasterCameraInvocations(Value.Find("cameraInvocations"), Out.iDurationMs, Out.CameraInvocations) ||
		!Client::Parse_BossStageEnvironment(
			Value,
			Out.SceneProfileOccurrences,
			Out.LightOccurrences,
			strOutError,
			Out.iDurationMs))
	{
		strOutError = "master stage gameplay values are invalid";
		return false;
	}

	// 누적 피해 반응은 ACTIVE stage의 threshold 분기 하나와 연결한다.
	// 높이 오프셋·이동·counter proxy의 종류도 stage 역할과 충돌하지 않아야 한다.
	const size_t iHealthThresholdCount = static_cast<size_t>(std::count_if(
		Out.Branches.begin(),
		Out.Branches.end(),
		[](const Client::VALTAN_STAGE_BRANCH_VIEW& Branch)
		{
			return "HEALTH_DAMAGE_THRESHOLD_REACHED" == Branch.strOutcome;
		}));

	// 예외 1. 보스 반응은 ACTIVE와 체력 임계 하나가 짝이고, 반응이 없으면 임계도 없어야 한다. 높이 오프셋은 허용된
	// 반응에서만 쓰며 별도 이동과 겹칠 수 없다.
	// 예외 2. 전방 부채꼴 카운터는 WINDUP/ACTIVE, 로컬 원형은 WINDUP에서만 허용한다. 조합이 맞지 않으면
	// 마스터 단계가 실패한다.
	if ((Out.BossResponse.has_value() && ("ACTIVE" != Out.strStageKind || 1u != iHealthThresholdCount)) ||
		(!Out.BossResponse.has_value() && 0u != iHealthThresholdCount) ||
		(0.f != Out.fVerticalOffsetM &&
		 ((!Out.BossResponse.has_value() && !Has_ClosedStaggerStageResponse(Value)) || Out.Motion.has_value())) ||
		(Out.CounterProxy.has_value() &&
		 (("BOSS_FORWARD_ARC" == Out.CounterProxy->strKind && "WINDUP" != Out.strStageKind &&
		   "ACTIVE" != Out.strStageKind) ||
		  ("BOSS_LOCAL_CIRCLE" == Out.CounterProxy->strKind && "WINDUP" != Out.strStageKind))))
	{
		strOutError = "master stage response/proxy contract is invalid";
		return false;
	}

	// 명시 attackContacts는 Shared의 시각/횟수 검증을 거친다.
	// 지속 활성 hit, 지원하지 않는 이동, 잡기 응답이나 NONE 도형과 함께 사용할 수 없다.
	if (!LostArk::Shared::Validate_StageAttackContacts(
			Out.AttackContacts,
			Out.iDurationMs,
			Out.HitOffsetsMs,
			Out.iHitCount,
			Out.iHitDelayMs,
			Out.iHitIntervalMs) ||
		(!Out.AttackContacts.empty() &&
		 (Out.bHasHitActivation || (Out.Motion.has_value() && Out.Motion->strKind != "TO_ARENA_CENTER") ||
		  Out.strPlayerResponse != "DAMAGE" || Out.strHitShape == "NONE")))
	{
		strOutError = "master stage attackContacts contract is invalid";
		return false;
	}

	// hit 시계는 명시 offset pulse, delay+interval pulse, 지속 활성 구간으로 나눈다.
	// pulse의 마지막 hit는 stage 종료 전이고, NONE 도형의 빈 hit 표현도 별도로 허용한다.
	const bool_t bHasExplicitOffsets = !Out.HitOffsetsMs.empty();
	const bool_t bValidPulse =
		!Out.bHasHitActivation &&
		((bHasExplicitOffsets && Out.HitOffsetsMs.size() == Out.iHitCount && 0u == Out.iHitIntervalMs &&
		  0u == Out.iHitDelayMs && Out.HitOffsetsMs.back() < Out.iDurationMs) ||
		 (!bHasExplicitOffsets && Out.iHitCount > 0u &&
		  (1u == Out.iHitCount ? 0u == Out.iHitIntervalMs : Out.iHitIntervalMs > 0u) &&
		  static_cast<uint64_t>(Out.iHitDelayMs) + static_cast<uint64_t>(Out.iHitCount - 1u) * Out.iHitIntervalMs <
			  Out.iDurationMs));
	const bool_t bValidActive = Out.bHasHitActivation && !bHasExplicitOffsets && 0u == Out.iHitCount &&
								0u == Out.iHitIntervalMs && 0u == Out.iHitDelayMs;
	const bool_t bEmptyHit = "NONE" == Out.strHitShape && !Out.bHasHitAnchor && !Out.bHasHitActivation &&
							 !bHasExplicitOffsets && 0u == Out.iHitCount && 0u == Out.iHitIntervalMs &&
							 0u == Out.iHitDelayMs;

	if (!bEmptyHit && !bValidPulse && !bValidActive)
	{
		strOutError = "master stage hit authority/schedule is invalid";
		return false;
	}

	Out.bKnockdown = Required(Value, "knockdown", DATA_JSON_TYPE::BOOLEAN)->Get_Boolean();

	// 포탈 돌진의 hit는 retarget 지연부터 이동 종료 전까지 50 ms 간격의 전체 offset과 정확히 대응해야 한다.
	if (Out.Motion.has_value() && "PORTAL_TARGET_RUSH" == Out.Motion->strKind)
	{
		const VALTAN_STAGE_MOTION_VIEW& Motion = *Out.Motion;
		const double fTravelEndMs =
			static_cast<double>(Motion.iRetargetDelayMs) +
			static_cast<double>(Motion.fDistance) / static_cast<double>(Motion.fSpeedMps) * 1000.0;
		uint32_t iExpectedOffsetMs = Motion.iRetargetDelayMs;

		// 판단 3. Out.HitOffsetsMs에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
		if (Out.HitOffsetsMs.empty())
		{
			strOutError = "portal target-rush requires explicit swept-hit offsets";
			return false;
		}

		for (const uint32_t iOffsetMs : Out.HitOffsetsMs)
		{
			if (iOffsetMs != iExpectedOffsetMs || static_cast<double>(iOffsetMs) >= fTravelEndMs)
			{
				strOutError = "portal target-rush hit offsets must cover only its 50 ms travel samples";
				return false;
			}

			iExpectedOffsetMs += 50u;
		}

		if (static_cast<double>(iExpectedOffsetMs) + 0.000001 < fTravelEndMs)
		{
			strOutError = "portal target-rush hit offsets do not cover its full travel";
			return false;
		}
	}

	// clip occurrence는 입력 순서로 쌓되 stage 안의 stable ID 중복을 거부한다.
	// 아래 repeatCount 검사는 반복 목록의 크기와 clip 이름까지 대조한다.
	set<string, std::less<>> OccurrenceIds;

	// 판단 4. pOccurrences의 참조를 얻은 경우에만 멤버 Get_Array에 접근한다.
	if (nullptr != pOccurrences)
	{
		// 판단 4-1. Out.Occurrences에 넣을 값은 pOccurrences->Get_Array()의 각 항목에서 가져온다.
		for (const DATA_JSON_VALUE& OccurrenceValue : pOccurrences->Get_Array())
		{
			Client::VALTAN_CLIP_OCCURRENCE_VIEW Occurrence;

			// 판단 4-1-1. OccurrenceIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (!Parse_MasterOccurrence(OccurrenceValue, Occurrence, strOutError) ||
				!OccurrenceIds.insert(Occurrence.strClipOccurrenceId).second)
			{
				if (strOutError.empty())
				{
					strOutError = "master stage duplicates a clip occurrence";
				}

				return false;
			}

			Out.Occurrences.push_back(std::move(Occurrence));
		}
	}

	// repeatCount는 한 clip을 반복한다는 저작 계약이다. 임의 occurrence 목록의 표시 개수가 아니다.
	// 공통 Master 검증에서 occurrence 개수와 clip 이름을 맞춰 도구마다 다른 타임라인을 만들지 않게 한다.
	if (1u < Out.iRepeatCount)
	{
		if (Out.Occurrences.size() != Out.iRepeatCount)
		{
			strOutError = "master repeatCount must own exactly its explicit occurrences: " + Out.strActionId;
			return false;
		}

		const string& strRepeatedClip = Out.Occurrences.front().strClipName;

		if (std::any_of(
				Out.Occurrences.begin(),
				Out.Occurrences.end(),
				[&strRepeatedClip](const Client::VALTAN_CLIP_OCCURRENCE_VIEW& Occurrence)
				{
					return Occurrence.strClipName != strRepeatedClip;
				}))
		{
			strOutError = "master repeatCount occurrences must use one clip: " + Out.strActionId;
			return false;
		}
	}

	// Effect 참조는 종류와 ID의 쌍으로 중복을 확인한다.
	// INDEPENDENT_EFFECT는 identity만, CUE_BINDING은 별도의 cueProjection도 소유한다.
	set<string, std::less<>> EffectReferenceIds;

	// 판단 5. pEffects->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& EffectValue : pEffects->Get_Array())
	{
		const DATA_JSON_VALUE* pType = Required(EffectValue, "refType", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* pId = Required(EffectValue, "refId", DATA_JSON_TYPE::STRING);

		// 판단 5-1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
		if (nullptr == pType || nullptr == pId ||
			("CUE_BINDING" != pType->Get_String() && "INDEPENDENT_EFFECT" != pType->Get_String()) ||
			!Is_StableToken(pId->Get_String()) ||
			!EffectReferenceIds.insert(pType->Get_String() + ":" + pId->Get_String()).second)
		{
			strOutError = "master effect reference is invalid or duplicated";
			return false;
		}

		MASTER_EFFECT_REFERENCE Reference;
		Reference.strType = pType->Get_String();
		Reference.strId = pId->Get_String();

		if ("INDEPENDENT_EFFECT" == Reference.strType)
		{
			if (!Has_ExactProperties(EffectValue, {"refType", "refId"}))
			{
				strOutError = "master independent Effect reference has unexpected properties";
				return false;
			}
		}
		else
		{
			if (!Has_ExactProperties(EffectValue, {"refType", "refId", "cueProjection"}))
			{
				strOutError = "master cue reference has unexpected properties";
				return false;
			}

			const DATA_JSON_VALUE* pProjection = Required(EffectValue, "cueProjection", DATA_JSON_TYPE::OBJECT);

			// 판단 5-2. pProjection의 멤버 Find에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
			if (nullptr == pProjection)
			{
				strOutError = "master cueProjection contract is invalid";
				return false;
			}

			// 판단 5-3. timingBasis가 있으면 STAGE_CLOCK 표현으로만 읽는다.
			// 시작은 stage 내부 ms이고 선택 끝 시각은 시작 초과·600000ms 이하만 여기서 검사한다.
			if (nullptr != pProjection->Find("timingBasis"))
			{
				const DATA_JSON_VALUE* pTimingBasis = Required(*pProjection, "timingBasis", DATA_JSON_TYPE::STRING);
				const DATA_JSON_VALUE* pStageOffset = pProjection->Find("stageOffsetMs");

				if (!Has_ExactPropertiesWithOptional(*pProjection, {"timingBasis", "stageOffsetMs"}, {"stageEndMs"}) ||
					nullptr == pTimingBasis || "STAGE_CLOCK" != pTimingBasis->Get_String() ||
					!Is_NonNegativeInteger(pStageOffset) ||
					pStageOffset->Get_Number() >= static_cast<double>(Out.iDurationMs))
				{
					strOutError = "master stage-clock cueProjection values are invalid";
					return false;
				}

				const auto* end = pProjection->Find("stageEndMs");
				Reference.bHasSourceEnd = end && !end->Is_Null();

				if (Reference.bHasSourceEnd &&
					(!Is_NonNegativeInteger(end) || end->Get_Number() <= pStageOffset->Get_Number() ||
					 end->Get_Number() > 600000.0))
				{
					strOutError = "master stage-clock end leaves Stage";
					return false;
				}

				Reference.iSourceEndMs = Reference.bHasSourceEnd ? static_cast<uint32_t>(end->Get_Number()) : 0u;
				Reference.bUsesStageClock = true;
				Reference.iStageOffsetMs = static_cast<uint32_t>(pStageOffset->Get_Number());
				Out.EffectReferences.push_back(std::move(Reference));
				continue;
			}

			// clip 기준 cue는 clipOccurrenceId와 원본 내부 시작/선택 끝 시각, mappingBasis를 보관한다.
			// 여기서는 필드 형식을 읽으며 실제 occurrence 결합은 상위 문서 대조가 맡는다.
			if (!Has_ExactProperties(
					*pProjection,
					{"clipOccurrenceId", "sourceStartMs", "sourceEndMs", "mappingBasis"}))
			{
				strOutError = "master cueProjection contract is invalid";
				return false;
			}

			const DATA_JSON_VALUE* pClipOccurrence = Required(*pProjection, "clipOccurrenceId", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* pSourceStart = pProjection->Find("sourceStartMs");
			const DATA_JSON_VALUE* pSourceEnd = pProjection->Find("sourceEndMs");
			const DATA_JSON_VALUE* pMappingBasis = Required(*pProjection, "mappingBasis", DATA_JSON_TYPE::STRING);

			// 판단 5-4. pClipOccurrence의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == pClipOccurrence || !Is_StableToken(pClipOccurrence->Get_String()) ||
				!Is_NonNegativeInteger(pSourceStart) || nullptr == pSourceEnd ||
				(!pSourceEnd->Is_Null() && !Is_NonNegativeInteger(pSourceEnd)) || nullptr == pMappingBasis ||
				pMappingBasis->Get_String().empty())
			{
				strOutError = "master cueProjection values are invalid";
				return false;
			}

			Reference.strClipOccurrenceId = pClipOccurrence->Get_String();
			Reference.iSourceStartMs = static_cast<uint32_t>(pSourceStart->Get_Number());
			Reference.bHasSourceEnd = !pSourceEnd->Is_Null();
			Reference.iSourceEndMs = Reference.bHasSourceEnd ? static_cast<uint32_t>(pSourceEnd->Get_Number()) : 0u;
			Reference.strMappingBasis = pMappingBasis->Get_String();
		}

		Out.EffectReferences.push_back(std::move(Reference));
	}

	return true;
}

// Parse_SplitMasterDocument가 결합한 두 저작본의 한 행이다. 여기서 빌린 JSON 주소는
// 이 호출 동안에만 사용한다. 다음 단계에서 참조할 패턴 ID와 표시 이름은 임시 패턴이 소유한다.
static bool_t Read_MasterIdentity(const DATA_JSON_VALUE& Value, MASTER_PATTERN& Out, string& strOutError)
{
	if (!Has_ExactPropertiesWithOptional(
			Value,
			{"patternId",
			 "category",
			 "minimumPhase",
			 "maximumPhase",
			 "targetPolicy",
			 "aimPolicy",
			 "displayName",
			 "actionId",
			 "sourceActionIds",
			 "sourceSequenceIndex",
			 "presentationSources",
			 "selectionMode",
			 "minimumHealthBar",
			 "maximumHealthBar",
			 "triggerHealthBar",
			 "triggerOrder",
			 "armorRequirement",
			 "phaseRequirement",
			 "invulnerableWhileRunning",
			 "selectionWeight",
			 "maximumConsecutiveUses",
			 "minimumRange",
			 "maximumRange",
			 "serverMotion",
			 "reactions",
			 "cameraCueIds",
			 "worldEventTriggerRefs",
			 "stages"},
			{"finale", "verticalOffsetM"}))
	{
		strOutError = "master pattern has unexpected properties";
		return false;
	}

	const auto* pId = Required(Value, "patternId", DATA_JSON_TYPE::STRING);
	const auto* pDisplay = Required(Value, "displayName", DATA_JSON_TYPE::STRING);
	const auto* pAction = Required(Value, "actionId", DATA_JSON_TYPE::STRING);
	const auto* pSourceSequence = Value.Find("sourceSequenceIndex");
	const auto* pStages = Required(Value, "stages", DATA_JSON_TYPE::ARRAY);

	// 판단 1. 이름은 화면에서 읽고 두 ID는 다른 문서와 연결할 때 사용한다.
	if (!pId || !Is_StableToken(pId->Get_String()) || !pDisplay || pDisplay->Get_String().empty() || !pAction ||
		!Is_StableToken(pAction->Get_String()))
	{
		strOutError = "master pattern identity is invalid";
		return false;
	}

	// 판단 2. 연출 출처를 나중에 채우는 수동 패턴도 단계가 한 개 이상 있어야 편집할 수 있다.
	if (!Is_NonNegativeInteger(pSourceSequence) || pSourceSequence->Get_Number() > 4096.0 || !pStages ||
		pStages->Get_Array().empty())
	{
		strOutError = "master pattern identity is invalid";
		return false;
	}

	Out.strPatternId = pId->Get_String();
	Out.strDisplayName = pDisplay->Get_String();
	Out.strActionId = pAction->Get_String();
	Out.iSourceSequenceIndex = static_cast<uint32_t>(pSourceSequence->Get_Number());

	return true;
}

// 발탄의 원본에서 기믹 발동 줄은 trigger.healthBar에 있다. 두 문서를 합칠 때 triggerHealthBar가 된다.
// 예를 들어 VALTAN_ARENA_BREAK_109의 이름은 그대로 두고 115줄을 지정할 수 있다.
// 이 값은 편집기에서 쓴다. 서버는 게시된 PATTERN 행을 읽어 같은 기준을 따로 보관한다.
static bool_t Read_MasterSelection(const DATA_JSON_VALUE& Value, MASTER_PATTERN& Out, string& strOutError)
{
	for (const string_view Field :
		 {"category", "targetPolicy", "aimPolicy", "selectionMode", "armorRequirement", "phaseRequirement"})
	{
		const DATA_JSON_VALUE* pText = Required(Value, Field, DATA_JSON_TYPE::STRING);

		if (nullptr == pText || pText->Get_String().empty())
		{
			strOutError = "master pattern string field is invalid: " + string(Field);
			return false;
		}
	}

	for (const string_view Field :
		 {"minimumPhase",
		  "maximumPhase",
		  "minimumHealthBar",
		  "maximumHealthBar",
		  "triggerHealthBar",
		  "triggerOrder",
		  "selectionWeight",
		  "maximumConsecutiveUses"})
	{
		if (!Is_NonNegativeInteger(Value.Find(Field)))
		{
			strOutError = "master pattern integer field is invalid: " + string(Field);
			return false;
		}
	}

	// 판단 1. 높이 필드를 생략하면 0m로 둔다. 명시했다면 실제로 높이가 변하는 유한한 값이어야 한다.
	const auto* pVerticalOffset = Value.Find("verticalOffsetM");

	if (pVerticalOffset && (!Is_FiniteNumber(pVerticalOffset) || pVerticalOffset->Get_Number() == 0.0 ||
							std::fabs(pVerticalOffset->Get_Number()) > 100.0))
	{
		strOutError = "master pattern selection/motion fields are invalid";
		return false;
	}

	if (!Is_FiniteNumber(Value.Find("minimumRange")) || !Is_FiniteNumber(Value.Find("maximumRange")) ||
		!Required(Value, "invulnerableWhileRunning", DATA_JSON_TYPE::BOOLEAN))
	{
		strOutError = "master pattern selection/motion fields are invalid";
		return false;
	}

	Out.strCategory = Required(Value, "category", DATA_JSON_TYPE::STRING)->Get_String();
	Out.iMinimumPhase = static_cast<uint32_t>(Value.Find("minimumPhase")->Get_Number());
	Out.iMaximumPhase = static_cast<uint32_t>(Value.Find("maximumPhase")->Get_Number());
	Out.strTargetPolicy = Required(Value, "targetPolicy", DATA_JSON_TYPE::STRING)->Get_String();
	Out.strAimPolicy = Required(Value, "aimPolicy", DATA_JSON_TYPE::STRING)->Get_String();
	Out.strSelectionMode = Required(Value, "selectionMode", DATA_JSON_TYPE::STRING)->Get_String();
	Out.iMinimumHealthBar = static_cast<int32_t>(Value.Find("minimumHealthBar")->Get_Number());
	Out.iMaximumHealthBar = static_cast<int32_t>(Value.Find("maximumHealthBar")->Get_Number());
	Out.iTriggerHealthBar = static_cast<int32_t>(Value.Find("triggerHealthBar")->Get_Number());
	Out.iTriggerOrder = static_cast<uint32_t>(Value.Find("triggerOrder")->Get_Number());
	Out.strArmorRequirement = Required(Value, "armorRequirement", DATA_JSON_TYPE::STRING)->Get_String();
	Out.strPhaseRequirement = Required(Value, "phaseRequirement", DATA_JSON_TYPE::STRING)->Get_String();
	Out.bInvulnerableWhileRunning = Required(Value, "invulnerableWhileRunning", DATA_JSON_TYPE::BOOLEAN)->Get_Boolean();
	Out.iSelectionWeight = static_cast<uint32_t>(Value.Find("selectionWeight")->Get_Number());
	Out.iMaximumConsecutiveUses = static_cast<uint32_t>(Value.Find("maximumConsecutiveUses")->Get_Number());
	Out.fMinimumRange = static_cast<f32_t>(Value.Find("minimumRange")->Get_Number());
	Out.fMaximumRange = static_cast<f32_t>(Value.Find("maximumRange")->Get_Number());
	Out.fVerticalOffsetM = nullptr == pVerticalOffset ? 0.f : static_cast<f32_t>(pVerticalOffset->Get_Number());

	// 판단 2. 도약 경로 자체를 먼저 읽는다. 이륙과 착지가 들어갈 단계의 길이는 모든 단계가 모인 뒤 확인한다.
	if (!Read_PatternServerMotion(Value.Find("serverMotion"), Out.ServerMotion))
	{
		strOutError = "master serverMotion is invalid";
		return false;
	}

	if (!Read_PatternFinale(Value.Find("finale"), Out.Finale) ||
		(Out.Finale.has_value() && Out.bInvulnerableWhileRunning))
	{
		strOutError = "master serverMotion/finale values are invalid";
		return false;
	}

	return true;
}

// 같은 원본 동작을 두 시퀀스에서 쓸 수 있다. 출처를 구분할 때는 동작 ID, 시퀀스 순번, 역할을 함께 본다.
static bool_t Read_MasterSources(const DATA_JSON_VALUE& Value, MASTER_PATTERN& Out, string& strOutError)
{
	const auto* pActions = Required(Value, "sourceActionIds", DATA_JSON_TYPE::ARRAY);
	const auto* pSources = Required(Value, "presentationSources", DATA_JSON_TYPE::ARRAY);

	// 판단 1. 이름만 붙인 수동 패턴은 두 배열을 비우고 순번을 0으로 둔다. 임의의 대기 동작을 넣지 않는다.
	if (Out.strSelectionMode == "AUDITION_ONLY" && Out.iSourceSequenceIndex == 0u && pActions &&
		pActions->Get_Array().empty() && pSources && pSources->Get_Array().empty())
	{
		return true;
	}

	if (!pActions || pActions->Get_Array().empty())
	{
		strOutError = "master sourceActionIds is invalid";
		return false;
	}

	for (const auto& Id : pActions->Get_Array())
	{
		if (!Is_NonNegativeInteger(&Id) || Id.Get_Number() == 0.0)
		{
			strOutError = "master sourceActionIds is invalid";
			return false;
		}

		Out.SourceActionIds.push_back(static_cast<uint32_t>(Id.Get_Number()));
	}

	if (!pSources || pSources->Get_Array().empty())
	{
		strOutError = "master presentationSources is invalid";
		return false;
	}

	set<tuple<uint32_t, uint32_t, string>> Identities;

	for (const auto& Source : pSources->Get_Array())
	{
		const auto* pId = Source.Find("sourceActionId");
		const auto* pIndex = Source.Find("sequenceIndex");
		const auto* pRole = Required(Source, "role", DATA_JSON_TYPE::STRING);

		if (!Has_ExactProperties(Source, {"sourceActionId", "sequenceIndex", "role"}) || !Is_NonNegativeInteger(pId) ||
			pId->Get_Number() == 0.0 || !Is_NonNegativeInteger(pIndex) || pIndex->Get_Number() > 4096.0 || !pRole)
		{
			strOutError = "master presentation source row is invalid";
			return false;
		}

		// 판단 2. 세 값이 모두 같은 행만 중복이다. 같은 동작에 붙은 다른 역할은 보존한다.
		Client::VALTAN_PRESENTATION_SOURCE_VIEW Entry;
		Entry.iSourceActionId = static_cast<uint32_t>(pId->Get_Number());
		Entry.iSequenceIndex = static_cast<uint32_t>(pIndex->Get_Number());
		Entry.strRole = pRole->Get_String();

		if (!Identities.emplace(Entry.iSourceActionId, Entry.iSequenceIndex, Entry.strRole).second)
		{
			strOutError = "master presentation source row is duplicated";
			return false;
		}

		Out.PresentationSources.push_back(std::move(Entry));
	}

	return true;
}

// 여기서는 참조의 모양과 중복만 확인한다. 뒤에 있는 단계를 가리킬 수 있어 소유 관계는 단계 수집 후에 검사한다.
static bool_t Read_MasterReferences(const DATA_JSON_VALUE& Value, MASTER_PATTERN& Out, string& strOutError)
{
	const DATA_JSON_VALUE* pReactions = Required(Value, "reactions", DATA_JSON_TYPE::ARRAY);
	const DATA_JSON_VALUE* pCameraCues = Required(Value, "cameraCueIds", DATA_JSON_TYPE::ARRAY);
	const DATA_JSON_VALUE* pWorldRefs = Required(Value, "worldEventTriggerRefs", DATA_JSON_TYPE::ARRAY);

	if (nullptr == pReactions || nullptr == pCameraCues || nullptr == pWorldRefs)
	{
		strOutError = "master reactions/cue references are invalid";
		return false;
	}

	set<string, std::less<>> ReactionIdentities;

	// 판단 1. 같은 단계라도 반응 조건이 다르면 별개다. 중복 키에 triggerKind와 stageId를 함께 쓴다.
	for (const DATA_JSON_VALUE& Reaction : pReactions->Get_Array())
	{
		const DATA_JSON_VALUE* pTrigger = Required(Reaction, "triggerKind", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* pStage = Required(Reaction, "stageId", DATA_JSON_TYPE::STRING);

		// 판단 1-1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
		if (!Has_ExactProperties(Reaction, {"triggerKind", "stageId"}) || nullptr == pTrigger || nullptr == pStage ||
			!Is_StableToken(pTrigger->Get_String()) || !Is_StableToken(pStage->Get_String()) ||
			!ReactionIdentities.insert(pTrigger->Get_String() + ":" + pStage->Get_String()).second)
		{
			strOutError = "master reaction is invalid or duplicated";
			return false;
		}

		Client::VALTAN_PATTERN_REACTION_VIEW ReactionView;
		ReactionView.strTriggerKind = pTrigger->Get_String();
		ReactionView.strStageId = pStage->Get_String();
		Out.Reactions.push_back(std::move(ReactionView));
	}

	// cameraCueIds는 cue ID 자체로 중복을 판정한다. 여기서 카메라 리소스를 열지는 않는다.
	set<string, std::less<>> CameraCueIdentities;

	for (const DATA_JSON_VALUE& CameraCue : pCameraCues->Get_Array())
	{
		// 판단 2. 한 패턴이 같은 카메라 큐를 두 번 실행하지 않도록 ID로 중복을 막는다.
		if (!CameraCue.Is_String() || !Is_StableToken(CameraCue.Get_String()) ||
			!CameraCueIdentities.insert(CameraCue.Get_String()).second)
		{
			strOutError = "master cameraCueIds is invalid or duplicated";
			return false;
		}

		Out.CameraCueIds.push_back(CameraCue.Get_String());
	}

	// 월드 이벤트 참조는 patternId·stageId·triggerKind를 묶어 보관한다.
	// 아래 최종 검사에서 현재 패턴과 그 stage를 가리키는지 확인한다.
	set<string, std::less<>> WorldReferenceIdentities;

	for (const DATA_JSON_VALUE& WorldRef : pWorldRefs->Get_Array())
	{
		const DATA_JSON_VALUE* pWorldPattern = Required(WorldRef, "patternId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* pWorldStage = Required(WorldRef, "stageId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* pWorldTrigger = Required(WorldRef, "triggerKind", DATA_JSON_TYPE::STRING);

		// 예외 1. 월드 이벤트 참조는 patternId·stageId·triggerKind 세 문자열만 갖고 각 값이 안정
		// 토큰이어야 한다.
		// 예외 2. 세 값의 조합이 이미 등록됐으면 같은 연결을 다시 실행할 수 있으므로 거절한다. 하나의 이름이 같아도 나머지 키가
		// 다르면 다른 참조다.
		if (!Has_ExactProperties(WorldRef, {"patternId", "stageId", "triggerKind"}) || nullptr == pWorldPattern ||
			nullptr == pWorldStage || nullptr == pWorldTrigger || !Is_StableToken(pWorldPattern->Get_String()) ||
			!Is_StableToken(pWorldStage->Get_String()) || !Is_StableToken(pWorldTrigger->Get_String()) ||
			!WorldReferenceIdentities
				 .insert(
					 pWorldPattern->Get_String() + ":" + pWorldStage->Get_String() + ":" + pWorldTrigger->Get_String())
				 .second)
		{
			strOutError = "master worldEventTriggerRefs is invalid or duplicated";
			return false;
		}

		Client::VALTAN_WORLD_EVENT_TRIGGER_REF_VIEW Reference;
		Reference.strPatternId = pWorldPattern->Get_String();
		Reference.strStageId = pWorldStage->Get_String();
		Reference.strTriggerKind = pWorldTrigger->Get_String();
		Out.WorldEventTriggerRefs.push_back(std::move(Reference));
	}

	return true;
}

// Parse_MasterDocument가 만든 지역 Pattern을 채운다. 한 필드라도 실패하면 이 패턴은 목록에 들어가지 않는다.
bool_t CValtanPatternParser::Parse_MasterPattern(const DATA_JSON_VALUE& Value, MASTER_PATTERN& Out, string& strOutError)
{
	if (!Read_MasterIdentity(Value, Out, strOutError) || !Read_MasterSelection(Value, Out, strOutError))
	{
		return false;
	}

	if (!Read_MasterSources(Value, Out, strOutError) || !Read_MasterReferences(Value, Out, strOutError))
	{
		return false;
	}

	// 판단 1. Read_MasterIdentity에서 확인한 배열을 원본 순서로 읽는다. ID가 겹치면 어느 단계의 반응인지 모호하다.
	set<string, std::less<>> StageIds;
	size_t iBossResponseCount = 0u;
	bool_t bHasStageVerticalOffset = false;

	for (const auto& StageValue : Value.Find("stages")->Get_Array())
	{
		MASTER_STAGE Stage;

		if (!Parse_MasterStage(StageValue, Stage, strOutError))
		{
			if (strOutError.empty())
			{
				strOutError = "master pattern stage is invalid: " + Out.strPatternId;
			}

			return false;
		}

		if (!StageIds.insert(Stage.strStageId).second)
		{
			strOutError = "master pattern duplicates a stageId";
			return false;
		}

		if (Stage.BossResponse.has_value())
		{
			++iBossResponseCount;
		}

		bHasStageVerticalOffset |= Stage.fVerticalOffsetM != 0.f;
		Out.Stages.push_back(std::move(Stage));
	}

	// 판단 2. 패턴 높이를 적용할 보스 반응은 한 개만 허용한다.
	// 판단 3. 단계별 높이와 서버 궤적이 동시에 높이를 결정하지 않도록 한다.
	if (iBossResponseCount > 1u || (Out.fVerticalOffsetM != 0.f && iBossResponseCount == 0u) ||
		(bHasStageVerticalOffset && Out.ServerMotion.has_value()))
	{
		strOutError = "master verticalOffsetM requires an active boss-response pattern: " + Out.strPatternId;
		return false;
	}

	// 판단 4. 반응의 stage ID와 월드 이벤트의 패턴/stage 소유 관계를 완성된 목록에 대조한다.
	for (const Client::VALTAN_PATTERN_REACTION_VIEW& Reaction : Out.Reactions)
	{
		if (StageIds.end() == StageIds.find(Reaction.strStageId))
		{
			strOutError = "master reaction targets an unknown stage: " + Reaction.strStageId;
			return false;
		}
	}

	for (const Client::VALTAN_WORLD_EVENT_TRIGGER_REF_VIEW& Reference : Out.WorldEventTriggerRefs)
	{
		if (Reference.strPatternId != Out.strPatternId || StageIds.end() == StageIds.find(Reference.strStageId))
		{
			strOutError = "master world Event trigger leaves its managed pattern/stage: " + Reference.strPatternId +
						  "/" + Reference.strStageId;
			return false;
		}
	}

	// 도약 구조 파싱과 별도로 이륙이 첫 stage 안에, travel이 뒤쪽 지정 stage 안에 드는지 확인한다.
	if (!Validate_PatternServerMotionStageWindows(Out.ServerMotion, Out.Stages))
	{
		strOutError = "master serverMotion window is outside its authored stage: " + Out.strPatternId;
		return false;
	}

	return true;
}

// 독립 Effect의 소유 종류에 따라 stage cue 또는 전투 오브젝트 참조를 읽는다.
// 서로 다른 소유 방식의 필드를 함께 허용하지 않고 실제 owner 결합은 뒤 단계에서 수행한다.
// 호출 위치 · ValtanPatternReading::CValtanPatternParser::Parse_MasterDocument
bool_t CValtanPatternParser::Parse_MasterIndependentEffect(
	const DATA_JSON_VALUE& Value, Client::VALTAN_INDEPENDENT_EFFECT_VIEW& Out, string& strOutError)
{
	if (!Has_ExactProperties(
			Value,
			{"independentEffectId",
			 "displayName",
			 "effectAssetId",
			 "ownership",
			 "ownerPatternId",
			 "ownerStageId",
			 "triggerPolicy",
			 "combatObjectArchetypeId",
			 "clientVisualId",
			 "effectCueBindingId",
			 "cueProjection"}))
	{
		strOutError = "master independent Effect has unexpected properties";
		return false;
	}

	const DATA_JSON_VALUE* pId = Required(Value, "independentEffectId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pDisplay = Required(Value, "displayName", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pAsset = Required(Value, "effectAssetId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pOwnership = Required(Value, "ownership", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pPattern = Required(Value, "ownerPatternId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pStage = Required(Value, "ownerStageId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pTrigger = Required(Value, "triggerPolicy", DATA_JSON_TYPE::STRING);

	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (nullptr == pId || nullptr == pDisplay || nullptr == pAsset || nullptr == pOwnership || nullptr == pPattern ||
		nullptr == pStage || nullptr == pTrigger || !Is_StableToken(pId->Get_String()) ||
		pDisplay->Get_String().empty() || !Is_StableToken(pAsset->Get_String()) ||
		!Is_StableToken(pPattern->Get_String()) || !Is_StableToken(pStage->Get_String()))
	{
		strOutError = "master independent Effect identity is invalid";
		return false;
	}

	Out.strIndependentEffectId = pId->Get_String();
	Out.strDisplayName = pDisplay->Get_String();
	Out.strEffectAssetId = pAsset->Get_String();
	Out.strOwnership = pOwnership->Get_String();
	Out.strOwnerPatternId = pPattern->Get_String();
	Out.strOwnerStageId = pStage->Get_String();
	Out.strTriggerPolicy = pTrigger->Get_String();

	if (!Read_NullableStableToken(Value, "combatObjectArchetypeId", Out.strCombatObjectArchetypeId) ||
		!Read_NullableStableToken(Value, "clientVisualId", Out.strClientVisualId) ||
		!Read_NullableStableToken(Value, "effectCueBindingId", Out.strEffectCueBindingId))
	{
		strOutError = "master independent Effect owner identity is invalid";
		return false;
	}

	const DATA_JSON_VALUE* pProjection = Value.Find("cueProjection");

	// 판단 2. pProjection의 멤버 Is_Null에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pProjection)
	{
		strOutError = "master independent Effect cueProjection is missing";
		return false;
	}

	const bool_t bCombatObject = "SERVER_COMBAT_OBJECT" == Out.strOwnership;
	const bool_t bPatternStage = "SERVER_PATTERN_STAGE" == Out.strOwnership;

	if ((!bCombatObject && !bPatternStage) ||
		(bCombatObject && (Out.strCombatObjectArchetypeId.empty() || Out.strClientVisualId.empty() ||
						   !Out.strEffectCueBindingId.empty())) ||
		(bPatternStage && (!Out.strCombatObjectArchetypeId.empty() || !Out.strClientVisualId.empty() ||
						   Out.strEffectCueBindingId.empty())))
	{
		strOutError = "master independent Effect ownership tuple is invalid";
		return false;
	}

	if (bCombatObject)
	{
		if (!pProjection->Is_Null())
		{
			strOutError = "master combat-object Effect cannot project a boss-root cue";
			return false;
		}

		return true;
	}

	// 판단 3. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (!pProjection->Is_Object())
	{
		strOutError = "master pattern-stage Effect cueProjection contract is invalid";
		return false;
	}

	if (Has_ExactPropertiesWithOptional(*pProjection, {"timingBasis", "stageOffsetMs"}, {"stageEndMs"}))
	{
		const DATA_JSON_VALUE* pTimingBasis = Required(*pProjection, "timingBasis", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* pStageOffset = pProjection->Find("stageOffsetMs");

		if (nullptr == pTimingBasis || "STAGE_CLOCK" != pTimingBasis->Get_String() ||
			!Is_NonNegativeInteger(pStageOffset))
		{
			strOutError = "master pattern-stage Effect stage-clock projection is invalid";
			return false;
		}

		Out.bHasCueProjection = true;

		const auto* end = pProjection->Find("stageEndMs");
		Out.bHasCueSourceEnd = end && !end->Is_Null();

		if (Out.bHasCueSourceEnd && (!Is_NonNegativeInteger(end) || end->Get_Number() <= pStageOffset->Get_Number() ||
									 end->Get_Number() > 600000.0))
		{
			strOutError = "independent stage-clock end is invalid";
			return false;
		}

		Out.iCueSourceEndMs = Out.bHasCueSourceEnd ? static_cast<uint32_t>(end->Get_Number()) : 0u;
		Out.bUsesCueStageClock = true;
		Out.iCueStageOffsetMs = static_cast<uint32_t>(pStageOffset->Get_Number());
		return true;
	}

	if (!Has_ExactProperties(*pProjection, {"clipOccurrenceId", "sourceStartMs", "sourceEndMs", "mappingBasis"}))
	{
		strOutError = "master pattern-stage Effect cueProjection contract is invalid";
		return false;
	}

	const DATA_JSON_VALUE* pClipOccurrence = Required(*pProjection, "clipOccurrenceId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pSourceStart = pProjection->Find("sourceStartMs");
	const DATA_JSON_VALUE* pSourceEnd = pProjection->Find("sourceEndMs");
	const DATA_JSON_VALUE* pMappingBasis = Required(*pProjection, "mappingBasis", DATA_JSON_TYPE::STRING);

	// 판단 4. pClipOccurrence의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pClipOccurrence || !Is_StableToken(pClipOccurrence->Get_String()) ||
		!Is_NonNegativeInteger(pSourceStart) || nullptr == pSourceEnd ||
		(!pSourceEnd->Is_Null() && !Is_NonNegativeInteger(pSourceEnd)) || nullptr == pMappingBasis ||
		pMappingBasis->Get_String().empty())
	{
		strOutError = "master pattern-stage Effect cueProjection values are invalid";
		return false;
	}

	Out.bHasCueProjection = true;
	Out.strCueClipOccurrenceId = pClipOccurrence->Get_String();
	Out.iCueSourceStartMs = static_cast<uint32_t>(pSourceStart->Get_Number());
	Out.bHasCueSourceEnd = !pSourceEnd->Is_Null();
	Out.iCueSourceEndMs = Out.bHasCueSourceEnd ? static_cast<uint32_t>(pSourceEnd->Get_Number()) : 0u;
	Out.strCueMappingBasis = pMappingBasis->Get_String();

	return true;
}

// 호환 일반 선택 목록과 체력 구간을 읽는다. 여기의 PatternIds는 고유 coverage 목록이며 반복 순서 목록과 구분한다.
// 호출 위치 · ValtanPatternReading::CValtanPatternParser::Parse_MasterDocument
bool_t CValtanPatternParser::Parse_MasterNormalSelection(
	const DATA_JSON_VALUE& Value, Client::VALTAN_NORMAL_SELECTION_VIEW& Out, string& strOutError)
{
	if (!Has_ExactProperties(Value, {"selectionMode", "ranges", "patternIds"}))
	{
		strOutError = "master normalSelection has unexpected properties";
		return false;
	}

	const DATA_JSON_VALUE* pMode = Required(Value, "selectionMode", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pRanges = Required(Value, "ranges", DATA_JSON_TYPE::ARRAY);
	const DATA_JSON_VALUE* pPatternIds = Required(Value, "patternIds", DATA_JSON_TYPE::ARRAY);

	// 판단 1. pMode의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pMode || ("WEIGHTED_POOL" != pMode->Get_String() && "ORDERED_LOOP" != pMode->Get_String()) ||
		nullptr == pRanges || pRanges->Get_Array().empty() || nullptr == pPatternIds ||
		pPatternIds->Get_Array().empty())
	{
		strOutError = "master normalSelection is invalid";
		return false;
	}

	Out.strSelectionMode = pMode->Get_String();
	set<string, std::less<>> RangeIds;
	uint32_t iPreviousFromHealthBar = (numeric_limits<uint32_t>::max)();

	// 판단 2. Out.Ranges에 넣을 값은 pRanges->Get_Array()의 각 항목에서 가져온다.
	for (const DATA_JSON_VALUE& Range : pRanges->Get_Array())
	{
		const DATA_JSON_VALUE* pRangeId = Required(Range, "rotationId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* pFrom = Range.Find("fromHealthBar");
		const DATA_JSON_VALUE* pTo = Range.Find("toHealthBar");

		// 판단 2-1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
		if (!Has_ExactProperties(Range, {"rotationId", "fromHealthBar", "toHealthBar"}) || nullptr == pRangeId ||
			!Is_StableToken(pRangeId->Get_String()) || !Is_NonNegativeInteger(pFrom) || !Is_NonNegativeInteger(pTo) ||
			0.0 == pFrom->Get_Number() || ("ORDERED_LOOP" != Out.strSelectionMode && 0.0 == pTo->Get_Number()))
		{
			strOutError = "master normalSelection range is invalid";
			return false;
		}

		Client::VALTAN_NORMAL_SELECTION_RANGE_VIEW RangeView;
		RangeView.strRotationId = pRangeId->Get_String();
		RangeView.iFromHealthBar = static_cast<uint32_t>(pFrom->Get_Number());
		RangeView.iToHealthBar = static_cast<uint32_t>(pTo->Get_Number());

		// 판단 2-2. RangeIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!RangeIds.insert(RangeView.strRotationId).second || RangeView.iFromHealthBar <= RangeView.iToHealthBar ||
			("ORDERED_LOOP" != Out.strSelectionMode && RangeView.iFromHealthBar > iPreviousFromHealthBar))
		{
			strOutError = "master normalSelection range is duplicated or inverted";
			return false;
		}

		iPreviousFromHealthBar = RangeView.iFromHealthBar;
		Out.Ranges.push_back(std::move(RangeView));
	}

	set<string, std::less<>> PatternIds;

	for (const DATA_JSON_VALUE& PatternId : pPatternIds->Get_Array())
	{
		// 판단 3. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 PatternId의 JSON 형식을 먼저 확인한다.
		if (!PatternId.Is_String() || !Is_StableToken(PatternId.Get_String()) ||
			!PatternIds.insert(PatternId.Get_String()).second)
		{
			strOutError = "master normalSelection patternId is invalid or duplicated";
			return false;
		}

		Out.PatternIds.push_back(PatternId.Get_String());
	}

	return true;
}

// 기존 counter의 창/성공/실패 참조를 읽는다. REFERENCE_ONLY_LEGACY 외의 소유 상태는 받지 않는다.
// 호출 위치 · ValtanPatternReading::CValtanPatternParser::Parse_MasterDocument
bool_t CValtanPatternParser::Parse_MasterCounterReactionLayer(
	const DATA_JSON_VALUE& Value, Client::VALTAN_COUNTER_REACTION_LAYER_VIEW& Out, string& strOutError)
{
	if (!Has_ExactProperties(
			Value,
			{"reactionLayerId",
			 "admissionScope",
			 "ownerPatternId",
			 "ownerStageId",
			 "windowActionId",
			 "successActionId",
			 "failureActionId"}))
	{
		strOutError = "master counter reaction layer has unexpected properties";
		return false;
	}

	const auto ReadStable = [&Value](const string_view Name) -> const DATA_JSON_VALUE*
	{
		const DATA_JSON_VALUE* pValue = Required(Value, Name, DATA_JSON_TYPE::STRING);

		return nullptr != pValue && Is_StableToken(pValue->Get_String()) ? pValue : nullptr;
	};
	const DATA_JSON_VALUE* pLayerId = ReadStable("reactionLayerId");
	const DATA_JSON_VALUE* pScope = Required(Value, "admissionScope", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* pPattern = ReadStable("ownerPatternId");
	const DATA_JSON_VALUE* pStage = ReadStable("ownerStageId");
	const DATA_JSON_VALUE* pWindow = ReadStable("windowActionId");
	const DATA_JSON_VALUE* pSuccess = ReadStable("successActionId");
	const DATA_JSON_VALUE* pFailure = ReadStable("failureActionId");

	// 판단 1. pLayerId의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pLayerId || nullptr == pScope || "REFERENCE_ONLY_LEGACY" != pScope->Get_String() ||
		nullptr == pPattern || nullptr == pStage || nullptr == pWindow || nullptr == pSuccess || nullptr == pFailure)
	{
		strOutError = "master counter reaction layer is invalid";
		return false;
	}

	Out.strReactionLayerId = pLayerId->Get_String();
	Out.strAdmissionScope = pScope->Get_String();
	Out.strOwnerPatternId = pPattern->Get_String();
	Out.strOwnerStageId = pStage->Get_String();
	Out.Window.strActionId = pWindow->Get_String();
	Out.Success.strActionId = pSuccess->Get_String();
	Out.Failure.strActionId = pFailure->Get_String();

	return true;
}

// 분리 JSON에서 만든 메모리상의 호환 Master를 검증한다. 과거 단일 Master 파일을 새 정본으로 읽는 경로가 아니다.
// 전체 패턴을 모은 뒤 참조 대상을 연결하고, 후속 패턴의 순환과 제한 깊이 및 선택 목록의 coverage를 검사한다.
// 호출 위치 · ValtanPatternTree.cpp의 ValtanPatternReading::CValtanPatternParser::Parse_SplitMasterDocument
bool_t CValtanPatternParser::Parse_MasterDocument(
	const DATA_JSON_VALUE& Root,
	const set<string, std::less<>>& ScriptedEntryOnlyPatternIds,
	MASTER_DOCUMENT& Out,
	string& strOutError)
{
	// 분리 원본을 합쳐 만든 호환 객체의 schema·버전·보스/encounter/scope를 확인한다.
	// 이 함수는 해당 객체를 검증하며 별도의 Master 파일을 디스크에서 열지 않는다.
	// 예외 1. 결합 마스터는 발탄 전용 스키마·버전, BOSS_VALTAN·ENCOUNTER_VALTAN·PHASE_ONE의
	// 정해진 범위여야 한다.
	// 예외 2. 미리보기 경로와 선택·카운터·효과·패턴 목록 등 루트의 필수 속성이 현재 형식과 맞지 않으면 호환 문서 전체를
	// 거절한다.
	if (!Has_ExactProperties(
			Root,
			{"schema",
			 "formatVersion",
			 "bossArchetypeId",
			 "encounterId",
			 "scope",
			 "previewPaths",
			 "retiredPatternIds",
			 "normalSelection",
			 "counterReactionLayers",
			 "independentEffects",
			 "patterns"}) ||
		nullptr == Required(Root, "schema", DATA_JSON_TYPE::STRING) ||
		"lostark.valtan-pattern-master" != Required(Root, "schema", DATA_JSON_TYPE::STRING)->Get_String() ||
		!Is_NonNegativeInteger(Root.Find("formatVersion")) || 1.0 != Root.Find("formatVersion")->Get_Number() ||
		nullptr == Required(Root, "bossArchetypeId", DATA_JSON_TYPE::STRING) ||
		"BOSS_VALTAN" != Required(Root, "bossArchetypeId", DATA_JSON_TYPE::STRING)->Get_String() ||
		nullptr == Required(Root, "encounterId", DATA_JSON_TYPE::STRING) ||
		"ENCOUNTER_VALTAN" != Required(Root, "encounterId", DATA_JSON_TYPE::STRING)->Get_String() ||
		nullptr == Required(Root, "scope", DATA_JSON_TYPE::STRING) ||
		"PHASE_ONE" != Required(Root, "scope", DATA_JSON_TYPE::STRING)->Get_String())
	{
		strOutError = "joined authoring compatibility root is invalid";
		return false;
	}

	// previewPaths는 필드 목록과 Data/ 접두사를 검사한다.
	// 실제 파일 존재나 경로를 여는 작업은 뒤의 공개 Load/결합 경계가 맡는다.
	const DATA_JSON_VALUE* pPreviewPaths = Required(Root, "previewPaths", DATA_JSON_TYPE::OBJECT);

	// 판단 1. pPreviewPaths의 멤버 Get_Object에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pPreviewPaths || !Has_ExactProperties(
										*pPreviewPaths,
										{"encounter",
										 "animationBindings",
										 "effectCues",
										 "combatObjects",
										 "bossCatalog",
										 "effectCatalog",
										 "damageProfiles",
										 "cinematicCamera",
										 "worldEvents",
										 "patternRotations",
										 "sourceClipSequences"}))
	{
		strOutError = "joined authoring compatibility previewPaths contract is invalid";
		return false;
	}

	for (const auto& [Name, Value] : pPreviewPaths->Get_Object())
	{
		(void)Name;

		// 판단 2. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		if (!Value.Is_String() || !Value.Get_String().starts_with("Data/"))
		{
			strOutError = "joined authoring compatibility preview path is invalid";
			return false;
		}
	}

	const DATA_JSON_VALUE* pRetired = Required(Root, "retiredPatternIds", DATA_JSON_TYPE::ARRAY);
	const DATA_JSON_VALUE* pIndependent = Required(Root, "independentEffects", DATA_JSON_TYPE::ARRAY);
	const DATA_JSON_VALUE* pNormalSelection = Required(Root, "normalSelection", DATA_JSON_TYPE::OBJECT);
	const DATA_JSON_VALUE* pCounterReactions = Required(Root, "counterReactionLayers", DATA_JSON_TYPE::ARRAY);
	const DATA_JSON_VALUE* pPatterns = Required(Root, "patterns", DATA_JSON_TYPE::ARRAY);

	if (nullptr == pRetired || nullptr == pIndependent || nullptr == pNormalSelection || nullptr == pCounterReactions ||
		pCounterReactions->Get_Array().empty() || nullptr == pPatterns || pIndependent->Get_Array().empty() ||
		pPatterns->Get_Array().empty())
	{
		strOutError = "joined authoring compatibility inventories are invalid";
		return false;
	}

	// 먼저 폐기된 패턴 ID를 모아 뒤의 활성 패턴과 중복 소유되지 않게 한다.
	// Out의 목록은 진행 중 채워지므로 실패 시 상위 임시 문서와 함께 폐기해야 한다.
	set<string, std::less<>> RetiredIds;

	// 판단 3. Out.RetiredPatternIds에 넣을 값은 pRetired->Get_Array()의 각 항목에서 가져온다.
	for (const DATA_JSON_VALUE& Retired : pRetired->Get_Array())
	{
		// 판단 3-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 Retired의 JSON 형식을 먼저 확인한다.
		if (!Retired.Is_String() || !Is_StableToken(Retired.Get_String()) ||
			!RetiredIds.insert(Retired.Get_String()).second)
		{
			strOutError = "master retiredPatternIds is invalid or duplicated";
			return false;
		}

		Out.RetiredPatternIds.push_back(Retired.Get_String());
	}

	if (!Parse_MasterNormalSelection(*pNormalSelection, Out.NormalSelection, strOutError))
	{
		return false;
	}

	// counter 반응의 자체 ID와 owner pattern/stage 쌍은 각각 중복될 수 없다.
	// 참조용 반응을 읽는 단계이며 실제 owner가 관리 패턴에 들어왔는지는 마지막에 확인한다.
	set<string, std::less<>> CounterLayerIds;
	set<string, std::less<>> CounterOwnerStages;

	for (const DATA_JSON_VALUE& LayerValue : pCounterReactions->Get_Array())
	{
		Client::VALTAN_COUNTER_REACTION_LAYER_VIEW Layer;

		// 판단 4. CounterLayerIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Parse_MasterCounterReactionLayer(LayerValue, Layer, strOutError) ||
			!CounterLayerIds.insert(Layer.strReactionLayerId).second ||
			!CounterOwnerStages.insert(Layer.strOwnerPatternId + "/" + Layer.strOwnerStageId).second)
		{
			if (strOutError.empty())
			{
				strOutError = "master counter reaction identity is duplicated";
			}

			return false;
		}

		Out.CounterReactionLayers.push_back(std::move(Layer));
	}

	// 독립 Effect는 independent ID뿐 아니라 Effect asset ID도 유일해야 한다.
	// 두 색인을 따로 두어 다른 이름으로 같은 리소스를 중복 소유하는 행을 거부한다.
	set<string, std::less<>> IndependentIds;
	set<string, std::less<>> IndependentAssets;

	for (const DATA_JSON_VALUE& IndependentValue : pIndependent->Get_Array())
	{
		Client::VALTAN_INDEPENDENT_EFFECT_VIEW Independent;

		if (!Parse_MasterIndependentEffect(IndependentValue, Independent, strOutError) ||
			!IndependentIds.insert(Independent.strIndependentEffectId).second ||
			!IndependentAssets.insert(Independent.strEffectAssetId).second)
		{
			if (strOutError.empty())
			{
				strOutError = "master independent Effect is duplicated";
			}

			return false;
		}

		Out.IndependentEffects.push_back(std::move(Independent));
	}

	// 각 패턴을 임시 정의로 읽고 중복 또는 이미 폐기된 ID를 거부한다.
	// 참조 대상을 찾는 검사는 모든 패턴이 모인 다음에 수행한다.
	set<string, std::less<>> PatternIds;

	for (const DATA_JSON_VALUE& PatternValue : pPatterns->Get_Array())
	{
		MASTER_PATTERN Pattern;

		if (!Parse_MasterPattern(PatternValue, Pattern, strOutError) ||
			!PatternIds.insert(Pattern.strPatternId).second || RetiredIds.contains(Pattern.strPatternId))
		{
			if (strOutError.empty())
			{
				strOutError = "master pattern identity is duplicated or retired";
			}

			return false;
		}

		Out.Patterns.push_back(std::move(Pattern));
	}

	// 완성된 Out.Patterns의 주소를 차용하는 ID 색인과 후속 관계 표를 만든다.
	// 이 뒤 검증 중에는 패턴 vector에 새 항목을 추가하지 않아 차용 주소를 유지한다.
	map<string, const MASTER_PATTERN*, std::less<>> PatternById;
	map<string, set<string, std::less<>>, std::less<>> FollowupSuccessors;

	for (const MASTER_PATTERN& Pattern : Out.Patterns)
	{
		PatternById.emplace(Pattern.strPatternId, &Pattern);
		FollowupSuccessors.emplace(Pattern.strPatternId, set<string, std::less<>>{});
	}

	// 호환 action의 flag를 미지정 0·ENTER 1/EXIT 0의 정상 쌍 1·그 외 -1로 분류한다.
	// 분리 원본의 boolean 이벤트가 아니라 변환된 action의 fValue를 검사하는 경계다.
	const auto MasterFlagState = [](const MASTER_STAGE& Stage, const string_view strFlagId)
	{
		uint32_t iTotal = 0u;
		uint32_t iEnter = 0u;
		uint32_t iExit = 0u;

		for (const Client::VALTAN_STAGE_ACTION_VIEW& Action : Stage.Actions)
		{
			// 판단 5. strFlagId와 Action.strTargetId가 일치하는 항목만 대상으로 삼기 위해 나머지는 이번 순회에서 건너뛴다.
			if ("SET_BOSS_FLAG" != Action.strKind || strFlagId != Action.strTargetId)
			{
				continue;
			}

			++iTotal;
			iEnter += "ENTER" == Action.strTrigger && 1.f == Action.fValue ? 1u : 0u;
			iExit += "EXIT" == Action.strTrigger && 0.f == Action.fValue ? 1u : 0u;
		}

		if (0u == iTotal)
		{
			return 0;
		}

		return 2u == iTotal && 1u == iEnter && 1u == iExit ? 1 : -1;
	};

	for (const MASTER_PATTERN& Pattern : Out.Patterns)
	{
		// 현재 패턴의 action ID를 stage index에 연결한다.
		// 로컬 성공/TIMEOUT이 뒤쪽 stage인지 판정할 때 이 순서 색인을 사용한다.
		map<string, size_t, std::less<>> StageByAction;

		for (size_t iStage = 0u; iStage < Pattern.Stages.size(); ++iStage)
		{
			StageByAction.emplace(Pattern.Stages[iStage].strActionId, iStage);
		}

		for (size_t iStage = 0u; iStage < Pattern.Stages.size(); ++iStage)
		{
			const MASTER_STAGE& Stage = Pattern.Stages[iStage];
			const auto Counter = std::find_if(
				Stage.Branches.begin(),
				Stage.Branches.end(),
				[](const Client::VALTAN_STAGE_BRANCH_VIEW& Branch)
				{
					return "COUNTER_HIT" == Branch.strOutcome;
				});

			// 판단 6. Counter가 Stage.Branches의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
			if (Counter != Stage.Branches.end())
			{
				// COUNTER_HIT가 있는 stage는 성공과 TIMEOUT을 각 하나만 가져야 한다.
				// 성공 대상은 로컬 action 또는 다른 패턴의 첫 stage로 찾고 두 방식을 동시에 허용하지 않는다.
				const size_t iCounterCount = static_cast<size_t>(std::count_if(
					Stage.Branches.begin(),
					Stage.Branches.end(),
					[](const Client::VALTAN_STAGE_BRANCH_VIEW& Branch)
					{
						return "COUNTER_HIT" == Branch.strOutcome;
					}));
				const auto Timeout = std::find_if(
					Stage.Branches.begin(),
					Stage.Branches.end(),
					[](const Client::VALTAN_STAGE_BRANCH_VIEW& Branch)
					{
						return "TIMEOUT" == Branch.strOutcome;
					});
				const size_t iTimeoutCount = static_cast<size_t>(std::count_if(
					Stage.Branches.begin(),
					Stage.Branches.end(),
					[](const Client::VALTAN_STAGE_BRANCH_VIEW& Branch)
					{
						return "TIMEOUT" == Branch.strOutcome;
					}));
				const bool_t bLocalSuccess = Counter->strNextActionId.has_value();
				const bool_t bPatternSuccess = Counter->strNextPatternId.has_value();
				const MASTER_STAGE* pSuccess = nullptr;
				size_t iSuccessIndex = Pattern.Stages.size();

				if (bLocalSuccess)
				{
					const auto Target = StageByAction.find(*Counter->strNextActionId);

					// 판단 6-1. Target가 StageByAction의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
					if (Target != StageByAction.end())
					{
						iSuccessIndex = Target->second;
						pSuccess = &Pattern.Stages[iSuccessIndex];
					}
				}
				else if (bPatternSuccess)
				{
					const auto Target = PatternById.find(*Counter->strNextPatternId);

					if (Target != PatternById.end() && !Target->second->Stages.empty())
					{
						pSuccess = &Target->second->Stages.front();
					}
				}

				// TIMEOUT은 같은 패턴의 로컬 action만 허용한다.
				// 출발 stage/proxy 종류, 닫힌 counter flag, 성공 stage/groggy flag와 전방 순서를 함께 확인한다.
				const auto TimeoutTarget = Timeout == Stage.Branches.end() || !Timeout->strNextActionId.has_value() ||
												   Timeout->strNextPatternId.has_value()
											   ? StageByAction.end()
											   : StageByAction.find(*Timeout->strNextActionId);
				const bool_t bValidSourceKind = "WINDUP" == Stage.strStageKind ||
												("ACTIVE" == Stage.strStageKind && Stage.CounterProxy.has_value() &&
												 "BOSS_FORWARD_ARC" == Stage.CounterProxy->strKind);
				const bool_t bTypedSuccess =
					nullptr != pSuccess && ("WINDUP" == pSuccess->strStageKind || "GROGGY" == pSuccess->strStageKind ||
											"RECOVERY" == pSuccess->strStageKind);
				const int iSuccessGroggyState =
					nullptr == pSuccess ? -1 : MasterFlagState(*pSuccess, "boss.flag.groggy");

				// 판단 6-2. StageByAction의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
				// 예외 1. 카운터 성공과 타임아웃은 각각 한 개여야 한다. 카운터 가능 상태와 성공 대상의 종류가 맞고 로컬/다른 패턴 중
				// 하나로만 성공을 연결해야 한다.
				// 예외 2. 로컬 성공과 타임아웃은 뒤 단계로 진행해야 한다. GROGGY 성공 상태와 실패 경로의 플래그까지 맞지 않으면 이
				// 카운터 반응을 승인하지 않는다.
				if (1u != iCounterCount || 1u != iTimeoutCount || bLocalSuccess == bPatternSuccess ||
					!bValidSourceKind || 1 != MasterFlagState(Stage, "boss.flag.counterable") || !bTypedSuccess ||
					(bLocalSuccess && iSuccessIndex <= iStage) || TimeoutTarget == StageByAction.end() ||
					TimeoutTarget->second <= iStage ||
					("GROGGY" == pSuccess->strStageKind && 1 != iSuccessGroggyState) ||
					("GROGGY" != pSuccess->strStageKind && 0 != iSuccessGroggyState))
				{
					strOutError =
						"master COUNTER_HIT requires a typed Pattern entry success and forward same-pattern TIMEOUT: " +
						Pattern.strPatternId + "/" + Stage.strStageId;
					return false;
				}
			}

			// 판단 7. 모든 nextPatternId를 후속 그래프에 넣기 전에 자기 참조와 없는 패턴을 거부한다.
			// 대상은 자동 선택·조준에 참여하지 않는 AUDITION_ONLY여야 하며 다음 DFS가 순환/깊이를 검사한다.
			for (const Client::VALTAN_STAGE_BRANCH_VIEW& Branch : Stage.Branches)
			{
				// 판단 7-1. Branch.strNextPatternId가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 다음 항목이다.
				if (!Branch.strNextPatternId.has_value())
				{
					continue;
				}

				const string& strNextPatternId = *Branch.strNextPatternId;

				if (strNextPatternId == Pattern.strPatternId)
				{
					strOutError = "master branch cannot follow up to its owner pattern: " + Pattern.strPatternId;
					return false;
				}

				const auto Target = PatternById.find(strNextPatternId);

				// 판단 7-2. PatternById의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
				if (Target == PatternById.end())
				{
					strOutError = "master branch targets an unknown pattern: " + strNextPatternId;
					return false;
				}

				const MASTER_PATTERN& Followup = *Target->second;

				if ("AUDITION_ONLY" != Followup.strSelectionMode || 0u != Followup.iSelectionWeight ||
					0 != Followup.iMinimumHealthBar || 0 != Followup.iMaximumHealthBar ||
					"NONE" != Followup.strTargetPolicy || "NONE" != Followup.strAimPolicy)
				{
					strOutError = "master branch follow-up target must be an untargeted "
								  "test-only pattern with zero selection/health bars: " +
								  strNextPatternId;
					return false;
				}

				FollowupSuccessors.at(Pattern.strPatternId).insert(strNextPatternId);
			}
		}
	}

	// 후속 패턴은 DFS의 방문 중/완료 상태로 순환을 찾고 완료된 깊이를 재사용한다.
	// 깊이는 재귀에서 돌아오며 검사한다. 이 상한을 호출 스택 깊이의 사전 제한으로 해석하면 안 된다.
	map<string, uint32_t, std::less<>> FollowupVisitState;
	map<string, uint32_t, std::less<>> FollowupDepth;
	function<bool_t(const string&)> ValidateFollowupDepth;
	ValidateFollowupDepth = [&](const string& strPatternId) -> bool_t
	{
		uint32_t& iVisitState = FollowupVisitState[strPatternId];

		if (1u == iVisitState)
		{
			strOutError = "master pattern follow-up graph contains a cycle: " + strPatternId;
			return false;
		}

		if (2u == iVisitState)
		{
			return true;
		}

		iVisitState = 1u;
		uint32_t iMaximumDepth = 0u;

		for (const string& strTargetId : FollowupSuccessors.at(strPatternId))
		{
			// 판단 8. FollowupDepth.at도 strTargetId를 사용하므로 먼저 ValidateFollowupDepth의 결과를 확인한다. 이 경우에는 false를
			// 반환한다.
			if (!ValidateFollowupDepth(strTargetId))
			{
				return false;
			}

			const uint32_t iTargetDepth = FollowupDepth.at(strTargetId);

			if (iTargetDepth >= VALTAN_PATTERN_FOLLOWUP_MAX_DEPTH)
			{
				strOutError = "master pattern follow-up graph exceeds maximum depth " +
							  std::to_string(VALTAN_PATTERN_FOLLOWUP_MAX_DEPTH) + ": " + strPatternId;
				return false;
			}

			iMaximumDepth = (std::max)(iMaximumDepth, iTargetDepth + 1u);
		}

		iVisitState = 2u;
		FollowupDepth.emplace(strPatternId, iMaximumDepth);
		return true;
	};

	for (const MASTER_PATTERN& Pattern : Out.Patterns)
	{
		if (!ValidateFollowupDepth(Pattern.strPatternId))
		{
			return false;
		}
	}

	// 잡기 계열과 finale 및 그 유령 자식처럼 유한 경로가 필요한 집합만 stage 순환 검사에 넣는다.
	set<string, std::less<>> FinitePatternIds =
		{"VALTAN_TRASH", "VALTAN_TRASH_CATCH_IF", "VALTAN_TRASH_CATCH_SUCCESS", "VALTAN_TRASH_CATCH_FAIL"};

	for (const MASTER_PATTERN& Pattern : Out.Patterns)
	{
		if (!Pattern.Finale.has_value())
		{
			continue;
		}

		FinitePatternIds.insert(Pattern.strPatternId);

		for (const string& ChildId : Pattern.Finale->GhostPatternIds)
		{
			const auto Child = std::find_if(
				Out.Patterns.begin(),
				Out.Patterns.end(),
				[&ChildId](const MASTER_PATTERN& Candidate)
				{
					return Candidate.strPatternId == ChildId;
				});

			if (Child == Out.Patterns.end() || ChildId == Pattern.strPatternId || Child->Finale.has_value() ||
				!Child->WorldEventTriggerRefs.empty())
			{
				strOutError = "master finale has an unresolved, recursive or terrain ghost attack: " + ChildId;
				return false;
			}

			FinitePatternIds.insert(ChildId);
		}
	}

	for (const MASTER_PATTERN& Pattern : Out.Patterns)
	{
		if (FinitePatternIds.contains(Pattern.strPatternId) && !Validate_FinitePatternStageGraph(Pattern, strOutError))
		{
			return false;
		}
	}

	// NORMAL 패턴 전체와 normalSelection의 ID 집합을 비교한다.
	// 아래 entry-only 예외를 제외하면 두 집합이 같아야 하며 단순 부분집합 검사가 아니다.
	set<string, std::less<>> ManagedNormalPatternIds;

	for (const MASTER_PATTERN& Pattern : Out.Patterns)
	{
		if ("NORMAL" == Pattern.strSelectionMode)
		{
			ManagedNormalPatternIds.insert(Pattern.strPatternId);
		}
	}

	const set<string, std::less<>> WeightedPatternIds(
		Out.NormalSelection.PatternIds.begin(),
		Out.NormalSelection.PatternIds.end());

	// 판단 9. 선택적인 입장 패턴은 NORMAL Product 메타데이터를 유지한다.
	// 분리된 decision 소유 모델에서는 이 입장 패턴을 가중치 선택 집합에 넣지 않는다.
	for (const string& PatternId : ScriptedEntryOnlyPatternIds)
	{
		if (0u == ManagedNormalPatternIds.erase(PatternId) || WeightedPatternIds.contains(PatternId))
		{
			strOutError = "master optional entry-only gate must be an unweighted NORMAL pattern";
			return false;
		}
	}

	if (WeightedPatternIds != ManagedNormalPatternIds)
	{
		strOutError = "master normalSelection is not a subset of the managed normal pattern set";
		return false;
	}

	// 판단 10. counterReactionLayers는 관리 패턴 밖의 참조용 반응이다.
	// 그 owner가 위에서 수집한 관리 PatternIds에도 있으면 이중 역할로 보고 거부한다.
	for (const Client::VALTAN_COUNTER_REACTION_LAYER_VIEW& Layer : Out.CounterReactionLayers)
	{
		if (PatternIds.contains(Layer.strOwnerPatternId))
		{
			strOutError = "reference-only counter reaction admits a managed pattern";
			return false;
		}
	}

	return true;
}

NS_END
