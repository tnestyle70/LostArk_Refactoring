#include "KoukuCompositionParser.h"
#include "Client_StdDefines.h"
#include "KoukuCompositionCodec.h"
#include "KoukuCompositionValidation.h"

using namespace Client::KoukuCompositionValidation;
using namespace Client::KoukuCompositionCodec;

NS_BEGIN(Client)

// Reload와 저장 검증이 저작 JSON을 임시 문서로 읽는다. 문서 전체의 실패는 기존 outDocument를 보존한다.
// 개별 패턴, 폴더 또는 번들의 복구 가능한 오류는 원본 JSON과 진단을 남겨 편집 목록에서 유지한다.
// 모든 문서 검증이 끝난 성공 경로에서만 임시 문서를 outDocument로 이동한다.
// 호출 위치 · KoukuSaydonCompositionDocument.cpp의 CKoukuSaydonCompositionDocument::Parse_Text
bool_t CKoukuCompositionParser::Parse_Document(
	const string_view text, KOUKU_SAYDON_COMPOSITION_DOCUMENT& outDocument, string& outStatus)
{
	if (text.empty() || text.size() > MAX_COMPOSITION_BYTES)
	{
		outStatus = "KoukuSaydon composition text is empty or exceeds its bounded size.";
		return false;
	}

	// 최상위 JSON의 필수/선택 키를 먼저 제한한다. 이후 포인터는 지역 root가 소유한 값을 차용하며
	// 완성 문서에는 문자열과 값을 복사하므로 root의 수명을 넘겨 포인터를 보관하지 않는다.
	DATA_JSON_VALUE root;
	string parseError;

	// 판단 1. Required도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(text, root, parseError) || !CDataFieldReader::Has_Properties(
														 root,
														 {"schema",
														  "formatVersion",
														  "revision",
														  "compositionId",
														  "encounterId",
														  "bossArchetypeId",
														  "bossPlacementId",
														  "areaId",
														  "fixedTickHz",
														  "nextPatternOrdinal",
														  "playAllPatternIds",
														  "patterns"},
														 {"nextLogicOrdinal",
														  "logics",
														  "nextSummonOrdinal",
														  "summons",
														  "nextWorldOrdinal",
														  "worlds",
														  "nextSceneProfileOrdinal",
														  "sceneProfiles",
														  "nextPresentationResourceOrdinal",
														  "presentationResources",
														  "madnessPolicy",
														  "nextFolderOrdinal",
														  "nextBundleOrdinal",
														  "folders",
														  "bundles",
														  "patternFlows"}))
	{
		outStatus = "KoukuSaydon composition JSON is malformed or has unexpected root properties: " + parseError;
		return false;
	}

	const DATA_JSON_VALUE* const schema = Required(root, "schema", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* const version = Required(root, "formatVersion", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* const revision = Required(root, "revision", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* const compositionId = Required(root, "compositionId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* const encounterId = Required(root, "encounterId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* const archetypeId = Required(root, "bossArchetypeId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* const placementId = Required(root, "bossPlacementId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* const areaId = Required(root, "areaId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* const fixedTickHz = Required(root, "fixedTickHz", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* const nextPatternOrdinal = Required(root, "nextPatternOrdinal", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* const playAllPatternIds = Required(root, "playAllPatternIds", DATA_JSON_TYPE::ARRAY);
	const DATA_JSON_VALUE* const patterns = Required(root, "patterns", DATA_JSON_TYPE::ARRAY);

	// 모든 출력은 지역 staged에 모은다. 버전·revision·30Hz 시계·패턴 개수 검사 실패는
	// outDocument를 건드리지 않고 진단만 바꾼다. C++ 할당 예외를 false로 바꾸는 catch는 없다.
	KOUKU_SAYDON_COMPOSITION_DOCUMENT staged;

	// 예외 1. 루트의 형식 버전·리비전·고정 틱과 조합·보스·지역 식별자가 기대하는 형식이어야 한다.
	// 예외 2. 다음 패턴 번호와 필수 목록을 읽을 수 없으면 하위 자원까지 진행하지 않고 조합 문서 읽기를 실패시킨다.
	if (nullptr == schema || schema->Get_String() != COMPOSITION_SCHEMA || nullptr == version ||
		!CDataFieldReader::Try_ParseUnsigned(*version, FORMAT_VERSION, staged.iFormatVersion) ||
		(staged.iFormatVersion < 1u || staged.iFormatVersion > FORMAT_VERSION) || nullptr == revision ||
		!CDataFieldReader::Try_ParseUnsigned(*revision, MAX_REVISION, staged.iRevision) || 0u == staged.iRevision ||
		nullptr == compositionId || nullptr == encounterId || nullptr == archetypeId || nullptr == placementId ||
		nullptr == areaId || nullptr == fixedTickHz ||
		!CDataFieldReader::Try_ParseUnsigned(*fixedTickHz, FIXED_TICK_HZ, staged.iFixedTickHz) ||
		staged.iFixedTickHz != FIXED_TICK_HZ || nullptr == nextPatternOrdinal ||
		!CDataFieldReader::Try_ParseUnsigned(*nextPatternOrdinal, MAX_NEXT_ORDINAL, staged.iNextPatternOrdinal) ||
		0u == staged.iNextPatternOrdinal || nullptr == playAllPatternIds || nullptr == patterns ||
		patterns->Get_Array().size() > MAX_PATTERNS ||
		playAllPatternIds->Get_Array().size() > patterns->Get_Array().size())
	{
		outStatus = "KoukuSaydon composition root value or type is invalid.";
		return false;
	}

	// 파일에서 읽은 버전으로 이전 actor/계층 형식 여부를 기억한 뒤 메모리 버전을 현재 값으로 맞춘다.
	// 이전 계층 문서에 없는 카운터는 구조체 기본값을 사용하며 현재 형식은 두 카운터를 요구한다.
	const bool_t legacyFormat = 1u == staged.iFormatVersion;
	const bool_t legacyHierarchy = staged.iFormatVersion < 3u;
	staged.iFormatVersion = FORMAT_VERSION;
	staged.strCompositionId = compositionId->Get_String();
	staged.strEncounterId = encounterId->Get_String();
	staged.strBossArchetypeId = archetypeId->Get_String();
	staged.strBossPlacementId = placementId->Get_String();
	staged.strAreaId = areaId->Get_String();

	for (const auto& [name, destination] :
		 {pair<const char*, uint32_t*>{"nextFolderOrdinal", &staged.iNextFolderOrdinal},
		  {"nextBundleOrdinal", &staged.iNextBundleOrdinal}})
	{
		const auto* value = root.Find(name);

		if ((!value && !legacyHierarchy) ||
			(value && (!CDataFieldReader::Try_ParseUnsigned(*value, MAX_NEXT_ORDINAL, *destination) || !*destination)))
		{
			outStatus = "Invalid hierarchy counter: " + string(name);
			return false;
		}
	}

	// 판단 2. staged.PlayAllPatternIds에 넣을 값은 playAllPatternIds->Get_Array()의 각 항목에서 가져온다.
	for (const DATA_JSON_VALUE& value : playAllPatternIds->Get_Array())
	{
		// 판단 2-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
		if (!value.Is_String())
		{
			outStatus = "KoukuSaydon playAllPatternIds must contain only strings.";
			return false;
		}

		staged.PlayAllPatternIds.push_back(value.Get_String());
	}

	if (!Parse_LogicResources(root, staged, outStatus) || !Parse_SummonResources(root, staged, outStatus) ||
		!Parse_WorldResources(root, staged, outStatus) || !Parse_SceneProfileResources(root, staged, outStatus) ||
		!Parse_PresentationResources(root, staged, outStatus) || !Parse_MadnessPolicy(root, staged, outStatus) ||
		!Parse_Patterns(patterns->Get_Array(), legacyFormat, legacyHierarchy, staged, outStatus) ||
		!Parse_Hierarchy(root, patterns->Get_Array(), legacyHierarchy, staged, outStatus) ||
		!Parse_PatternFlows(root, staged, outStatus))
	{
		return false;
	}

	// 판단 3. 모든 패턴·계층·Flow를 갖춘 staged로 최종 교차 참조 검증을 수행한다.
	// 성공한 경우에만 outDocument를 교체하므로 호출자는 이 뒤 별도 자산/게시 계약 검증을 이어갈 수 있다.
	if (!Validate_Shape(staged, outStatus))
	{
		return false;
	}

	outDocument = std::move(staged);
	outStatus = "Parsed KoukuSaydon composition document.";

	return true;
}

// 선택 필드는 생략할 수 있다. 파일에 명시한 값은 예상 타입과 범위를 모두 만족해야 한다.
static bool Read_OptionalLogicText(const DATA_JSON_VALUE& logicValue, const char_t* name, string& out)
{
	const DATA_JSON_VALUE* const value = logicValue.Find(name);

	// 판단 1. value의 멤버 Is_String에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == value)
	{
		return true;
	}

	// 판단 2. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value->Is_String())
	{
		return false;
	}

	out = value->Get_String();

	return true;
}

static bool Read_OptionalLogicUnsigned(
	const DATA_JSON_VALUE& logicValue, const char_t* name, uint32_t maximum, uint32_t& out)
{
	const DATA_JSON_VALUE* const value = logicValue.Find(name);

	return nullptr == value || CDataFieldReader::Try_ParseUnsigned(*value, maximum, out);
}

static bool Read_OptionalLogicFinite(
	const DATA_JSON_VALUE& logicValue, const char_t* name, double minimum, double maximum, double& out)
{
	const DATA_JSON_VALUE* const value = logicValue.Find(name);

	return nullptr == value || Try_ParseFinite(*value, minimum, maximum, out);
}

// 호출 위치 · CKoukuCompositionParser::Parse_Document
bool CKoukuCompositionParser::Parse_LogicResources(
	const DATA_JSON_VALUE& root, KOUKU_SAYDON_COMPOSITION_DOCUMENT& staged, string& outStatus)
{
	// 패턴보다 Logic 카탈로그를 먼저 읽어 각 패턴의 임시 검증 문서에서 logicId를 해석할 수 있게 한다.
	const DATA_JSON_VALUE* const nextLogicOrdinal = root.Find("nextLogicOrdinal");
	const DATA_JSON_VALUE* const logics = root.Find("logics");

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 logics의 JSON 형식을 먼저 확인한다.
	if ((nullptr != nextLogicOrdinal &&
		 (!CDataFieldReader::Try_ParseUnsigned(*nextLogicOrdinal, MAX_NEXT_ORDINAL, staged.iNextLogicOrdinal) ||
		  0u == staged.iNextLogicOrdinal)) ||
		(nullptr != logics && (!logics->Is_Array() || logics->Get_Array().size() > MAX_LOGICS)))
	{
		outStatus = "KoukuSaydon composition Logic catalog header is invalid.";
		return false;
	}

	// 판단 2. logics의 참조를 얻은 경우에만 멤버 Get_Array에 접근한다.
	if (nullptr != logics)
	{
		staged.Logics.reserve(logics->Get_Array().size());

		// 판단 2-1. logics->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
		for (const DATA_JSON_VALUE& logicValue : logics->Get_Array())
		{
			// 예외 1. 로직 정의에는 각 종류에서 지원하는 키만 들어갈 수 있다. 식별·판정·타격·추적·카드·대상·이동 정책 등 전체 키
			// 계약을 먼저 대조한다.
			// 예외 2. 예상 밖 필드가 있으면 종류별 판독 전에 중단한다. 오타 난 필드를 기본값으로 취급해 게임 판정이 달라지는 것을
			// 막는다.
			if (!CDataFieldReader::Has_Properties(
					logicValue,
					{"logicId", "displayName", "logicType"},
					{BINGO_ACTIVE_MODE_KEY,
					 "sourceLogicId",
					 "colliderDamageContactRole",
					 "judgementKind",
					 "fixedHits",
					 "trackingHits",
					 "projectileHits",
					 "fixedSelectionGroupId",
					 "trackingPresentationOccurrenceId",
					 "spawnIntervalMs",
					 "followSpeedScale",
					 "visualIds",
					 "cardSymbols",
					 "contactVisualId",
					 "speedMps",
					 "contactRadiusM",
					 "spawnRadiusM",
					 "lifetimeMs",
					 "homing",
					 "countPerWave",
					 "insideOutcome",
					 "sectorCount",
					 "sectorSymbols",
					 "regionIds",
					 "centerX",
					 "centerZ",
					 "outerRadiusM",
					 "worldSequenceInstanceId",
					 "halfAngleDegrees",
					 "gazeDuringWindow",
					 "maxDistanceM",
					 "poseIndex",
					 "threshold",
					 "shieldArcDegrees",
					 "endsPatternOnSuccess",
					 "normalYawOffsetDegrees",
					 "faceCenterYawOffsetDegrees",
					 "outcomeKind",
					 "percent",
					 "damageAmount",
					 "durationMs",
					 "targetWorldInstanceId",
					 "motionInstanceId",
					 "targetRadiusM",
					 "directionPatternIds",
					 "cloneEndStageId",
					 "summonOccurrenceId",
					 "selectedEffectGroupId",
					 "selectedFlightMs",
					 "selectedFlightArcHeightM",
					 "selectedFlightSourceOffset",
					 "patternIds",
					 "completionCount",
					 "followupPatternId",
					 "marioStage",
					 "triggerKind",
					 "playerEntryEffectOccurrenceIds",
					 "countPerPlayer",
					 "radiusM",
					 "effectLifetimeMs",
					 "arenaRandomCount",
					 "arenaRandomRadiusM",
					 "arenaHeightToleranceM",
					 "arenaMinimumSpacingM",
					 "randomPlayerOnly",
					 "rearmOnExit",
					 "repeatAfterKnockback",
					 "repeatIntervalMs",
					 "soldierCounts",
					 "soldierMaxHp",
					 "soldierDamage",
					 "spawnRadiusMinM",
					 "spawnRadiusMaxM",
					 "bossChargeDistanceM",
					 "chargeYawOffsetDegrees",
					 "hudMode",
					 "teleportPosition",
					 "clonePatternId",
					 "clockHours",
					 "targetWorldOccurrenceIds",
					 "contactGroupId",
					 "contactPriority",
					 "contactMotions",
					 "targetLogicOccurrenceId",
					 "contactTargetWorldOccurrenceId",
					 "sceneProfileId",
					 "effectResourceId",
					 "lightResourceId",
					 "soundResourceId",
					 "effectDelayMs",
					 "attachmentSlot",
					 "gripLocalOffset"},
					BINGO_FIELD_KEYS,
					LOGIC_FIELD_KEYS))
			{
				outStatus = "KoukuSaydon Logic definition has unexpected properties.";
				return false;
			}

			const DATA_JSON_VALUE* const logicId = Required(logicValue, "logicId", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* const logicName = Required(logicValue, "displayName", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* const logicType = Required(logicValue, "logicType", DATA_JSON_TYPE::STRING);

			// 판단 2-1-1. logicId의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == logicId || nullptr == logicName || nullptr == logicType)
			{
				outStatus = "KoukuSaydon Logic definition value or type is invalid.";
				return false;
			}

			// 폭탄 템플릿의 다섯 선택 키는 전부 생략하거나 전부 제공해야 한다.
			// 아래 공통 값 읽기 뒤 빈 ID와 실제 종류별 조합을 추가 검사한다.
			constexpr auto bombKeys = CDataFieldReader::Keys(BombFields::Fields);
			size_t bombKeyCount = 0;

			for (const auto key : bombKeys)
			{
				bombKeyCount += logicValue.Find(key) != nullptr;
			}

			if (bombKeyCount != 0u && bombKeyCount != bombKeys.size())
			{
				outStatus = "Tracking bomb requires all five optional fields together.";
				return false;
			}

			KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION stagedLogic;
			stagedLogic.strLogicId = logicId->Get_String();
			stagedLogic.strDisplayName = logicName->Get_String();
			stagedLogic.strLogicType = logicType->Get_String();

			// 판단 2-1-2. 공격 템플릿은 판정 수치 배열로, 무작위 volley는 순서를 보존하는 템플릿 묶음으로 읽는다.
			// 이곳의 파싱은 런타임 공격이나 난수 선택을 실행하지 않는다.
			if (!Parse_AttackHits(logicValue.Find("fixedHits"), stagedLogic.Tracking.FixedHits) ||
				!Parse_AttackHits(logicValue.Find("trackingHits"), stagedLogic.Tracking.TrackingHits) ||
				!Parse_AttackHits(logicValue.Find("projectileHits"), stagedLogic.Tracking.ProjectileHits))
			{
				outStatus = "Dynamic attack template is malformed.";
				return false;
			}

			auto& volleyHits = stagedLogic.RandomVolley.*RandomVolleyFields::Hits.Member;

			if (const auto* sets = logicValue.Find(RandomVolleyFields::Hits.Key))
			{
				// 판단 2-1-3. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 sets의 JSON 형식을 먼저 확인한다.
				if (!sets->Is_Array() || sets->Get_Array().size() > 32u)
				{
					outStatus = "Random hit sets are not bounded.";
					return false;
				}

				// 판단 2-1-4. volleyHits에 넣을 값은 sets->Get_Array()의 각 항목에서 가져온다.
				for (const auto& set : sets->Get_Array())
				{
					volleyHits.emplace_back();

					if (!Parse_AttackHits(&set, volleyHits.back()))
					{
						outStatus = "Random hit template is malformed.";
						return false;
					}
				}
			}

			// SHOWTIME 무작위 배치 키가 하나라도 있으면 배치 집합·간격·반경·높이 허용치를 함께 요구한다.
			// 각 집합의 문자열 ID를 읽고 실제 표현 종류와 소유 관계는 Validate_Shape에서 연결한다.
			auto& volleyOccurrences = stagedLogic.RandomVolley.*RandomVolleyFields::Occurrences.Member;
			const auto* randomSets = logicValue.Find(RandomVolleyFields::Occurrences.Key);
			const bool hasRandomFields = randomSets || logicValue.Find(RandomVolleyFields::Interval.Key) ||
										 logicValue.Find(RandomVolleyFields::Radius.Key) ||
										 logicValue.Find(RandomVolleyFields::HeightTolerance.Key) ||
										 logicValue.Find(RandomVolleyFields::Anchor.Key) ||
										 logicValue.Find(RandomVolleyFields::ScaleMin.Key) ||
										 logicValue.Find(RandomVolleyFields::ScaleMax.Key);

			if (hasRandomFields)
			{
				if (!randomSets || !randomSets->Is_Array() || randomSets->Get_Array().empty() ||
					randomSets->Get_Array().size() > 32u || !logicValue.Find(RandomVolleyFields::Interval.Key) ||
					!logicValue.Find(RandomVolleyFields::Radius.Key) ||
					!logicValue.Find(RandomVolleyFields::HeightTolerance.Key))
				{
					outStatus = "SHOWTIME random volley fields must be supplied together with 1..32 ordered sets.";
					return false;
				}

				for (const auto& set : randomSets->Get_Array())
				{
					// 판단 2-1-5. 내부 빈 배열은 연결 전 Draft의 placeholder다. set 순서와 병렬 Hits를
					// 그대로 읽고, Product 또는 잘못된 명시 참조는 뒤의 Pattern 검증에서 거절한다.
					if (!set.Is_Array() || set.Get_Array().size() > 64u)
					{
						outStatus = "SHOWTIME random volley supports at most 64 occurrence IDs.";
						return false;
					}

					vector<string> ids;

					for (const auto& id : set.Get_Array())
					{
						if (!id.Is_String())
						{
							outStatus = "SHOWTIME random occurrence ID must be text.";
							return false;
						}

						ids.push_back(id.Get_String());
					}

					volleyOccurrences.push_back(std::move(ids));
				}
			}

			const DATA_JSON_VALUE* const homing = logicValue.Find("homing");
			const DATA_JSON_VALUE* const endsPattern = logicValue.Find("endsPatternOnSuccess");
			const DATA_JSON_VALUE* const forcePush = logicValue.Find(PushFields::Force.Key);
			const DATA_JSON_VALUE* const pushCanLeaveArena = logicValue.Find(PushFields::LeaveArena.Key);
			const DATA_JSON_VALUE* const pushBallistic = logicValue.Find(PushFields::Ballistic.Key);
			const DATA_JSON_VALUE* const rearmOnExit = logicValue.Find("rearmOnExit");
			const DATA_JSON_VALUE* const repeatAfterKnockback = logicValue.Find("repeatAfterKnockback");
			const DATA_JSON_VALUE* const randomPlayerOnly = logicValue.Find("randomPlayerOnly");

			// 판단 2-1-6. 생략한 키는 stagedLogic의 기본값을 유지한다. 공통 타입과 수치 상한을 먼저 읽고
			// 판정 종류별 필수 키 조합은 아래에서 추가 검사한다.
			// 예외 1. 선택 필드는 존재하는 경우에만 해당 자료형의 값이나 목록으로 읽는다. 효과·소환·추적·타격·위치·카드 등 어느 한
			// 값이라도 형식 범위를 벗어나면 뒤 판독을 중단한다.
			// 예외 2. 이 단계는 필드값의 타입을 확정한다. 로직 ID를 진단에 남기며 부분적으로 읽은 로직은 정상 정의에 추가하지
			// 않는다.
			if (!Read_OptionalLogicText(logicValue, "sourceLogicId", stagedLogic.strSourceLogicId) ||
				!Read_OptionalLogicText(logicValue, "judgementKind", stagedLogic.strJudgementKind) ||
				!Read_OptionalLogicText(logicValue, BINGO_ACTIVE_MODE_KEY, stagedLogic.Bingo.strBingoActiveMode) ||
				!CDataFieldReader::Read_OptionalUnsigned(logicValue, BINGO_FIELDS, stagedLogic.Bingo) ||
				!CDataFieldReader::Read_StagedFields(logicValue, stagedLogic.Push, PushFields::Fields) ||
				!CDataFieldReader::Read_StagedFields(logicValue, stagedLogic.Airborne, AirborneFields::Fields) ||
				!CDataFieldReader::Read_StagedFields(logicValue, stagedLogic.Bomb, BombFields::Fields) ||
				!CDataFieldReader::Read_StagedFields(
					logicValue,
					stagedLogic.RandomVolley,
					RandomVolleyFields::Fields) ||

				// trigger 종류와 고정/추적 표현·폭탄 템플릿의 ID 및 수치를 읽는다.
				!Read_OptionalLogicText(logicValue, "triggerKind", stagedLogic.strTriggerKind) ||
				!Read_OptionalLogicText(
					logicValue,
					"colliderDamageContactRole",
					stagedLogic.Contact.strColliderDamageContactRole) ||
				!Read_OptionalLogicText(
					logicValue,
					"fixedSelectionGroupId",
					stagedLogic.Tracking.strFixedSelectionGroupId) ||
				!Read_OptionalLogicText(
					logicValue,
					"trackingPresentationOccurrenceId",
					stagedLogic.Tracking.strTrackingPresentationOccurrenceId) ||
				!Read_OptionalLogicUnsigned(
					logicValue,
					"spawnIntervalMs",
					MAX_TIME_MS,
					stagedLogic.Tracking.iSpawnIntervalMs) ||
				!Read_OptionalLogicFinite(
					logicValue,
					"followSpeedScale",
					.01,
					10.0,
					stagedLogic.Tracking.fFollowSpeedScale) ||

				// 추적 투사체의 표현·속도·반경·수명과 무작위 volley 공간/배율 값을 읽는다.
				!Try_ParseTextList(logicValue.Find("visualIds"), 4u, stagedLogic.Pursuit.PursuitVisualIds) ||
				!Try_ParseTextList(logicValue.Find("cardSymbols"), 4u, stagedLogic.Pursuit.PursuitCardSymbols) ||
				!Read_OptionalLogicText(logicValue, "contactVisualId", stagedLogic.Pursuit.strContactVisualId) ||
				!Read_OptionalLogicFinite(logicValue, "speedMps", .01, 100.0, stagedLogic.Pursuit.fPursuitSpeedMps) ||
				!Read_OptionalLogicFinite(
					logicValue,
					"contactRadiusM",
					.01,
					10.0,
					stagedLogic.Pursuit.fContactRadiusM) ||
				!Read_OptionalLogicFinite(logicValue, "spawnRadiusM", 0.0, 100.0, stagedLogic.Pursuit.fSpawnRadiusM) ||
				!Read_OptionalLogicUnsigned(
					logicValue,
					"lifetimeMs",
					MAX_TIME_MS,
					stagedLogic.Pursuit.iPursuitLifetimeMs) ||
				!Read_OptionalLogicUnsigned(logicValue, "countPerWave", 16u, stagedLogic.Pursuit.iCountPerWave) ||
				(homing && !homing->Is_Boolean()) ||

				// 구역/시선 판정과 방향 분신을 읽는다. maxDistanceM은 추적 투사체 종류일 때 별도 필드로 간다.
				!Read_OptionalLogicText(logicValue, "insideOutcome", stagedLogic.Judgement.strInsideOutcome) ||
				!Read_OptionalLogicUnsigned(logicValue, "sectorCount", 64u, stagedLogic.Region.iSectorCount) ||
				!Try_ParseTextList(logicValue.Find("sectorSymbols"), 64u, stagedLogic.Region.SectorSymbols) ||
				!Try_ParseTextList(logicValue.Find("regionIds"), 8u, stagedLogic.Region.RegionIds) ||
				!Read_OptionalLogicFinite(logicValue, "centerX", -100000.0, 100000.0, stagedLogic.Region.fCenterX) ||
				!Read_OptionalLogicFinite(logicValue, "centerZ", -100000.0, 100000.0, stagedLogic.Region.fCenterZ) ||
				!Read_OptionalLogicFinite(logicValue, "outerRadiusM", 0.0, 1000.0, stagedLogic.Region.fOuterRadiusM) ||
				!Read_OptionalLogicText(
					logicValue,
					"worldSequenceInstanceId",
					stagedLogic.Region.strWorldSequenceInstanceId) ||
				!Read_OptionalLogicFinite(
					logicValue,
					"halfAngleDegrees",
					0.0,
					180.0,
					stagedLogic.Region.fHalfAngleDegrees) ||
				!Read_OptionalLogicFinite(
					logicValue,
					"maxDistanceM",
					0.0,
					1000.0,
					(stagedLogic.strJudgementKind == "PURSUIT_PROJECTILES" ||
					 stagedLogic.strJudgementKind == "CARD_DICE_BIND" ||
					 stagedLogic.strTriggerKind == "PURSUIT_PROJECTILES")
						? stagedLogic.Pursuit.fPursuitMaxDistanceM
						: stagedLogic.Region.fMaxDistanceM) ||
				!Try_ParseTextList(
					logicValue.Find("directionPatternIds"),
					4u,
					stagedLogic.Clones.DirectionPatternIds) ||
				!Read_OptionalLogicText(logicValue, "cloneEndStageId", stagedLogic.Clones.strCloneEndStageId) ||
				!Read_OptionalLogicText(
					logicValue,
					"summonOccurrenceId",
					stagedLogic.PatternCompletion.strSummonOccurrenceId) ||
				!Try_ParseTextList(logicValue.Find("patternIds"), 16u, stagedLogic.PatternCompletion.PatternIds) ||
				!Read_OptionalLogicUnsigned(
					logicValue,
					"completionCount",
					16u,
					stagedLogic.PatternCompletion.iCompletionCount) ||
				!Read_OptionalLogicUnsigned(logicValue, "poseIndex", 7u, stagedLogic.Judgement.iPoseIndex) ||
				!Read_OptionalLogicUnsigned(
					logicValue,
					"threshold",
					(numeric_limits<uint32_t>::max)(),
					stagedLogic.Judgement.iThreshold) ||
				!Read_OptionalLogicFinite(
					logicValue,
					"shieldArcDegrees",
					0.0,
					360.0,
					stagedLogic.Judgement.fShieldArcDegrees) ||
				!Read_OptionalLogicFinite(
					logicValue,
					"normalYawOffsetDegrees",
					-360.0,
					360.0,
					stagedLogic.Judgement.fNormalYawOffsetDegrees) ||
				!Read_OptionalLogicFinite(
					logicValue,
					"faceCenterYawOffsetDegrees",
					-360.0,
					360.0,
					stagedLogic.Clones.fFaceCenterYawOffsetDegrees) ||
				(nullptr != endsPattern && !endsPattern->Is_Boolean()) ||

				// 결과의 대상·피해·밀치기와 후속 표현 참조다. 단위가 있는 키는 ms/m/degree별 경계를 사용한다.
				!Read_OptionalLogicText(logicValue, "outcomeKind", stagedLogic.strOutcomeKind) ||
				!Read_OptionalLogicFinite(
					logicValue,
					"targetRadiusM",
					.01,
					1000.0,
					stagedLogic.Attachment.fTargetRadiusM) ||
				!Read_OptionalLogicText(
					logicValue,
					"targetWorldInstanceId",
					stagedLogic.Attachment.strTargetWorldInstanceId) ||
				!Read_OptionalLogicText(logicValue, "motionInstanceId", stagedLogic.Attachment.strMotionInstanceId) ||
				!Read_OptionalLogicUnsigned(logicValue, "percent", 100u, stagedLogic.Outcome.iPercent) ||
				!Read_OptionalLogicUnsigned(
					logicValue,
					"damageAmount",
					1000000000u,
					stagedLogic.Outcome.iDamageAmount) ||
				!Read_OptionalLogicUnsigned(logicValue, "marioStage", 4u, stagedLogic.Outcome.iMarioEntryStage) ||
				!Read_OptionalLogicUnsigned(logicValue, "durationMs", MAX_TIME_MS, stagedLogic.Outcome.iDurationMs) ||
				!Read_OptionalLogicUnsigned(
					logicValue,
					"repeatIntervalMs",
					MAX_TIME_MS,
					stagedLogic.Contact.iRepeatIntervalMs) ||
				!Read_OptionalLogicUnsigned(
					logicValue,
					"soldierMaxHp",
					2000000000u,
					stagedLogic.Soldiers.iSoldierMaxHp) ||
				!Read_OptionalLogicUnsigned(
					logicValue,
					"soldierDamage",
					2000000000u,
					stagedLogic.Soldiers.iSoldierDamage) ||
				!Read_OptionalLogicFinite(
					logicValue,
					"spawnRadiusMinM",
					0.0,
					100.0,
					stagedLogic.Soldiers.fSpawnRadiusMinM) ||
				!Read_OptionalLogicFinite(
					logicValue,
					"spawnRadiusMaxM",
					0.0,
					100.0,
					stagedLogic.Soldiers.fSpawnRadiusMaxM) ||
				(nullptr != rearmOnExit && !rearmOnExit->Is_Boolean()) ||
				(nullptr != repeatAfterKnockback && !repeatAfterKnockback->Is_Boolean()) ||
				!Read_OptionalLogicText(logicValue, "followupPatternId", stagedLogic.Outcome.strFollowupPatternId) ||
				!Read_OptionalLogicText(logicValue, "sceneProfileId", stagedLogic.Outcome.strSceneProfileId) ||
				!Read_OptionalLogicText(logicValue, "effectResourceId", stagedLogic.Outcome.strEffectResourceId) ||
				!Read_OptionalLogicText(logicValue, "lightResourceId", stagedLogic.Outcome.strLightResourceId) ||
				!Read_OptionalLogicText(logicValue, "soundResourceId", stagedLogic.Outcome.strSoundResourceId) ||
				!Read_OptionalLogicText(logicValue, "attachmentSlot", stagedLogic.Attachment.strAttachmentSlot) ||
				!Read_OptionalLogicUnsigned(
					logicValue,
					"effectDelayMs",
					MAX_TIME_MS,
					stagedLogic.Outcome.iEffectDelayMs) ||

				// 플레이어 입장·공중 이동·원형 배치·돌진과 접촉 대상 매핑의 값을 읽는다.
				!Read_OptionalLogicText(logicValue, "triggerKind", stagedLogic.strTriggerKind) ||
				!Try_ParseTextList(
					logicValue.Find("playerEntryEffectOccurrenceIds"),
					4u,
					stagedLogic.PlayerEffects.PlayerEntryEffectOccurrenceIds) ||
				!Read_OptionalLogicText(
					logicValue,
					"selectedEffectGroupId",
					stagedLogic.SelectedFlight.strSelectedEffectGroupId) ||
				!Read_OptionalLogicUnsigned(
					logicValue,
					"selectedFlightMs",
					MAX_TIME_MS,
					stagedLogic.SelectedFlight.iSelectedFlightMs) ||
				!Read_OptionalLogicFinite(
					logicValue,
					"selectedFlightArcHeightM",
					0.0,
					1000.0,
					stagedLogic.SelectedFlight.fSelectedFlightArcHeightM) ||
				!Read_OptionalLogicUnsigned(
					logicValue,
					"countPerPlayer",
					8u,
					stagedLogic.PlayerEffects.iCountPerPlayer) ||
				!Read_OptionalLogicFinite(
					logicValue,
					"radiusM",
					0.0,
					20.0,
					stagedLogic.PlayerEffects.fPlayerEffectRadiusM) ||
				!Read_OptionalLogicUnsigned(
					logicValue,
					"effectLifetimeMs",
					MAX_TIME_MS,
					stagedLogic.PlayerEffects.iEffectLifetimeMs) ||
				!Read_OptionalLogicUnsigned(
					logicValue,
					"arenaRandomCount",
					32u,
					stagedLogic.PlayerEffects.iArenaRandomCount) ||
				!Read_OptionalLogicFinite(
					logicValue,
					"arenaRandomRadiusM",
					0.0,
					100.0,
					stagedLogic.PlayerEffects.fArenaRandomRadiusM) ||
				!Read_OptionalLogicFinite(
					logicValue,
					"arenaHeightToleranceM",
					0.0,
					10.0,
					stagedLogic.PlayerEffects.fArenaHeightToleranceM) ||
				!Read_OptionalLogicFinite(
					logicValue,
					"arenaMinimumSpacingM",
					0.0,
					20.0,
					stagedLogic.PlayerEffects.fArenaMinimumSpacingM) ||
				(nullptr != randomPlayerOnly && !randomPlayerOnly->Is_Boolean()) ||
				!Read_OptionalLogicFinite(
					logicValue,
					"bossChargeDistanceM",
					0.0,
					1000.0,
					stagedLogic.BossMovement.fBossChargeDistanceM) ||
				!Read_OptionalLogicFinite(
					logicValue,
					"chargeYawOffsetDegrees",
					-360.0,
					360.0,
					stagedLogic.BossMovement.fChargeYawOffsetDegrees) ||
				!Read_OptionalLogicText(logicValue, "hudMode", stagedLogic.BossMovement.strHudMode) ||
				!Read_OptionalLogicText(logicValue, "clonePatternId", stagedLogic.Clones.strClonePatternId) ||
				!Try_ParseTextList(
					logicValue.Find("targetWorldOccurrenceIds"),
					64u,
					stagedLogic.BossMovement.TargetWorldOccurrenceIds) ||
				!Read_OptionalLogicText(logicValue, "contactGroupId", stagedLogic.Contact.strContactGroupId) ||
				!Read_OptionalLogicUnsigned(
					logicValue,
					"contactPriority",
					1000u,
					stagedLogic.Contact.iContactPriority) ||
				!Read_OptionalLogicText(
					logicValue,
					"targetLogicOccurrenceId",
					stagedLogic.BossMovement.strTargetLogicOccurrenceId) ||
				!Read_OptionalLogicText(
					logicValue,
					"contactTargetWorldOccurrenceId",
					stagedLogic.Contact.strContactTargetWorldOccurrenceId))
			{
				outStatus = "KoukuSaydon Logic definition typed value is invalid: " + stagedLogic.strLogicId;
				return false;
			}

			// 형식이 맞는 선택 키라도 허용된 종류에만 붙을 수 있다.
			// 빙고와 병사 소환, 카드 미로 입장, FEAR 사운드의 키 소유를 순서대로 제한한다.
			const array<const char*, 7> bingoKeys{
				"bingoActiveMode",
				"bingoFirstBombDelayMs",
				"bingoBombIntervalMs",
				"bingoBombMarkMs",
				"bingoBombDropDelayMs",
				"bingoBombFuseMs",
				"bingoInitialMarkedCells"};
			bool hasBingoField = false;

			for (const char* key : bingoKeys)
			{
				if (logicValue.Find(key))
				{
					hasBingoField = true;
					break;
				}
			}

			if (hasBingoField &&
				(stagedLogic.strLogicType != "DURATION" || stagedLogic.strJudgementKind != "BINGO_BOARD"))
			{
				outStatus = "Bingo settings belong only to DURATION BINGO_BOARD.";
				return false;
			}

			const bool soldierFields = logicValue.Find("soldierMaxHp") || logicValue.Find("soldierDamage") ||
									   logicValue.Find("soldierCounts") || logicValue.Find("spawnRadiusMinM") ||
									   logicValue.Find("spawnRadiusMaxM");

			if (soldierFields &&
				(stagedLogic.strLogicType != "TRIGGER" || stagedLogic.strTriggerKind != "CARD_RAIN_SOLDIERS"))
			{
				outStatus = "Card soldier fields belong only to CARD_RAIN_SOLDIERS.";
				return false;
			}

			if (const auto* counts = logicValue.Find("soldierCounts"))
			{
				if (!counts->Is_Array() || counts->Get_Array().size() != 3u)
				{
					outStatus = "soldierCounts needs club, heart and diamond counts.";
					return false;
				}

				for (size_t i = 0u; i < 3u; ++i)
				{
					if (!CDataFieldReader::Try_ParseUnsigned(
							counts->Get_Array()[i],
							32u,
							stagedLogic.Soldiers.SoldierCounts[i]))
					{
						outStatus = "Card soldier count must be 0..32.";
						return false;
					}
				}
			}

			if (stagedLogic.strTriggerKind == "CARD_RAIN_SOLDIERS" &&
				!CDataFieldReader::Has_Properties(
					logicValue,
					{"logicId", "displayName", "logicType", "triggerKind"},
					{"soldierCounts", "soldierMaxHp", "soldierDamage", "spawnRadiusMinM", "spawnRadiusMaxM"}))
			{
				outStatus = "CARD_RAIN_SOLDIERS only accepts soldier counts, HP/damage overrides and spawn radius.";
				return false;
			}

			const bool stagePlayers =
				stagedLogic.strLogicType == "TRIGGER" && stagedLogic.strTriggerKind == "CARD_MAZE_STAGE_PLAYERS";

			if (const auto* ids = logicValue.Find("playerEntryEffectOccurrenceIds");
				ids && ids->Get_Array().size() != stagedLogic.PlayerEffects.PlayerEntryEffectOccurrenceIds.size())
			{
				outStatus = "Player entry Effect occurrence IDs must not be empty.";
				return false;
			}

			if (stagePlayers &&
				!Has_ExactProperties(
					logicValue,
					{"logicId", "displayName", "logicType", "triggerKind", "playerEntryEffectOccurrenceIds"}))
			{
				outStatus = "CARD_MAZE_STAGE_PLAYERS carries only ordered Effect references.";
				return false;
			}

			if (stagePlayers != (logicValue.Find("playerEntryEffectOccurrenceIds") != nullptr))
			{
				outStatus =
					"CARD_MAZE_STAGE_PLAYERS requires playerEntryEffectOccurrenceIds, and no other kind accepts it.";
				return false;
			}

			if (logicValue.Find("soundResourceId") &&
				(stagedLogic.strLogicType != "RESULT" || stagedLogic.strOutcomeKind != "FEAR"))
			{
				outStatus = "Only FEAR owns soundResourceId.";
				return false;
			}

			// 추적 투사체는 공통 필수 키를 함께 요구한다. 선택 카드 기호와 회당 개수는 별도로 검사하며
			// 시선·방향 분신·공중 이동의 전용 키도 해당 판정 종류와 맞춘다.
			const bool pursuit = Kouku_LogicHasPursuitPolicy(stagedLogic);

			// 판단 2-1-7. 선택 정책의 생략과 명시한 0/false/빈 배열을 구별한다. 한 키라도 썼으면 전체 정책이어야
			// 하며, 누락된 카드 목록을 구형 속박 정의로 조용히 바꾸지 않는다.
			if (stagedLogic.strLogicType == "DURATION" && stagedLogic.strJudgementKind == "CARD_DICE_BIND")
			{
				bool hasPursuitKey = false;

				for (const char* key :
					 {"visualIds",
					  "cardSymbols",
					  "contactVisualId",
					  "speedMps",
					  "contactRadiusM",
					  "spawnRadiusM",
					  "lifetimeMs",
					  "spawnIntervalMs",
					  "homing",
					  "countPerWave",
					  "maxDistanceM",
					  "projectileHits"})
				{
					hasPursuitKey = hasPursuitKey || logicValue.Find(key) != nullptr;
				}

				if (hasPursuitKey && !pursuit)
				{
					outStatus = "CARD_DICE_BIND pursuit fields require a complete policy with nonempty visualIds.";
					return false;
				}
			}

			if (logicValue.Find("cardSymbols") &&
				(!pursuit || stagedLogic.Pursuit.PursuitCardSymbols.empty() ||
				 logicValue.Find("cardSymbols")->Get_Array().size() != stagedLogic.Pursuit.PursuitCardSymbols.size()))
			{
				outStatus = "cardSymbols requires one symbol per PURSUIT_PROJECTILES visual.";
				return false;
			}

			for (const char* key :
				 {"visualIds", "contactVisualId", "speedMps", "contactRadiusM", "spawnRadiusM", "lifetimeMs", "homing"})
			{
				if (pursuit != (logicValue.Find(key) != nullptr))
				{
					outStatus = "PURSUIT_PROJECTILES fields must be supplied together on that judgement kind.";
					return false;
				}
			}

			if (logicValue.Find("countPerWave") && (!pursuit || stagedLogic.Pursuit.iCountPerWave == 0u))
			{
				outStatus = "countPerWave requires PURSUIT_PROJECTILES and a count of 1..16.";
				return false;
			}

			if (const auto* gaze = logicValue.Find("gazeDuringWindow"))
			{
				if (!gaze->Is_Boolean() || stagedLogic.strLogicType != "DURATION" ||
					stagedLogic.strJudgementKind != "GAZE_REAL_BOSS")
				{
					outStatus = "gazeDuringWindow is Boolean and belongs only to GAZE_REAL_BOSS.";
					return false;
				}

				stagedLogic.Judgement.bGazeDuringWindow = gaze->Get_Boolean();
			}

			if (homing)
			{
				stagedLogic.Pursuit.bPursuitHoming = homing->Get_Boolean();
			}

			const bool cross =
				stagedLogic.strLogicType == "DURATION" && stagedLogic.strJudgementKind == "CROSS_DIRECTION_CLONES";

			if ((cross != (logicValue.Find("directionPatternIds") != nullptr)) ||
				(cross != (logicValue.Find("cloneEndStageId") != nullptr)) ||
				(cross != (logicValue.Find("summonOccurrenceId") != nullptr)))
			{
				outStatus =
					"CROSS_DIRECTION_CLONES requires directionPatternIds, cloneEndStageId and summonOccurrenceId together.";
				return false;
			}

			const bool airborne =
				stagedLogic.strLogicType == "TRIGGER" && stagedLogic.strTriggerKind == "ALBION_AIRBORNE";

			if ((airborne &&
				 (!logicValue.Find(AirborneFields::Phase.Key) || !logicValue.Find(AirborneFields::Height.Key) ||
				  !logicValue.Find(AirborneFields::Duration.Key) || !logicValue.Find("teleportPosition"))) ||
				(!airborne &&
				 (logicValue.Find(AirborneFields::Phase.Key) || logicValue.Find(AirborneFields::Height.Key) ||
				  logicValue.Find(AirborneFields::Duration.Key) || logicValue.Find(AirborneFields::Policy.Key) ||
				  logicValue.Find("selectedEffectGroupId"))))
			{
				outStatus = "ALBION_AIRBORNE requires phase, height, duration and teleportPosition together.";
				return false;
			}

			if (rearmOnExit)
			{
				stagedLogic.Contact.bRearmOnExit = rearmOnExit->Get_Boolean();
			}

			if (repeatAfterKnockback)
			{
				stagedLogic.Contact.bRepeatAfterKnockback = repeatAfterKnockback->Get_Boolean();
			}

			if (randomPlayerOnly)
			{
				stagedLogic.PlayerEffects.bRandomPlayerOnly = randomPlayerOnly->Get_Boolean();
			}

			// 판단 2-1-8. 선택 불리언을 대입한 뒤 청색 원 배치와 피해/재진입 옵션의 조합을 제한한다.
			// 밀치기 거리와 시간은 함께 있어야 하며 종류별 의미 검사는 뒤의 구조 검증으로 이어진다.
			if ((logicValue.Find("arenaRandomCount") || logicValue.Find("arenaRandomRadiusM") ||
				 logicValue.Find("arenaHeightToleranceM") || logicValue.Find("arenaMinimumSpacingM") ||
				 randomPlayerOnly) &&
				(stagedLogic.strLogicType != "TRIGGER" || stagedLogic.strTriggerKind != "ALBION_BLUE_CIRCLE"))
			{
				outStatus = "Arena circle placement and randomPlayerOnly belong to ALBION_BLUE_CIRCLE.";
				return false;
			}

			// 예외 1. 방향·거리·시간·높이 등 밀침 설정은 고정/최대 HP 비율 피해에만 쓰고 거리와 시간은 한 쌍이어야 한다.
			// 예외 2. 재무장과 밀친 뒤 반복은 ENTER_AREA만, 주기 반복은 ENTER_AREA나 AREA_OVERLAP만
			// 소유한다. 다른 종류의 필드가 섞인 로직은 거절한다.
			if (((logicValue.Find(PushFields::Direction.Key) || forcePush || pushCanLeaveArena || pushBallistic ||
				  logicValue.Find(PushFields::Height.Key) || logicValue.Find(PushFields::Yaw.Key)) &&
				 (stagedLogic.strOutcomeKind != "MAX_HP_PERCENT_DAMAGE" &&
				  stagedLogic.strOutcomeKind != "FIXED_DAMAGE")) ||
				(logicValue.Find(PushFields::Range.Key) != nullptr) !=
					(logicValue.Find(PushFields::Time.Key) != nullptr) ||
				((logicValue.Find(PushFields::Range.Key) || logicValue.Find(PushFields::Time.Key)) &&
				 (stagedLogic.strOutcomeKind != "MAX_HP_PERCENT_DAMAGE" &&
				  stagedLogic.strOutcomeKind != "FIXED_DAMAGE")) ||
				((rearmOnExit || repeatAfterKnockback) &&
				 (stagedLogic.strLogicType != "TRIGGER" || stagedLogic.strTriggerKind != "ENTER_AREA")) ||
				(logicValue.Find("repeatIntervalMs") &&
				 !((stagedLogic.strLogicType == "TRIGGER" && stagedLogic.strTriggerKind == "ENTER_AREA") ||
				   (stagedLogic.strLogicType == "DURATION" && stagedLogic.strJudgementKind == "AREA_OVERLAP"))))
			{
				outStatus = "Knockback fields belong together on a damage Result; rearmOnExit belongs to ENTER_AREA.";
				return false;
			}

			// 잡기 결과만 부착 슬롯과 gripLocalOffset을 함께 가진다. offset은 forward/up/right 순서의 m 값이며
			// 여기서는 각 성분 범위만 읽고 실제 손 본 transform은 계산하지 않는다.
			const auto* grip = logicValue.Find("gripLocalOffset");

			if ((stagedLogic.strOutcomeKind == "CAPTURE_PLAYER") != (grip != nullptr) ||
				(stagedLogic.strOutcomeKind == "CAPTURE_PLAYER") != (logicValue.Find("attachmentSlot") != nullptr))
			{
				outStatus = "CAPTURE_PLAYER requires attachmentSlot and gripLocalOffset together.";
				return false;
			}

			if (grip)
			{
				if (!CDataFieldReader::Has_Properties(*grip, {"forwardM", "upM", "rightM"}, {}))
				{
					outStatus = "Capture gripLocalOffset requires forwardM/upM/rightM.";
					return false;
				}

				size_t axis = 0u;

				for (const auto* field : {"forwardM", "upM", "rightM"})
				{
					const auto* value = grip->Find(field);

					if (!value || !Try_ParseFinite(*value, -10.0, 10.0, stagedLogic.Attachment.GripLocalOffset[axis++]))
					{
						outStatus = "Capture grip offset must be finite -10..10 m.";
						return false;
					}
				}
			}

			// 접촉 대상 목록과 대상별 motion ID 매핑을 읽는다. 빈 원소 누락 여부와 행 형식을 확인하고
			// 실제 World 배치·motion 연결은 모든 정의를 읽은 뒤 검사한다.
			if (const auto* targets = logicValue.Find("targetWorldOccurrenceIds");
				targets && targets->Get_Array().size() != stagedLogic.BossMovement.TargetWorldOccurrenceIds.size())
			{
				outStatus = "Contact target placement IDs must not be empty.";
				return false;
			}

			if (const auto* mappings = logicValue.Find("contactMotions"))
			{
				if (!mappings->Is_Array() || mappings->Get_Array().size() > 64u)
				{
					outStatus = "contactMotions must contain up to 64 target/motion mappings.";
					return false;
				}

				for (const auto& row : mappings->Get_Array())
				{
					if (!CDataFieldReader::Has_Properties(row, {"targetWorldOccurrenceId", "motionInstanceId"}, {}))
					{
						outStatus = "Contact motion mapping has unexpected properties.";
						return false;
					}

					const auto* target = Required(row, "targetWorldOccurrenceId", DATA_JSON_TYPE::STRING);
					const auto* motion = Required(row, "motionInstanceId", DATA_JSON_TYPE::STRING);

					if (!target || !motion)
					{
						outStatus = "Contact motion mapping must contain stable IDs.";
						return false;
					}

					stagedLogic.Contact.ContactMotions.push_back({target->Get_String(), motion->Get_String()});
				}
			}

			// 판단 2-1-9. 선택 비행 offset·순간이동 XYZ·시계 방향은 각 배열의 길이와 수치 범위로 읽는다.
			// 순간이동이나 비행을 이 함수에서 적용하지 않는다.
			if (const auto* pos = logicValue.Find("selectedFlightSourceOffset"))
			{
				// 판단 2-1-9-1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 pos의 JSON 형식을 먼저 확인한다.
				if (!pos->Is_Array() || pos->Get_Array().size() != 3u)
				{
					outStatus = "selectedFlightSourceOffset must contain XYZ.";
					return false;
				}

				for (size_t i = 0; i < 3u; ++i)
				{
					if (!Try_ParseFinite(
							pos->Get_Array()[i],
							-1000.0,
							1000.0,
							stagedLogic.SelectedFlight.SelectedFlightSourceOffset[i]))
					{
						outStatus = "selectedFlightSourceOffset must be finite.";
						return false;
					}
				}
			}

			if (const auto* pos = logicValue.Find("teleportPosition"))
			{
				if (!pos->Is_Array() || pos->Get_Array().size() != 3u)
				{
					outStatus = "teleportPosition must contain XYZ.";
					return false;
				}

				for (size_t i = 0; i < 3u; ++i)
				{
					if (!Try_ParseFinite(
							pos->Get_Array()[i],
							-100000.0,
							100000.0,
							stagedLogic.BossMovement.TeleportPosition[i]))
					{
						outStatus = "teleportPosition must be finite.";
						return false;
					}
				}
			}

			if (const auto* hours = logicValue.Find("clockHours"))
			{
				if (!hours->Is_Array() || hours->Get_Array().size() != 3u)
				{
					outStatus = "clockHours must contain three hours.";
					return false;
				}

				for (const auto& value : hours->Get_Array())
				{
					uint32_t hour = 0u;

					// 판단 2-1-10. stagedLogic.Clones.ClockHours.push_back도 hour를 사용하므로 먼저 Try_ParseUnsigned의 결과를 확인한다. 이
					// 경우에는 false를 반환한다.
					if (!CDataFieldReader::Try_ParseUnsigned(value, 12u, hour) || hour == 0u)
					{
						outStatus = "clockHours must be 1..12.";
						return false;
					}

					stagedLogic.Clones.ClockHours.push_back(hour);
				}
			}

			// 판단 2-1-11. 종류별 누락 기본값을 마무리한다. 빙고 완료 줄 수는 threshold 키가 없을 때만 3으로 보충하고
			// 폭탄 키 묶음에 빈 참조가 없으면 Logic 정의를 지역 카탈로그에 추가한다.
			if (nullptr != endsPattern)
			{
				stagedLogic.Judgement.bEndsPatternOnSuccess = endsPattern->Get_Boolean();
			}

			if (stagedLogic.strJudgementKind == "BINGO_COMPLETED_LINES" && !logicValue.Find("threshold"))
			{
				stagedLogic.Judgement.iThreshold = 3u;
			}

			if (bombKeyCount && (stagedLogic.Bomb.strBombPresentationOccurrenceId.empty() ||
								 stagedLogic.Bomb.strBombExplosionPresentationOccurrenceId.empty() ||
								 stagedLogic.Bomb.strBombSectorPresentationOccurrenceId.empty()))
			{
				outStatus = "Tracking bomb references cannot be empty.";
				return false;
			}

			staged.Logics.push_back(std::move(stagedLogic));
		}
	}

	return true;
}

// 호출 위치 · CKoukuCompositionParser::Parse_Document
bool CKoukuCompositionParser::Parse_SummonResources(
	const DATA_JSON_VALUE& root, KOUKU_SAYDON_COMPOSITION_DOCUMENT& staged, string& outStatus)
{
	// Summon은 자체 정의를 먼저 읽고 정책을 검증한다. 방향 분신의 추가 필드가 하나라도 있으면
	// 종류·네 방향 참조 목록·종료 단계를 함께 요구하며 realPatternId는 선택값이다.
	const DATA_JSON_VALUE* const nextSummonOrdinal = root.Find("nextSummonOrdinal");
	const DATA_JSON_VALUE* const summons = root.Find("summons");

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 summons의 JSON 형식을 먼저 확인한다.
	if ((nullptr != nextSummonOrdinal &&
		 (!CDataFieldReader::Try_ParseUnsigned(*nextSummonOrdinal, MAX_NEXT_ORDINAL, staged.iNextSummonOrdinal) ||
		  0u == staged.iNextSummonOrdinal)) ||
		(nullptr != summons && (!summons->Is_Array() || summons->Get_Array().size() > MAX_SUMMONS)))
	{
		outStatus = "KoukuSaydon composition Summon catalog header is invalid.";
		return false;
	}

	// 판단 2. summons의 참조를 얻은 경우에만 멤버 Get_Array에 접근한다.
	if (nullptr != summons)
	{
		staged.Summons.reserve(summons->Get_Array().size());

		// 판단 2-1. summons->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
		for (const DATA_JSON_VALUE& summonValue : summons->Get_Array())
		{
			if (!CDataFieldReader::Has_Properties(
					summonValue,
					{"summonId", "displayName"},
					{"summonKind",
					 "directionPatternIds",
					 "cloneEndStageId",
					 "realPatternId",
					 "sourceLogicId",
					 "randomRealSlot"}))
			{
				outStatus = "KoukuSaydon Summon definition has unexpected properties.";
				return false;
			}

			const DATA_JSON_VALUE* const summonId = Required(summonValue, "summonId", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* const summonName = Required(summonValue, "displayName", DATA_JSON_TYPE::STRING);

			// 판단 2-1-1. summonId의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == summonId || nullptr == summonName)
			{
				outStatus = "KoukuSaydon Summon definition value or type is invalid.";
				return false;
			}

			KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION stagedSummon;
			stagedSummon.strSummonId = summonId->Get_String();
			stagedSummon.strDisplayName = summonName->Get_String();

			const auto* kind = summonValue.Find("summonKind");
			const auto* directions = summonValue.Find("directionPatternIds");
			const auto* cutoff = summonValue.Find("cloneEndStageId");
			const auto* real = summonValue.Find("realPatternId");
			const auto* source = summonValue.Find("sourceLogicId");
			const auto* random = summonValue.Find("randomRealSlot");

			if (kind || directions || cutoff || real || source || random)
			{
				// 판단 2-1-2. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 kind의 JSON 형식을 먼저 확인한다.
				if (!kind || !kind->Is_String())
				{
					outStatus = "Summon playback fields require a supported summonKind.";
					return false;
				}

				stagedSummon.strSummonKind = kind->Get_String();

				if (stagedSummon.strSummonKind == "REAL_GAZE_CLONES")
				{
					if (!source || !source->Is_String() || !Is_StableId(source->Get_String()) ||
						(random && !random->Is_Boolean()) || directions || cutoff || real)
					{
						outStatus = "Real gaze Summon requires sourceLogicId and optional Boolean randomRealSlot only.";
						return false;
					}

					stagedSummon.strSourceLogicId = source->Get_String();
					stagedSummon.bRandomRealSlot = random && random->Get_Boolean();
				}
				else if (stagedSummon.strSummonKind == "CROSS_DIRECTION_CLONES")
				{
					if (!directions || !cutoff || !cutoff->Is_String() || source || random ||
						!Try_ParseTextList(directions, 4u, stagedSummon.DirectionPatternIds) ||
						(real && (!real->Is_String() || !Is_StableId(real->Get_String()))))
					{
						outStatus =
							"Cross direction Summon requires four Patterns, a clone end Stage and optional real Pattern.";
						return false;
					}

					stagedSummon.strCloneEndStageId = cutoff->Get_String();

					if (real)
					{
						stagedSummon.strRealPatternId = real->Get_String();
					}
				}
				else
				{
					outStatus = "Unknown Summon playback kind.";
					return false;
				}
			}

			if (!Validate_SummonPolicy(stagedSummon, outStatus))
			{
				return false;
			}

			staged.Summons.push_back(std::move(stagedSummon));
		}
	}

	return true;
}

// 호출 위치 · CKoukuCompositionParser::Parse_Document
bool CKoukuCompositionParser::Parse_WorldResources(
	const DATA_JSON_VALUE& root, KOUKU_SAYDON_COMPOSITION_DOCUMENT& staged, string& outStatus)
{
	// World는 시퀀스 인스턴스와 위치 보정·anchor·선택 리소스 ID를 읽는다.
	// 시퀀스 파일이나 모델을 여기서 로드하지 않으며 objectResourceId는 제공됐으면 비어 있을 수 없다.
	const DATA_JSON_VALUE* const nextWorldOrdinal = root.Find("nextWorldOrdinal");
	const DATA_JSON_VALUE* const worlds = root.Find("worlds");

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 worlds의 JSON 형식을 먼저 확인한다.
	if ((nullptr != nextWorldOrdinal &&
		 (!CDataFieldReader::Try_ParseUnsigned(*nextWorldOrdinal, MAX_NEXT_ORDINAL, staged.iNextWorldOrdinal) ||
		  0u == staged.iNextWorldOrdinal)) ||
		(nullptr != worlds && (!worlds->Is_Array() || worlds->Get_Array().size() > MAX_WORLDS)))
	{
		outStatus = "KoukuSaydon composition World catalog header is invalid.";
		return false;
	}

	// 판단 2. worlds의 참조를 얻은 경우에만 멤버 Get_Array에 접근한다.
	if (nullptr != worlds)
	{
		staged.Worlds.reserve(worlds->Get_Array().size());

		// 판단 2-1. worlds->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
		for (const DATA_JSON_VALUE& worldValue : worlds->Get_Array())
		{
			if (!CDataFieldReader::Has_Properties(
					worldValue,
					{"worldId", "displayName", "sequenceInstanceId"},
					{"positionOffset",
					 "anchorKind",
					 "anchorPosition",
					 "companionEffectResourceId",
					 "objectResourceId"}))
			{
				outStatus = "KoukuSaydon World definition has unexpected properties.";
				return false;
			}

			const DATA_JSON_VALUE* const worldId = Required(worldValue, "worldId", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* const worldName = Required(worldValue, "displayName", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* const instanceId =
				Required(worldValue, "sequenceInstanceId", DATA_JSON_TYPE::STRING);

			// 판단 2-1-1. worldId의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == worldId || nullptr == worldName || nullptr == instanceId)
			{
				outStatus = "KoukuSaydon World definition value or type is invalid.";
				return false;
			}

			KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION stagedWorld;
			stagedWorld.strWorldId = worldId->Get_String();
			stagedWorld.strDisplayName = worldName->Get_String();
			stagedWorld.strSequenceInstanceId = instanceId->Get_String();

			if (const auto* position = worldValue.Find("positionOffset"))
			{
				// 판단 2-1-2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 position의 JSON 형식을 먼저 확인한다.
				if (!position->Is_Array() || position->Get_Array().size() != 3u)
				{
					outStatus = "KoukuSaydon World positionOffset requires three numbers.";
					return false;
				}

				for (size_t i = 0u; i < 3u; ++i)
				{
					if (!Try_ParseFinite(position->Get_Array()[i], -100000.0, 100000.0, stagedWorld.PositionOffset[i]))
					{
						outStatus = "KoukuSaydon World positionOffset is not finite or exceeds 100000 metres.";
						return false;
					}
				}
			}

			if (!Read_PresentationText(worldValue, "objectResourceId", stagedWorld.strObjectResourceId) ||
				!Read_PresentationText(worldValue, "anchorKind", stagedWorld.strAnchorKind) ||
				!Read_PresentationText(
					worldValue,
					"companionEffectResourceId",
					stagedWorld.strCompanionEffectResourceId) ||
				!Read_PresentationVector(worldValue, "anchorPosition", stagedWorld.AnchorPosition, -100000.0, 100000.0))
			{
				outStatus = "Invalid World anchor.";
				return false;
			}

			if (worldValue.Find("objectResourceId") && stagedWorld.strObjectResourceId.empty())
			{
				outStatus = "World objectResourceId must be a nonempty Object ID when present.";
				return false;
			}

			staged.Worlds.push_back(std::move(stagedWorld));
		}
	}

	return true;
}

// 호출 위치 · CKoukuCompositionParser::Parse_Document
bool CKoukuCompositionParser::Parse_SceneProfileResources(
	const DATA_JSON_VALUE& root, KOUKU_SAYDON_COMPOSITION_DOCUMENT& staged, string& outStatus)
{
	// Scene Profile은 저작 ID·표시 이름·렌더링 profile ID만 보관한다.
	// 실제 렌더링 옵션을 이 파싱 단계에서 바꾸지 않는다.
	const DATA_JSON_VALUE* const nextSceneProfileOrdinal = root.Find("nextSceneProfileOrdinal");
	const DATA_JSON_VALUE* const sceneProfiles = root.Find("sceneProfiles");

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 sceneProfiles의 JSON 형식을 먼저 확인한다.
	if ((nullptr != nextSceneProfileOrdinal && (!CDataFieldReader::Try_ParseUnsigned(
													*nextSceneProfileOrdinal,
													MAX_NEXT_ORDINAL,
													staged.iNextSceneProfileOrdinal) ||
												0u == staged.iNextSceneProfileOrdinal)) ||
		(nullptr != sceneProfiles &&
		 (!sceneProfiles->Is_Array() || sceneProfiles->Get_Array().size() > MAX_SCENE_PROFILES)))
	{
		outStatus = "KoukuSaydon composition Scene Profile catalog header is invalid.";
		return false;
	}

	// 판단 2. sceneProfiles의 참조를 얻은 경우에만 멤버 Get_Array에 접근한다.
	if (nullptr != sceneProfiles)
	{
		staged.SceneProfiles.reserve(sceneProfiles->Get_Array().size());

		// 판단 2-1. staged.SceneProfiles에 넣을 값은 sceneProfiles->Get_Array()의 각 항목에서 가져온다.
		for (const DATA_JSON_VALUE& profileValue : sceneProfiles->Get_Array())
		{
			if (!Has_ExactProperties(profileValue, {"sceneProfileId", "displayName", "renderingProfileId"}))
			{
				outStatus = "KoukuSaydon Scene Profile definition has unexpected properties.";
				return false;
			}

			const DATA_JSON_VALUE* const profileId = Required(profileValue, "sceneProfileId", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* const profileName = Required(profileValue, "displayName", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* const renderingId =
				Required(profileValue, "renderingProfileId", DATA_JSON_TYPE::STRING);

			// 판단 2-1-1. profileId의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == profileId || nullptr == profileName || nullptr == renderingId)
			{
				outStatus = "KoukuSaydon Scene Profile definition value or type is invalid.";
				return false;
			}

			KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_DEFINITION stagedProfile;
			stagedProfile.strSceneProfileId = profileId->Get_String();
			stagedProfile.strDisplayName = profileName->Get_String();
			stagedProfile.strRenderingProfileId = renderingId->Get_String();
			staged.SceneProfiles.push_back(std::move(stagedProfile));
		}
	}

	return true;
}

// 호출 위치 · CKoukuCompositionParser::Parse_Document
bool CKoukuCompositionParser::Parse_PresentationResources(
	const DATA_JSON_VALUE& root, KOUKU_SAYDON_COMPOSITION_DOCUMENT& staged, string& outStatus)
{
	// 판단 1. 표현 리소스의 다음 순번과 최대 4096개 정의를 읽는다. 종류별 필드는 전용 reader가 검사하고
	// 문서 안의 ID 연결과 배치 조건은 후속 구조 검증에서 확인한다.
	if (const auto* ordinal = root.Find("nextPresentationResourceOrdinal"); nullptr != ordinal)
	{
		if (!CDataFieldReader::Try_ParseUnsigned(*ordinal, MAX_NEXT_ORDINAL, staged.iNextPresentationResourceOrdinal) ||
			staged.iNextPresentationResourceOrdinal == 0u)
		{
			outStatus = "Invalid presentation resource counter.";
			return false;
		}
	}

	if (const auto* rows = root.Find("presentationResources"); nullptr != rows)
	{
		// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 rows의 JSON 형식을 먼저 확인한다.
		if (!rows->Is_Array() || rows->Get_Array().size() > 4096u)
		{
			outStatus = "Invalid presentation resource list.";
			return false;
		}

		// 판단 3. staged.PresentationResources에 넣을 값은 rows->Get_Array()의 각 항목에서 가져온다.
		for (const auto& value : rows->Get_Array())
		{
			KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE row;

			if (!Parse_PresentationResource(value, row))
			{
				outStatus = "Invalid presentation resource value or property.";
				return false;
			}

			staged.PresentationResources.push_back(std::move(row));
		}
	}

	return true;
}

// 호출 위치 · CKoukuCompositionParser::Parse_Document
bool CKoukuCompositionParser::Parse_MadnessPolicy(
	const DATA_JSON_VALUE& root, KOUKU_SAYDON_COMPOSITION_DOCUMENT& staged, string& outStatus)
{
	// 판단 1. 선택 광기 정책은 maximum과 clownHoldMs를 함께 받는다. 생략하면 구조체 기본 정책을 유지한다.
	if (const DATA_JSON_VALUE* const madnessPolicy = root.Find("madnessPolicy"); nullptr != madnessPolicy)
	{
		const DATA_JSON_VALUE* const maximum = Required(*madnessPolicy, "maximum", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* const clownHoldMs = Required(*madnessPolicy, "clownHoldMs", DATA_JSON_TYPE::NUMBER);

		if (!Has_ExactProperties(*madnessPolicy, {"maximum", "clownHoldMs"}) || nullptr == maximum ||
			nullptr == clownHoldMs ||
			!CDataFieldReader::Try_ParseUnsigned(*maximum, MAX_MADNESS_MAXIMUM, staged.MadnessPolicy.iMaximum) ||
			0u == staged.MadnessPolicy.iMaximum ||
			!CDataFieldReader::Try_ParseUnsigned(*clownHoldMs, MAX_TIME_MS, staged.MadnessPolicy.iClownHoldMs))
		{
			outStatus = "KoukuSaydon composition madness policy is invalid.";
			return false;
		}
	}

	return true;
}

// 한 행의 필수 값과 종류별 배치를 원래 순서로 읽는다. Parse_Patterns가 실패 행의 원문을 보관한다.
// 호출 위치 · CKoukuCompositionParser::Parse_Patterns
bool_t CKoukuCompositionParser::Parse_Pattern(
	const DATA_JSON_VALUE& patternValue,
	PATTERN_READ_STATE& state,
	KOUKU_SAYDON_COMPOSITION_PATTERN& stagedPattern,
	string& outStatus)
{
	const bool_t validProperties = state.legacyFormat ? CDataFieldReader::Has_Properties(
															patternValue,
															{"patternId",
															 "displayName",
															 "authoringStatus",
															 "category",
															 "nextStageOrdinal",
															 "nextAnimationOrdinal",
															 "stages"},
															{"nextLogicOccurrenceOrdinal",
															 "logicOccurrences",
															 "nextSummonOccurrenceOrdinal",
															 "summonOccurrences",
															 "nextWorldOccurrenceOrdinal",
															 "worldOccurrences",
															 "nextSceneProfileOccurrenceOrdinal",
															 "sceneProfileOccurrences",
															 "nextPresentationOccurrenceOrdinal",
															 "presentationOccurrences",
															 "enterCombatOnFinish",
															 "resetBossToSpawn",
															 "resetBossYawDegrees",
															 "bossMotion",
															 "animationRootVerticalScale",
															 "animationRootHorizontalScale",
															 "gateId",
															 "targetBossPlacementId",
															 "folderId",
															 "durationMs",
															 "nextPatternOccurrenceOrdinal",
															 "patternOccurrences",
															 "loopStartPatternOccurrenceId",
															 "playChildrenSequentially",
															 "nextTimelineSelectionGroupOrdinal",
															 "timelineSelectionGroups"})
													  : CDataFieldReader::Has_Properties(
															patternValue,
															{"patternId",
															 "actorProfileId",
															 "displayName",
															 "authoringStatus",
															 "category",
															 "nextStageOrdinal",
															 "nextAnimationOrdinal",
															 "stages"},
															{"nextLogicOccurrenceOrdinal",
															 "logicOccurrences",
															 "nextSummonOccurrenceOrdinal",
															 "summonOccurrences",
															 "nextWorldOccurrenceOrdinal",
															 "worldOccurrences",
															 "nextSceneProfileOccurrenceOrdinal",
															 "sceneProfileOccurrences",
															 "nextPresentationOccurrenceOrdinal",
															 "presentationOccurrences",
															 "enterCombatOnFinish",
															 "resetBossToSpawn",
															 "resetBossYawDegrees",
															 "bossMotion",
															 "animationRootVerticalScale",
															 "animationRootHorizontalScale",
															 "gateId",
															 "targetBossPlacementId",
															 "folderId",
															 "durationMs",
															 "nextPatternOccurrenceOrdinal",
															 "patternOccurrences",
															 "loopStartPatternOccurrenceId",
															 "playChildrenSequentially",
															 "nextTimelineSelectionGroupOrdinal",
															 "timelineSelectionGroups"});

	if (!validProperties)
	{
		outStatus = "KoukuSaydon Pattern has unexpected properties.";
		return false;
	}

	const DATA_JSON_VALUE* const patternId = Required(patternValue, "patternId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* const actorProfileId = Required(patternValue, "actorProfileId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* const displayName = Required(patternValue, "displayName", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* const authoringStatus = Required(patternValue, "authoringStatus", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* const category = Required(patternValue, "category", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* const nextStageOrdinal = Required(patternValue, "nextStageOrdinal", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* const nextAnimationOrdinal =
		Required(patternValue, "nextAnimationOrdinal", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* const stages = Required(patternValue, "stages", DATA_JSON_TYPE::ARRAY);

	// 판단 1. patternId의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == patternId || (!state.legacyFormat && nullptr == actorProfileId) || nullptr == displayName ||
		nullptr == authoringStatus || nullptr == category || nullptr == nextStageOrdinal ||
		!CDataFieldReader::Try_ParseUnsigned(*nextStageOrdinal, MAX_NEXT_ORDINAL, stagedPattern.iNextStageOrdinal) ||
		0u == stagedPattern.iNextStageOrdinal || nullptr == nextAnimationOrdinal ||
		!CDataFieldReader::Try_ParseUnsigned(
			*nextAnimationOrdinal,
			MAX_NEXT_ORDINAL,
			stagedPattern.iNextAnimationOrdinal) ||
		0u == stagedPattern.iNextAnimationOrdinal || nullptr == stages ||
		stages->Get_Array().size() > MAX_STAGES_PER_PATTERN)
	{
		outStatus = "KoukuSaydon Pattern value or type is invalid.";
		return false;
	}

	stagedPattern.strPatternId = patternId->Get_String();

	if (!state.legacyFormat)
	{
		stagedPattern.strActorProfileId = actorProfileId->Get_String();
	}

	stagedPattern.strDisplayName = displayName->Get_String();
	stagedPattern.strAuthoringStatus = authoringStatus->Get_String();
	stagedPattern.strCategory = category->Get_String();
	stagedPattern.Stages.reserve(stages->Get_Array().size());

	// 판단 2. Parse_PatternActorAndGate도 stagedPattern를 사용하므로 먼저 Parse_LogicBoxes의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!Parse_StageAnimationBoxes(stages->Get_Array(), stagedPattern, state.parsedOccurrences, outStatus) ||
		!Parse_LogicBoxes(patternValue, stagedPattern, outStatus) ||
		!Parse_SummonBoxes(patternValue, stagedPattern, outStatus) ||
		!Parse_WorldBoxes(patternValue, stagedPattern, outStatus) ||
		!Parse_SceneProfileBoxes(patternValue, stagedPattern, outStatus) ||
		!Parse_BossMotionAndCompletion(patternValue, stagedPattern, outStatus) ||
		!Parse_PresentationBoxes(patternValue, stagedPattern, outStatus))
	{
		return false;
	}

	if (!Parse_PatternActorAndGate(patternValue, state.legacyFormat, state.legacyHierarchy, stagedPattern, outStatus) ||
		!Parse_PatternChildren(patternValue, stagedPattern, outStatus) ||
		!Parse_PatternSelectionGroups(patternValue, stagedPattern, outStatus))
	{
		return false;
	}

	return Validate_Pattern(stagedPattern, state, outStatus);
}

// 구형 입력은 배치의 actorㆍ관문을 추론하고 현행 입력은 명시된 관문ㆍ보스 참조를 읽는다.
// 호출 위치 · CKoukuCompositionParser::Parse_Pattern
bool_t CKoukuCompositionParser::Parse_PatternActorAndGate(
	const DATA_JSON_VALUE& patternValue,
	bool legacyFormat,
	bool legacyHierarchy,
	KOUKU_SAYDON_COMPOSITION_PATTERN& stagedPattern,
	string& outStatus)
{
	// 판단 1. 이전 형식의 actor는 애니메이션 profile에서 추론한다. 알 수 없거나 섞인 actor는 패턴 오류이며
	// 배치가 없어 추론값이 비어 있으면 기존 기본 actor를 사용한다.
	if (legacyFormat)
	{
		for (const auto& stage : stagedPattern.Stages)
		{
			for (const auto& row : stage.AnimationOccurrences)
			{
				const auto actor = CKoukuSaydonCompositionDocument::Resolve_ActorProfileId(row.strProfileId);

				if (actor.empty() ||
					(!stagedPattern.strActorProfileId.empty() && stagedPattern.strActorProfileId != actor))
				{
					outStatus = "Legacy KoukuSaydon Pattern has unknown or mixed actor profiles.";
					return false;
				}

				stagedPattern.strActorProfileId = actor;
			}
		}

		if (stagedPattern.strActorProfileId.empty())
		{
			stagedPattern.strActorProfileId = "MN_RPCZ_00";
		}
	}

	// 판단 2. 이전 계층 형식은 특정 두 패턴만 GATE2로 보정하고 나머지는 GATE1을 사용한다.
	// 현재 형식은 gateId와 targetBossPlacementId를 반드시 직접 제공해야 한다.
	if (legacyHierarchy)
	{
		stagedPattern.strGateId = (stagedPattern.strPatternId == "KOUKUSAYDON_G1_PATTERN_8" ||
								   stagedPattern.strPatternId == "KOUKUSAYDON_G1_PATTERN_9")
									  ? "GATE2"
									  : "GATE1";
		stagedPattern.strTargetBossPlacementId = CKoukuSaydonCompositionDocument::Resolve_DefaultPlacementId(
			stagedPattern.strGateId,
			stagedPattern.strActorProfileId);
	}
	else
	{
		const auto* gate = Required(patternValue, "gateId", DATA_JSON_TYPE::STRING);
		const auto* target = Required(patternValue, "targetBossPlacementId", DATA_JSON_TYPE::STRING);

		// 판단 2-1. gate의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!gate || !target)
		{
			outStatus = "Pattern Gate and target boss are required.";
			return false;
		}

		stagedPattern.strGateId = gate->Get_String();
		stagedPattern.strTargetBossPlacementId = target->Get_String();
	}

	return true;
}

// 패턴이 속한 폴더와 자식 패턴의 배치ㆍ반복 시간창을 읽는다.
// 호출 위치 · CKoukuCompositionParser::Parse_Pattern
bool_t CKoukuCompositionParser::Parse_PatternChildren(
	const DATA_JSON_VALUE& patternValue, KOUKU_SAYDON_COMPOSITION_PATTERN& stagedPattern, string& outStatus)
{
	// 판단 1. 부모 폴더·명시 길이·자식 순차/반복·배치 목록을 읽는다. 여기서는 형식과 ms 범위를 확인하고
	// 자식 패턴 존재와 부모/자식 연결 검증은 전체 패턴을 확보한 뒤 수행한다.
	if (const auto* folder = patternValue.Find("folderId"))
	{
		// 판단 1-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 folder의 JSON 형식을 먼저 확인한다.
		if (!folder->Is_String() || !Is_StableId(folder->Get_String()))
		{
			outStatus = "Pattern folderId must be a nonempty stable Parent ID.";
			return false;
		}

		stagedPattern.strFolderId = folder->Get_String();
	}

	if (const auto* value = patternValue.Find("durationMs"))
	{
		if (!CDataFieldReader::Try_ParseUnsigned(*value, MAX_TIME_MS, stagedPattern.iDurationMs))
		{
			outStatus = "Invalid Pattern durationMs.";
			return false;
		}
	}

	if (const auto* sequential = patternValue.Find("playChildrenSequentially"))
	{
		// 판단 2. 뒤에서 Get_Boolean로 같은 값을 읽으므로 여기서 sequential의 JSON 형식을 먼저 확인한다.
		if (!sequential->Is_Boolean())
		{
			outStatus = "Parent sequential playback must be boolean.";
			return false;
		}

		stagedPattern.bPlayChildrenSequentially = sequential->Get_Boolean();
	}

	if (const auto* loop = patternValue.Find("loopStartPatternOccurrenceId"))
	{
		if (!loop->Is_String() || loop->Get_String().empty())
		{
			outStatus = "Parent loop start must be a nonempty child occurrence ID.";
			return false;
		}

		stagedPattern.strLoopStartPatternOccurrenceId = loop->Get_String();
	}

	if (const auto* value = patternValue.Find("nextPatternOccurrenceOrdinal"))
	{
		if (!CDataFieldReader::Try_ParseUnsigned(
				*value,
				MAX_NEXT_ORDINAL,
				stagedPattern.iNextPatternOccurrenceOrdinal) ||
			!stagedPattern.iNextPatternOccurrenceOrdinal)
		{
			outStatus = "Invalid nextPatternOccurrenceOrdinal.";
			return false;
		}
	}

	if (const auto* rows = patternValue.Find("patternOccurrences"))
	{
		if (!rows->Is_Array() || rows->Get_Array().size() > MAX_PATTERN_OCCURRENCES)
		{
			outStatus = "Invalid Pattern occurrence collection.";
			return false;
		}

		// 판단 3. stagedPattern.PatternOccurrences에 넣을 값은 rows->Get_Array()의 각 항목에서 가져온다.
		for (const auto& value : rows->Get_Array())
		{
			KOUKU_SAYDON_COMPOSITION_PATTERN_OCCURRENCE row;
			const auto* id = Required(value, "occurrenceId", DATA_JSON_TYPE::STRING);
			const auto* child = Required(value, "patternId", DATA_JSON_TYPE::STRING);
			const auto* start = value.Find("startMs");
			const auto* duration = value.Find("durationMs");
			const auto* repeat = value.Find("repeat");

			// 판단 3-1. 뒤에서 Get_Boolean로 같은 값을 읽으므로 여기서 repeat의 JSON 형식을 먼저 확인한다.
			if (!CDataFieldReader::Has_Properties(
					value,
					{"occurrenceId", "patternId", "startMs", "durationMs"},
					{"repeat"}) ||
				!id || !child || !start || !duration ||
				!CDataFieldReader::Try_ParseUnsigned(*start, MAX_TIME_MS, row.iStartMs) ||
				!CDataFieldReader::Try_ParseUnsigned(*duration, MAX_TIME_MS, row.iDurationMs) || !row.iDurationMs ||
				(repeat && !repeat->Is_Boolean()))
			{
				outStatus = "Invalid Pattern occurrence fields.";
				return false;
			}

			row.strOccurrenceId = id->Get_String();
			row.strPatternId = child->Get_String();
			row.bRepeat = repeat && repeat->Get_Boolean();
			stagedPattern.PatternOccurrences.push_back(std::move(row));
		}
	}

	return true;
}

// 타임라인의 선택 그룹과 stable occurrence ID 목록을 저장 순서대로 읽는다.
// 호출 위치 · CKoukuCompositionParser::Parse_Pattern
bool_t CKoukuCompositionParser::Parse_PatternSelectionGroups(
	const DATA_JSON_VALUE& patternValue, KOUKU_SAYDON_COMPOSITION_PATTERN& stagedPattern, string& outStatus)
{
	// 판단 1. 그룹은 선택 메타데이터로만 읽는다. 외부 파일의 누락·중복 멤버는 아래 Shape 검증이 거절한다.
	if (const auto* ordinal = patternValue.Find("nextTimelineSelectionGroupOrdinal"))
	{
		if (!CDataFieldReader::Try_ParseUnsigned(
				*ordinal,
				MAX_NEXT_ORDINAL,
				stagedPattern.iNextTimelineSelectionGroupOrdinal) ||
			!stagedPattern.iNextTimelineSelectionGroupOrdinal)
		{
			outStatus = "Timeline selection group ordinal is invalid.";
			return false;
		}
	}

	if (const auto* groups = patternValue.Find("timelineSelectionGroups"))
	{
		// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 groups의 JSON 형식을 먼저 확인한다.
		if (!groups->Is_Array() || groups->Get_Array().size() > 4096u)
		{
			outStatus = "Timeline selection groups must be an array of at most 4096 rows.";
			return false;
		}

		// 판단 3. group.OccurrenceIds에 넣을 값은 groups->Get_Array()의 각 항목에서 가져온다.
		for (const auto& value : groups->Get_Array())
		{
			const auto* id = Required(value, "groupId", DATA_JSON_TYPE::STRING);
			const auto* members = Required(value, "occurrenceIds", DATA_JSON_TYPE::ARRAY);
			KOUKU_SAYDON_COMPOSITION_TIMELINE_SELECTION_GROUP group;

			if (!CDataFieldReader::Has_Properties(value, {"groupId", "occurrenceIds"}, {}) || !id || !members ||
				members->Get_Array().size() > MAX_DOCUMENT_OCCURRENCES)
			{
				outStatus = "Timeline selection group fields are invalid.";
				return false;
			}

			// RESULT 슬롯의 빈 문자열 정리와 달리 선택 멤버는 손상된 ID를 그대로 거절한다.
			// 판단 3-1. group.OccurrenceIds에 넣을 값은 members->Get_Array()의 각 항목에서 가져온다.
			for (const auto& member : members->Get_Array())
			{
				// 판단 3-1-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 member의 JSON 형식을 먼저 확인한다.
				if (!member.Is_String() || !Is_StableId(member.Get_String()))
				{
					outStatus = "Timeline selection member must be a nonempty stable ID.";
					return false;
				}

				group.OccurrenceIds.push_back(member.Get_String());
			}

			group.strGroupId = id->Get_String();
			stagedPattern.TimelineSelectionGroups.push_back(std::move(group));
		}
	}

	// 현재 패턴 하나와 카탈로그만 임시 문서로 묶는다. 교차 패턴 연결은 미룬 채 내부 구조를 검증하고
	// 이미 수락한 다른 패턴과의 action/배치 ID 충돌을 이어 확인한다.
	return true;
}

// 현재 행의 구조와 이미 읽은 ID 중복을 확인한다. 전체 문서의 순방향 참조는 뒤에서 검사한다.
// 호출 위치 · CKoukuCompositionParser::Parse_Pattern
bool_t CKoukuCompositionParser::Validate_Pattern(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& stagedPattern, const PATTERN_READ_STATE& state, string& outStatus)
{
	KOUKU_SAYDON_COMPOSITION_DOCUMENT candidate = state.validationHeader;
	candidate.Patterns.push_back(stagedPattern);

	// 판단 1. 이 후보에는 현재 패턴 하나만 들어 있다. 뒤에 선언된 패턴도 참조할 수 있도록 교차 연결은 전체 파싱 뒤 검사한다.
	if (!Validate_Shape(candidate, outStatus, false))
	{
		return false;
	}

	if (state.parsedPatternIds.contains(stagedPattern.strPatternId))
	{
		outStatus = "Duplicate pattern ID.";
		return false;
	}

	for (const auto& stage : stagedPattern.Stages)
	{
		if (state.parsedActionIds.contains(stage.strActionId))
		{
			outStatus = "Duplicate action ID: " + stage.strActionId;
			return false;
		}

		for (const auto& row : stage.AnimationOccurrences)
		{
			if (state.parsedOccurrenceIds.contains(row.strOccurrenceId))
			{
				outStatus = "Duplicate animation ID: " + row.strOccurrenceId;
				return false;
			}
		}
	}

	for (const auto& box : stagedPattern.LogicOccurrences)
	{
		if (state.parsedOccurrenceIds.contains(box.strOccurrenceId))
		{
			outStatus = "Duplicate Logic box ID: " + box.strOccurrenceId;
			return false;
		}
	}

	for (const auto& box : stagedPattern.SummonOccurrences)
	{
		if (state.parsedOccurrenceIds.contains(box.strOccurrenceId))
		{
			outStatus = "Duplicate Summon box ID: " + box.strOccurrenceId;
			return false;
		}
	}

	for (const auto& box : stagedPattern.WorldOccurrences)
	{
		if (state.parsedOccurrenceIds.contains(box.strOccurrenceId))
		{
			outStatus = "Duplicate World box ID: " + box.strOccurrenceId;
			return false;
		}
	}

	for (const auto& box : stagedPattern.SceneProfileOccurrences)
	{
		if (state.parsedOccurrenceIds.contains(box.strOccurrenceId))
		{
			outStatus = "Duplicate Scene Profile box ID: " + box.strOccurrenceId;
			return false;
		}
	}

	for (const auto& box : stagedPattern.PresentationOccurrences)
	{
		if (state.parsedOccurrenceIds.contains(box.strOccurrenceId))
		{
			outStatus = "Duplicate presentation box ID: " + box.strOccurrenceId;
			return false;
		}
	}

	return true;
}

// 호출 위치 · CKoukuCompositionParser::Parse_Document
bool CKoukuCompositionParser::Parse_Patterns(
	const DATA_JSON_VALUE::ARRAY& patterns,
	bool legacyFormat,
	bool legacyHierarchy,
	KOUKU_SAYDON_COMPOSITION_DOCUMENT& staged,
	string& outStatus)
{
	// 패턴을 읽기 전 카탈로그와 문서 헤더를 복사해 한 패턴 검증에 재사용한다.
	// 이미 수락한 패턴의 action/배치 ID 집합과 애니메이션 배치 총수는 문서 전체 중복·상한에 사용한다.
	staged.Patterns.reserve(patterns.size());

	const auto validationHeader = staged;
	PATTERN_READ_STATE state{validationHeader, legacyFormat, legacyHierarchy};

	for (const DATA_JSON_VALUE& patternValue : patterns)
	{
		const auto previousOccurrences = state.parsedOccurrences;
		KOUKU_SAYDON_COMPOSITION_PATTERN stagedPattern;

		// 판단 1. 패턴 내부 실패는 부분 값을 비우고 원본 JSON·진단을 가진 DRAFT 행으로 대체한다.
		// 문서 파싱 자체를 즉시 실패시키지는 않으며 이후 전체 연결 검증은 별도로 남아 있다.
		if (!Parse_Pattern(patternValue, state, stagedPattern, outStatus))
		{
			state.parsedOccurrences = previousOccurrences;
			stagedPattern = {};
			stagedPattern.strLoadError = outStatus;
			stagedPattern.strPreservedJson = Preserve_Json(patternValue);

			const auto* id = Required(patternValue, "patternId", DATA_JSON_TYPE::STRING);
			const auto* name = Required(patternValue, "displayName", DATA_JSON_TYPE::STRING);
			stagedPattern.strPatternId = nullptr != id ? id->Get_String() : "invalid";

			// 정상ㆍ격리 행 모두 아래에서 최종 ID를 등록하므로 이름 충돌도 같은 집합에서 확인한다.
			if (!Is_StableId(stagedPattern.strPatternId) || state.parsedPatternIds.contains(stagedPattern.strPatternId))
			{
				// 화면 진단용 ID만 만든다. Serialize는 보존한 JSON의 원래 ID를 사용한다.
				uint64_t hash = 14695981039346656037ull;

				for (unsigned char c : stagedPattern.strPreservedJson)
				{
					hash = (hash ^ c) * 1099511628211ull;
				}

				stagedPattern.strPatternId = "invalid." + std::to_string(hash);

				while (state.parsedPatternIds.contains(stagedPattern.strPatternId))
				{
					stagedPattern.strPatternId += ".duplicate";
				}
			}

			stagedPattern.strDisplayName =
				nullptr != name && !name->Get_String().empty() ? name->Get_String() : stagedPattern.strPatternId;

			const auto* gate = Required(patternValue, "gateId", DATA_JSON_TYPE::STRING);

			if (gate)
			{
				stagedPattern.strGateId = gate->Get_String();
			}

			const auto* folder = Required(patternValue, "folderId", DATA_JSON_TYPE::STRING);

			if (folder)
			{
				stagedPattern.strFolderId = folder->Get_String();
			}

			stagedPattern.strAuthoringStatus = "DRAFT";
			stagedPattern.strCategory = "MECHANIC";
		}

		// 정상 행 또는 격리 행의 최종 ID를 등록한 뒤 staged에 추가한다.
		// 격리 과정에서 비운 action/배치 목록은 중복 집합에 추가되지 않는다.
		state.parsedPatternIds.insert(stagedPattern.strPatternId);

		for (const auto& stage : stagedPattern.Stages)
		{
			state.parsedActionIds.insert(stage.strActionId);

			for (const auto& row : stage.AnimationOccurrences)
			{
				state.parsedOccurrenceIds.insert(row.strOccurrenceId);
			}
		}

		for (const auto& box : stagedPattern.LogicOccurrences)
		{
			state.parsedOccurrenceIds.insert(box.strOccurrenceId);
		}

		for (const auto& box : stagedPattern.SummonOccurrences)
		{
			state.parsedOccurrenceIds.insert(box.strOccurrenceId);
		}

		for (const auto& box : stagedPattern.WorldOccurrences)
		{
			state.parsedOccurrenceIds.insert(box.strOccurrenceId);
		}

		for (const auto& box : stagedPattern.SceneProfileOccurrences)
		{
			state.parsedOccurrenceIds.insert(box.strOccurrenceId);
		}

		for (const auto& box : stagedPattern.PresentationOccurrences)
		{
			state.parsedOccurrenceIds.insert(box.strOccurrenceId);
		}

		staged.Patterns.push_back(std::move(stagedPattern));
	}

	return true;
}

// 폴더/번들은 진단과 원본 JSON을 보존하고 가능한 표시 이름·관문·ID를 읽는다.
// 잘못되거나 중복된 ID만 화면용 hash ID로 바꾸며 같은 hash에는 duplicate 접미사를 붙인다.
template <class T>
void CKoukuCompositionParser::Preserve_HierarchyEntry(
	const DATA_JSON_VALUE& source,
	T& item,
	const char* key,
	const vector<T>& previous,
	string T::* field,
	const string& outStatus)
{
	string& identity = item.*field;
	item.strLoadError = outStatus.empty() ? "Invalid hierarchy entry" : outStatus;
	item.strPreservedJson = Preserve_Json(source);
	Read_HierarchyText(source, "displayName", item.strDisplayName);
	Read_HierarchyText(source, "gateId", item.strGateId);
	Read_HierarchyText(source, key, identity);

	// 판단 1. 보존 항목의 ID가 유효하고 기존 목록에 같은 항목이 없어야 원문과 함께 추가한다. 깨진 식별자나 중복 행을
	// 새 저작 항목으로 만들지 않는다.
	if (!Is_StableId(identity) || std::ranges::find(previous, identity, field) != previous.end())
	{
		uint64_t hash = 14695981039346656037ull;

		for (unsigned char c : item.strPreservedJson)
		{
			hash = (hash ^ c) * 1099511628211ull;
		}

		identity = "invalid." + std::to_string(hash);

		while (std::ranges::find(previous, identity, field) != previous.end())
		{
			identity += ".duplicate";
		}
	}

	if (item.strDisplayName.empty())
	{
		item.strDisplayName = identity;
	}
}

// Bundle은 최대 여덟 member와 각각 열여섯 Scene Profile/표현 배치를 파싱한다.
// 전체 staged의 참조·중복 검증을 통과하지 못한 행은 원본 JSON을 보존한다.
bool CKoukuCompositionParser::Parse_Bundle(
	const DATA_JSON_VALUE& value,
	KOUKU_SAYDON_COMPOSITION_DOCUMENT& staged,
	KOUKU_SAYDON_COMPOSITION_BUNDLE& bundle,
	string& outStatus)
{
	// 예외 1. 묶음의 ID·관문·폴더·표시 이름·저작 상태 및 다음 발급 번호를 읽어 소유 경로를 먼저 정한다.
	// 예외 2. 멤버·장면·연출 목록과 필요한 값이 정해진 키나 타입에 맞지 않으면 이 묶음의 판독을 끝낸다.
	if (!Has_ExactProperties(
			value,
			{"bundleId",
			 "gateId",
			 "folderId",
			 "displayName",
			 "authoringStatus",
			 "nextMemberOrdinal",
			 "nextSceneProfileOccurrenceOrdinal",
			 "nextPresentationOccurrenceOrdinal",
			 "members",
			 "sceneProfileOccurrences",
			 "presentationOccurrences"}) ||
		!Read_HierarchyText(value, "bundleId", bundle.strBundleId) ||
		!Read_HierarchyText(value, "gateId", bundle.strGateId) ||
		!Read_HierarchyText(value, "folderId", bundle.strFolderId) ||
		!Read_HierarchyText(value, "displayName", bundle.strDisplayName) ||
		!Read_HierarchyText(value, "authoringStatus", bundle.strAuthoringStatus) ||
		!Read_HierarchyOrdinal(value, "nextMemberOrdinal", bundle.iNextMemberOrdinal) ||
		!Read_HierarchyOrdinal(value, "nextSceneProfileOccurrenceOrdinal", bundle.iNextSceneProfileOccurrenceOrdinal) ||
		!Read_HierarchyOrdinal(value, "nextPresentationOccurrenceOrdinal", bundle.iNextPresentationOccurrenceOrdinal))
	{
		return false;
	}

	const auto* members = Required(value, "members", DATA_JSON_TYPE::ARRAY);
	const auto* scenes = Required(value, "sceneProfileOccurrences", DATA_JSON_TYPE::ARRAY);
	const auto* presentation = Required(value, "presentationOccurrences", DATA_JSON_TYPE::ARRAY);

	// 판단 2. members의 멤버 Get_Array에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!members || members->Get_Array().size() > 8u || !scenes || scenes->Get_Array().size() > 16u || !presentation ||
		presentation->Get_Array().size() > 16u)
	{
		return false;
	}

	// 판단 3. bundle.Members에 넣을 값은 members->Get_Array()의 각 항목에서 가져온다.
	for (const auto& row : members->Get_Array())
	{
		KOUKU_SAYDON_COMPOSITION_BUNDLE_MEMBER member;
		const auto* offset = row.Find("startOffsetMs");

		if (!Has_ExactProperties(row, {"memberId", "patternId", "startOffsetMs"}) ||
			!Read_HierarchyText(row, "memberId", member.strMemberId) ||
			!Read_HierarchyText(row, "patternId", member.strPatternId) || !offset ||
			!CDataFieldReader::Try_ParseUnsigned(*offset, MAX_TIME_MS, member.iStartOffsetMs))
		{
			return false;
		}

		bundle.Members.push_back(std::move(member));
	}

	for (const auto& row : scenes->Get_Array())
	{
		KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_OCCURRENCE scene;

		if (!Has_ExactProperties(row, {"occurrenceId", "sceneProfileId", "startMs", "durationMs", "blendMs"}) ||
			!Read_HierarchyText(row, "occurrenceId", scene.strOccurrenceId) ||
			!Read_HierarchyText(row, "sceneProfileId", scene.strSceneProfileId))
		{
			return false;
		}

		for (const auto& [name, destination] :
			 {pair<const char*, uint32_t*>{"startMs", &scene.iStartMs},
			  {"durationMs", &scene.iDurationMs},
			  {"blendMs", &scene.iBlendMs}})
		{
			const auto* field = row.Find(name);

			if (!field || !CDataFieldReader::Try_ParseUnsigned(*field, MAX_TIME_MS, *destination))
			{
				return false;
			}
		}

		bundle.SceneProfileOccurrences.push_back(std::move(scene));
	}

	for (const auto& row : presentation->Get_Array())
	{
		KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE occurrence;

		if (!Parse_PresentationBox(row, occurrence))
		{
			return false;
		}

		bundle.PresentationOccurrences.push_back(std::move(occurrence));
	}

	return Validate_Bundle(staged, bundle, outStatus) &&
		   std::ranges::find(staged.Bundles, bundle.strBundleId, &KOUKU_SAYDON_COMPOSITION_BUNDLE::strBundleId) ==
			   staged.Bundles.end();
}

// 호출 위치 · CKoukuCompositionParser::Parse_Document
bool CKoukuCompositionParser::Parse_Hierarchy(
	const DATA_JSON_VALUE& root,
	const DATA_JSON_VALUE::ARRAY& patterns,
	bool legacyHierarchy,
	KOUKU_SAYDON_COMPOSITION_DOCUMENT& staged,
	string& outStatus)
{

	// 현재 계층 형식은 folders와 bundles 배열이 필수이고 각각 4096개로 제한한다.
	// 배열 형식 오류는 문서 실패지만 개별 행 오류는 아래에서 격리한다.
	const auto* folders = root.Find("folders");
	const auto* bundles = root.Find("bundles");

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 folders의 JSON 형식을 먼저 확인한다.
	if ((!legacyHierarchy && (!folders || !bundles)) ||
		(folders && (!folders->Is_Array() || folders->Get_Array().size() > 4096u)) ||
		(bundles && (!bundles->Is_Array() || bundles->Get_Array().size() > 4096u)))
	{
		outStatus = "Invalid folder/bundle collections.";
		return false;
	}

	if (folders)
	{
		// 판단 2. staged.Folders에 넣을 값은 folders->Get_Array()의 각 항목에서 가져온다.
		for (const auto& value : folders->Get_Array())
		{
			KOUKU_SAYDON_COMPOSITION_FOLDER folder;
			outStatus.clear();

			// 예외 1. 폴더는 안정 ID·관문·표시 이름을 가져야 하며 선택 부모 타임라인도 형식에 맞아야 한다.
			// 예외 2. 폴더 검증 실패나 중복 ID면 현재 행을 정상 폴더로 확정하지 않고 Preserve_HierarchyEntry에
			// 넘겨 원문 보존을 시도한다.
			if (!CDataFieldReader::Has_Properties(
					value,
					{"folderId", "gateId", "displayName"},
					{"timelinePatternId"}) ||
				(value.Find("timelinePatternId") &&
				 !Read_HierarchyText(value, "timelinePatternId", folder.strTimelinePatternId)) ||
				!Read_HierarchyText(value, "folderId", folder.strFolderId) ||
				!Read_HierarchyText(value, "gateId", folder.strGateId) ||
				!Read_HierarchyText(value, "displayName", folder.strDisplayName) ||
				!Validate_Folder(staged, folder, outStatus) ||
				std::ranges::find(staged.Folders, folder.strFolderId, &KOUKU_SAYDON_COMPOSITION_FOLDER::strFolderId) !=
					staged.Folders.end())
			{
				Preserve_HierarchyEntry(
					value,
					folder,
					"folderId",
					staged.Folders,
					&KOUKU_SAYDON_COMPOSITION_FOLDER::strFolderId,
					outStatus);
			}

			staged.Folders.push_back(std::move(folder));
		}
	}

	// 판단 3. 폴더는 패턴 뒤에 읽는다. 전체 폴더 목록을 확보한 뒤 잘못된 부모 참조를 오류 행으로 격리한다.
	for (size_t index = 0; index < staged.Patterns.size(); ++index)
	{
		auto& pattern = staged.Patterns[index];

		if (Validate_PatternFolder(staged, pattern, outStatus))
		{
			continue;
		}

		pattern.strLoadError = outStatus;
		pattern.strPreservedJson = Preserve_Json(patterns[index]);
		pattern.strAuthoringStatus = "DRAFT";
	}

	// 판단 4. 전체 패턴이 모인 뒤 소환 대상과 자식 연결을 차례로 검사한다.
	// 연결 실패도 해당 패턴의 원본 JSON과 진단을 보존해 DRAFT로 표시한다.
	for (size_t index = 0; index < staged.Patterns.size(); ++index)
	{
		auto& pattern = staged.Patterns[index];

		if (!pattern.strLoadError.empty())
		{
			continue;
		}

		bool valid = true;

		for (const auto& box : pattern.SummonOccurrences)
		{
			for (const auto& spawn : box.PatternSpawns)
			{
				// 판단 4-1. Validate_PatternChildren도 pattern를 사용하므로 먼저 Validate_SummonPatternTarget의 결과를 확인한다. 여기서
				// 반복 또는 분기 처리를 마친다.
				if (!CKoukuSaydonCompositionDocument::Validate_SummonPatternTarget(
						staged,
						pattern,
						spawn.strPatternId,
						outStatus))
				{
					valid = false;
					break;
				}
			}
		}

		if (valid)
		{
			continue;
		}

		pattern.strLoadError = outStatus;
		pattern.strPreservedJson = Preserve_Json(patterns[index]);
		pattern.strAuthoringStatus = "DRAFT";
	}

	for (size_t index = 0; index < staged.Patterns.size(); ++index)
	{
		auto& pattern = staged.Patterns[index];

		if (Validate_PatternChildren(staged, pattern, outStatus))
		{
			continue;
		}

		pattern.strLoadError = outStatus;
		pattern.strPreservedJson = Preserve_Json(patterns[index]);
		pattern.strAuthoringStatus = "DRAFT";
	}

	// 판단 5. Bundle은 최대 여덟 member와 각각 열여섯 Scene Profile/표현 배치를 파싱한다.
	// 전체 staged의 참조·중복 검증을 통과하지 못한 행은 원본 JSON을 보존한다.
	if (bundles)
	{
		// 판단 5-1. staged.Bundles에 넣을 값은 bundles->Get_Array()의 각 항목에서 가져온다.
		for (const auto& value : bundles->Get_Array())
		{
			KOUKU_SAYDON_COMPOSITION_BUNDLE bundle;
			outStatus.clear();

			if (!Parse_Bundle(value, staged, bundle, outStatus))
			{
				Preserve_HierarchyEntry(
					value,
					bundle,
					"bundleId",
					staged.Bundles,
					&KOUKU_SAYDON_COMPOSITION_BUNDLE::strBundleId,
					outStatus);
				bundle.strAuthoringStatus = "DRAFT";
			}

			staged.Bundles.push_back(std::move(bundle));
		}
	}

	return true;
}

// 호출 위치 · CKoukuCompositionParser::Parse_Document
bool CKoukuCompositionParser::Parse_PatternFlows(
	const DATA_JSON_VALUE& root, KOUKU_SAYDON_COMPOSITION_DOCUMENT& staged, string& outStatus)
{
	// 판단 1. Flow는 최대 네 관문 흐름과 각 256개 entry·64개 그룹을 읽는다.
	// 이 순회의 오류는 패턴/계층 행처럼 격리하지 않고 문서 전체 실패로 반환한다.
	if (const auto* flows = root.Find("patternFlows"))
	{
		// 판단 1-1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 flows의 JSON 형식을 먼저 확인한다.
		if (!flows->Is_Array() || flows->Get_Array().size() > 4u)
		{
			outStatus = "Pattern Flows must be a bounded array.";
			return false;
		}

		// 판단 1-2. flows->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
		for (const auto& value : flows->Get_Array())
		{
			KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW flow;
			const auto* entries = Required(value, "entries", DATA_JSON_TYPE::ARRAY);

			if (!CDataFieldReader::Has_Properties(
					value,
					{"flowId", "gateId", "displayName", "entries"},
					{"loopStartEntryId",
					 "entryGroups",
					 "bingoSpecialPatternId",
					 "introSequenceId",
					 "clearSequenceId"}) ||
				!Read_HierarchyText(value, "flowId", flow.strFlowId) ||
				!Read_HierarchyText(value, "gateId", flow.strGateId) ||
				!Read_HierarchyText(value, "displayName", flow.strDisplayName) || !entries ||
				entries->Get_Array().size() > 256u)
			{
				outStatus = "Pattern Flow properties are invalid.";
				return false;
			}

			// 판단 1-2-1. Read_HierarchyText도 value를 사용하므로 먼저 Read_HierarchyText의 결과를 확인한다. 이 경우에는 false를 반환한다.
			if (value.Find("loopStartEntryId") &&
				!Read_HierarchyText(value, "loopStartEntryId", flow.strLoopStartEntryId))
			{
				outStatus = "Pattern Flow loop start must be a string.";
				return false;
			}

			if ((value.Find("introSequenceId") &&
				 (!Read_HierarchyText(value, "introSequenceId", flow.strIntroSequenceId) ||
				  flow.strIntroSequenceId.empty())) ||
				(value.Find("clearSequenceId") &&
				 (!Read_HierarchyText(value, "clearSequenceId", flow.strClearSequenceId) ||
				  flow.strClearSequenceId.empty())))
			{
				outStatus = "Gate sequence references must be nonempty IDs.";
				return false;
			}

			if (value.Find("bingoSpecialPatternId") &&
				!Read_HierarchyText(value, "bingoSpecialPatternId", flow.strBingoSpecialPatternId))
			{
				outStatus = "Bingo special Pattern must be a string.";
				return false;
			}

			// 판단 1-2-2. flow.Entries에 넣을 값은 entries->Get_Array()의 각 항목에서 가져온다.
			for (const auto& row : entries->Get_Array())
			{
				KOUKU_SAYDON_COMPOSITION_FLOW_ENTRY entry;
				const auto* wait = row.Find("waitAfterMs");

				if (!Has_ExactProperties(row, {"entryId", "kind", "targetId", "waitAfterMs"}) ||
					!Read_HierarchyText(row, "entryId", entry.strEntryId) ||
					!Read_HierarchyText(row, "kind", entry.strKind) ||
					!Read_HierarchyText(row, "targetId", entry.strTargetId) || !wait ||
					!CDataFieldReader::Try_ParseUnsigned(*wait, MAX_TIME_MS, entry.iWaitAfterMs))
				{
					outStatus = "Pattern Flow entry properties are invalid.";
					return false;
				}

				flow.Entries.push_back(std::move(entry));
			}

			if (const auto* groups = value.Find("entryGroups"))
			{
				// 판단 1-2-3. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 groups의 JSON 형식을 먼저 확인한다.
				if (!groups->Is_Array() || groups->Get_Array().size() > 64u)
				{
					outStatus = "Pattern Flow groups must be a bounded array.";
					return false;
				}

				for (const auto& row : groups->Get_Array())
				{
					KOUKU_SAYDON_COMPOSITION_FLOW_GROUP group;

					if (!CDataFieldReader::Has_Properties(
							row,
							{"groupId", "displayName", "startEntryId", "endEntryId"},
							{"repeatUntilHealthBars", "transitionAt"}) ||
						!Read_HierarchyText(row, "groupId", group.strGroupId) ||
						!Read_HierarchyText(row, "displayName", group.strDisplayName) ||
						!Read_HierarchyText(row, "startEntryId", group.strStartEntryId) ||
						!Read_HierarchyText(row, "endEntryId", group.strEndEntryId))
					{
						outStatus = "Pattern Flow group properties are invalid.";
						return false;
					}

					// 판단 1-2-4. 체력 반복 조건에는 종료 경계를 함께 요구한다. PATTERN_END와 GROUP_END만 허용하며
					// 체력 조건 없이 transitionAt만 제공하면 거절한다.
					if (const auto* threshold = row.Find("repeatUntilHealthBars"))
					{
						uint32_t bars = 0u;
						string transition;

						if (!CDataFieldReader::Try_ParseUnsigned(*threshold, 1000u, bars) ||
							!Read_HierarchyText(row, "transitionAt", transition) ||
							(transition != "PATTERN_END" && transition != "GROUP_END"))
						{
							outStatus = "HP repeat requires a bounded threshold and explicit completion boundary.";
							return false;
						}

						group.RepeatUntilHealthBars = bars;
						group.bTransitionAtGroupEnd = transition == "GROUP_END";
					}
					else if (row.Find("transitionAt"))
					{
						outStatus = "A completion boundary requires an HP repeat condition.";
						return false;
					}

					flow.EntryGroups.push_back(std::move(group));
				}
			}

			staged.PatternFlows.push_back(std::move(flow));
		}
	}

	return true;
}

// 선택 연출 필드의 생략은 구조체 기본값을 유지한다. 존재하는 값만 타입과 범위를 검사한다.
// 대표 호출 위치 · CKoukuCompositionParser::Parse_WorldResources
bool_t CKoukuCompositionParser::Read_PresentationText(
	const DATA_JSON_VALUE& object, const char* key, string& value, const bool_t required)
{
	const auto* field = object.Find(key);

	// 판단 1. field의 멤버 Is_String에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == field)
	{
		return !required;
	}

	// 판단 2. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 field의 JSON 형식을 먼저 확인한다.
	if (!field->Is_String())
	{
		return false;
	}

	value = field->Get_String();

	return true;
}

// 대표 호출 위치 · CKoukuCompositionParser::Read_PresentationTiming
// 연출 구간 시간 필드를 검사해 문서가 허용한 시간 단위의 값으로 읽는다.
bool_t CKoukuCompositionParser::Read_PresentationTime(const DATA_JSON_VALUE& object, const char* key, uint32_t& value)
{
	const auto* field = object.Find(key);

	return nullptr == field || CDataFieldReader::Try_ParseUnsigned(*field, MAX_TIME_MS, value);
}

// 호출 위치 · CKoukuCompositionParser::Read_PresentationLinks
// 연출 정의의 인덱스가 유효한 범위의 정수인지 확인해 읽는다.
bool_t CKoukuCompositionParser::Read_PresentationIndex(
	const DATA_JSON_VALUE& object, const char* key, uint32_t& value, const uint32_t maximum)
{
	const auto* field = object.Find(key);

	return nullptr == field || CDataFieldReader::Try_ParseUnsigned(*field, maximum, value);
}

// 대표 호출 위치 · CKoukuCompositionParser::Parse_PresentationBox
// 연출 JSON의 수치 필드를 읽고 형식·수치 조건을 검증한다.
bool_t CKoukuCompositionParser::Read_PresentationNumber(
	const DATA_JSON_VALUE& object, const char* key, double& value, const double minimum, const double maximum)
{
	const auto* field = object.Find(key);

	return nullptr == field || Try_ParseFinite(*field, minimum, maximum, value);
}

// 벡터는 XYZ 순서로 읽는다. 뒤 좌표에서 실패하면 앞 좌표는 남을 수 있으므로 임시 행에만 적용한다.
// 대표 호출 위치 · CKoukuCompositionParser::Parse_WorldBoxes
bool_t CKoukuCompositionParser::Read_PresentationVector(
	const DATA_JSON_VALUE& object,
	const char* key,
	array<double, 3u>& value,
	const double minimum,
	const double maximum)
{
	const auto* field = object.Find(key);

	// 판단 1. field의 멤버 Is_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == field)
	{
		return true;
	}

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 field의 JSON 형식을 먼저 확인한다.
	if (!field->Is_Array() || field->Get_Array().size() != 3u)
	{
		return false;
	}

	for (size_t i = 0u; i < 3u; ++i)
	{
		if (!Try_ParseFinite(field->Get_Array()[i], minimum, maximum, value[i]))
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · CKoukuCompositionParser::Parse_PresentationResources
bool_t CKoukuCompositionParser::Parse_PresentationResource(
	const DATA_JSON_VALUE& value, KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& row)
{
	// 판단 1. Parse_Text가 공유 연출 정의를 임시 행에 채운다. 파일 접근이나 실제 GPU 리소스 생성은 하지
	// 않는다.
	if (!CDataFieldReader::Has_Properties(
			value,
			{"resourceId", "displayName", "kind", "assetId"},
			{"resourceKind",
			 "elementId",
			 "durationMs",
			 "shape",
			 "halfExtents",
			 "radiusM",
			 "innerRadiusM",
			 "halfAngleDegrees",
			 "colliderKind",
			 "defaultAnchorKind",
			 "soundEvent",
			 "subtitleText",
			 "subtitlePosition"}))
	{
		return false;
	}

	string kind;

	// 예외 1. 자원 종류에 맞는 ID·표시 이름과 자산·사운드·자막·기하 필드만 읽는다. 임의의 추가 키나 해석할 수 없는
	// 종류는 허용하지 않는다.
	// 예외 2. 콜라이더 치수·시간·앵커 등 해당하는 값이 형식에 맞지 않으면 이 자원의 판독은 실패한다.
	if (!Read_PresentationText(value, "resourceId", row.strResourceId, true) ||
		!Read_PresentationText(value, "displayName", row.strDisplayName, true) ||
		!Read_PresentationText(value, "kind", kind, true) ||
		!Read_PresentationText(value, "assetId", row.strAssetId, true) ||
		!Read_PresentationText(value, "soundEvent", row.strSoundEvent) ||
		!Read_PresentationText(value, "subtitleText", row.strSubtitleText) ||
		!Read_PresentationText(value, "subtitlePosition", row.strSubtitlePosition) ||
		!Read_PresentationText(value, "resourceKind", row.strResourceKind) ||
		!Read_PresentationText(value, "elementId", row.strElementId) ||
		!Read_PresentationText(value, "defaultAnchorKind", row.strDefaultAnchorKind) ||
		!Read_PresentationText(value, "shape", row.Collider.strShape) ||
		!Read_PresentationText(value, "colliderKind", row.Collider.strColliderKind) ||
		!Read_PresentationTime(value, "durationMs", row.iDurationMs) ||
		!Read_PresentationVector(value, "halfExtents", row.Collider.HalfExtents, 0.001, 10000.0) ||
		!Read_PresentationNumber(value, "radiusM", row.Collider.fRadiusM, 0.001, 10000.0) ||
		!Read_PresentationNumber(value, "innerRadiusM", row.Collider.fInnerRadiusM, 0.0, 10000.0) ||
		!Read_PresentationNumber(
			value,
			"halfAngleDegrees",
			row.Collider.fHalfAngleDegrees,
			row.Collider.strShape == "REVERSE_SECTOR" ? 0.0 : 0.001,
			180.0))
	{
		return false;
	}

	for (const auto candidate :
		 {KOUKU_SAYDON_PRESENTATION_KIND::EFFECT,
		  KOUKU_SAYDON_PRESENTATION_KIND::SOUND,
		  KOUKU_SAYDON_PRESENTATION_KIND::CAMERA,
		  KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER,
		  KOUKU_SAYDON_PRESENTATION_KIND::LIGHT,
		  KOUKU_SAYDON_PRESENTATION_KIND::SUBTITLE})
	{
		if (kind == Presentation_KindName(candidate))
		{
			row.eKind = candidate;
			return true;
		}
	}

	return false;
}

// 두 종류의 저장 위치(패턴, 번들)에서 같은 연출 박스를 읽는다. 누락된 선택 플래그는 구조체 기본값을 유지한다.
// 대표 호출 위치 · CKoukuCompositionParser::Parse_PresentationBox
bool_t CKoukuCompositionParser::Read_OptionalPresentationFlag(
	const DATA_JSON_VALUE& value, const char* key, bool_t& flag)
{
	const DATA_JSON_VALUE* field = value.Find(key);

	// 판단 1. field의 멤버 Is_Boolean에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (field == nullptr)
	{
		return true;
	}

	// 판단 2. 뒤에서 Get_Boolean로 같은 값을 읽으므로 여기서 field의 JSON 형식을 먼저 확인한다.
	if (!field->Is_Boolean())
	{
		return false;
	}

	flag = field->Get_Boolean();

	return true;
}

// 시간 키를 생략하거나 빈 배열을 쓰면 원본 이펙트 시계를 사용한다. 한 점만으로는 구간을 만들 수 없다.
// 호출 위치 · CKoukuCompositionParser::Read_PresentationTiming
bool_t CKoukuCompositionParser::Read_EffectSourceTimeKeys(
	const DATA_JSON_VALUE& value, KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& row)
{
	const DATA_JSON_VALUE* keys = value.Find("effectSourceTimeKeys");

	// 판단 1. keys의 멤버 Is_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (keys == nullptr)
	{
		return true;
	}

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 keys의 JSON 형식을 먼저 확인한다.
	if (!keys->Is_Array() || keys->Get_Array().size() == 1u || keys->Get_Array().size() > 4096u)
	{
		return false;
	}

	// 판단 3. row.Effect.EffectSourceTimeKeys에 넣을 값은 keys->Get_Array()의 각 항목에서 가져온다.
	for (const DATA_JSON_VALUE& key : keys->Get_Array())
	{
		array<double, 2u> sample{};

		if (!Has_ExactProperties(key, {"timeMs", "sourceMs"}) ||
			!Read_PresentationNumber(key, "timeMs", sample[0], 0., MAX_TIME_MS) ||
			!Read_PresentationNumber(key, "sourceMs", sample[1], 0., MAX_TIME_MS))
		{
			return false;
		}

		row.Effect.EffectSourceTimeKeys.push_back(sample);
	}

	return true;
}

// 공유 리소스와 개별 배치의 ID, 본·월드 부착과 판정 연결을 읽는다. 참조 대상의 존재는 문서 전체가 준비된 뒤 검사한다.
// 호출 위치 · CKoukuCompositionParser::Parse_PresentationBox
bool_t CKoukuCompositionParser::Read_PresentationLinks(
	const DATA_JSON_VALUE& value, KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& row)
{
	return Read_PresentationText(value, "occurrenceId", row.strOccurrenceId, true) &&
		   Read_PresentationText(value, "resourceId", row.strResourceId, true) &&
		   Read_PresentationText(value, "selectionGroupId", row.strSelectionGroupId) &&
		   Read_PresentationText(value, "bone", row.Anchor.strBone) &&
		   Read_PresentationText(value, "boneTarget", row.Anchor.strBoneTarget) &&
		   Read_PresentationText(value, "boneRotation", row.Anchor.strBoneRotation) &&
		   Read_PresentationText(value, "colliderMotion", row.ColliderMotion.strColliderMotion) &&
		   Read_PresentationText(
			   value,
			   "anchorPresentationOccurrenceId",
			   row.Anchor.strAnchorPresentationOccurrenceId) &&
		   Read_PresentationText(value, "regionId", row.Card.strRegionId) &&
		   Read_PresentationText(value, "cardSymbol", row.Card.strCardSymbol) &&
		   Read_PresentationText(value, "cardColor", row.Card.strCardColor) &&
		   Read_PresentationText(value, "anchorKind", row.Anchor.strAnchorKind) &&
		   Read_PresentationText(value, "worldId", row.Anchor.strWorldId) &&
		   Read_PresentationText(value, "logicOccurrenceId", row.Anchor.strLogicOccurrenceId) &&
		   Read_PresentationText(value, "worldOccurrenceId", row.Anchor.strWorldOccurrenceId) &&
		   Read_PresentationText(value, "worldEffectTrackId", row.Anchor.strWorldEffectTrackId) &&
		   Read_PresentationIndex(value, "worldEmissionIndex", row.Anchor.iWorldEmissionIndex, 127u);
}

// 패턴 시계(start/duration)와 원본 미디어 시계(source start)를 분리해 저장한다. 각 값의 단위는 ms다.
// 호출 위치 · CKoukuCompositionParser::Parse_PresentationBox
bool_t CKoukuCompositionParser::Read_PresentationTiming(
	const DATA_JSON_VALUE& value, KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& row)
{
	return Read_PresentationTime(value, "startMs", row.iStartMs) &&
		   Read_PresentationTime(value, "durationMs", row.iDurationMs) &&
		   Read_PresentationTime(value, "fadeInMs", row.Effect.iFadeInMs) &&
		   Read_PresentationTime(value, "fadeOutMs", row.Effect.iFadeOutMs) &&
		   Read_PresentationTime(value, "soundSourceStartMs", row.Sound.iSoundSourceStartMs) &&
		   Read_PresentationTime(value, "effectSourceStartMs", row.Effect.iEffectSourceStartMs) &&
		   Read_OptionalPresentationFlag(value, "fitEffectToDuration", row.Effect.bFitEffectToDuration) &&
		   Read_OptionalPresentationFlag(value, "loopEffectToDuration", row.Effect.bLoopEffectToDuration) &&
		   Read_EffectSourceTimeKeys(value, row);
}

// 호출 위치 · CKoukuCompositionParser::Parse_PresentationBox
// value의 "colliderEndPositionOffset", "colliderEndScale" 필드를 읽는다.
bool_t CKoukuCompositionParser::Read_PresentationPlacement(
	const DATA_JSON_VALUE& value, KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& row)
{
	if (row.ColliderMotion.strColliderMotion == "LINEAR" &&
		(value.Find("colliderEndPositionOffset") == nullptr || value.Find("colliderEndScale") == nullptr))
	{
		return false;
	}

	return Read_PresentationVector(value, "positionOffset", row.Transform.PositionOffset, -100000.0, 100000.0) &&
		   Read_PresentationVector(value, "rotationDegrees", row.Transform.RotationDegrees, -36000.0, 36000.0) &&
		   Read_PresentationVector(value, "scale", row.Transform.Scale, 0.001, 10000.0) &&
		   Read_PresentationVector(
			   value,
			   "colliderEndPositionOffset",
			   row.ColliderMotion.ColliderEndPositionOffset,
			   -100000.0,
			   100000.0) &&
		   Read_PresentationVector(value, "colliderEndScale", row.ColliderMotion.ColliderEndScale, 0.001, 10000.0) &&
		   Read_OptionalPresentationFlag(value, "followBoss", row.Anchor.bFollowBoss);
}

// 호출자가 만든 임시 행에만 쓴다. 어느 그룹이든 실패하면 해당 행은 시퀀서의 배치 목록에 추가되지 않는다.
// 호출 위치 · CKoukuCompositionParser::Parse_PresentationBoxes
bool_t CKoukuCompositionParser::Parse_PresentationBox(
	const DATA_JSON_VALUE& value, KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& row)
{
	// 예외 1. 배치 ID·자원 ID와 시작·길이, 변환·페이드·음량·이펙트 원본 시각을 지원 형식으로 읽어야 한다.
	// 예외 2. 본·월드·다른 발생과 카드·선택 그룹 등 부가 필드가 존재하면 그 타입도 확인한다. 누락된 필수값이나 첫 잘못된
	// 값에서 연출 박스 읽기를 중단한다.
	if (!CDataFieldReader::Has_Properties(
			value,
			{"occurrenceId", "resourceId", "startMs", "durationMs"},
			{"positionOffset",
			 "rotationDegrees",
			 "scale",
			 "fadeInMs",
			 "fadeOutMs",
			 "dissolveStart",
			 "dissolveEnd",
			 "volume",
			 "soundSourceStartMs",
			 "effectSourceStartMs",
			 "effectSourceTimeKeys",
			 "followBoss",
			 "bone",
			 "boneTarget",
			 "regionId",
			 "cardSymbol",
			 "cardColor",
			 "anchorKind",
			 "worldId",
			 "logicOccurrenceId",
			 "debugRender",
			 "worldOccurrenceId",
			 "brightnessMultiplier",
			 "worldEmissionIndex",
			 "worldEffectTrackId",
			 "selectionGroupId",
			 "fitEffectToDuration",
			 "loopEffectToDuration",
			 "boneRotation",
			 "colliderMotion",
			 "colliderEndPositionOffset",
			 "colliderEndScale",
			 "anchorPresentationOccurrenceId"}))
	{
		return false;
	}

	return Read_PresentationLinks(value, row) && Read_PresentationTiming(value, row) &&
		   Read_PresentationPlacement(value, row) &&
		   Read_OptionalPresentationFlag(value, "debugRender", row.bDebugRender) &&
		   Read_PresentationNumber(value, "dissolveStart", row.Effect.fDissolveStart, 0.0, 1.0) &&
		   Read_PresentationNumber(value, "dissolveEnd", row.Effect.fDissolveEnd, 0.0, 1.0) &&
		   Read_PresentationNumber(value, "volume", row.Sound.fVolume, 0.0, 1.0) &&
		   Read_PresentationNumber(value, "brightnessMultiplier", row.Effect.fBrightnessMultiplier, 0.0, 16.0);
}

// 각 stage는 양수 ms 길이와 재선택 옵션을 읽고 애니메이션 배치 수를 문서 상한에 합산한다.
// 이 내부 파싱이 실패하면 아래 격리 처리에서 총수를 이전 값으로 되돌린다.
// 호출 위치 · CKoukuCompositionParser::Parse_Pattern
bool_t CKoukuCompositionParser::Parse_StageAnimationBoxes(
	const DATA_JSON_VALUE::ARRAY& stages,
	KOUKU_SAYDON_COMPOSITION_PATTERN& stagedPattern,
	size_t& parsedOccurrences,
	string& outStatus)
{
	for (const DATA_JSON_VALUE& stageValue : stages)
	{
		if (!CDataFieldReader::Has_Properties(
				stageValue,
				{"stageId", "actionId", "stageKind", "durationMs", "animationOccurrences"},
				{"retargetOnEnter", "retargetTarget"}))
		{
			outStatus = "KoukuSaydon Stage has unexpected properties.";
			return false;
		}

		const DATA_JSON_VALUE* const stageId = Required(stageValue, "stageId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* const actionId = Required(stageValue, "actionId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* const stageKind = Required(stageValue, "stageKind", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* const durationMs = Required(stageValue, "durationMs", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* const occurrences = Required(stageValue, "animationOccurrences", DATA_JSON_TYPE::ARRAY);
		KOUKU_SAYDON_COMPOSITION_STAGE stagedStage;

		// 판단 1. stageId의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == stageId || nullptr == actionId || nullptr == stageKind || nullptr == durationMs ||
			!CDataFieldReader::Try_ParseUnsigned(*durationMs, MAX_TIME_MS, stagedStage.iDurationMs) ||
			0u == stagedStage.iDurationMs || nullptr == occurrences ||
			occurrences->Get_Array().size() > MAX_OCCURRENCES_PER_STAGE ||
			occurrences->Get_Array().size() > MAX_DOCUMENT_OCCURRENCES - parsedOccurrences)
		{
			outStatus = "KoukuSaydon Stage value or type is invalid.";
			return false;
		}

		stagedStage.strStageId = stageId->Get_String();
		stagedStage.strActionId = actionId->Get_String();
		stagedStage.strStageKind = stageKind->Get_String();

		if (const DATA_JSON_VALUE* retarget = stageValue.Find("retargetOnEnter"))
		{
			// 판단 2. 뒤에서 Get_Boolean로 같은 값을 읽으므로 여기서 retarget의 JSON 형식을 먼저 확인한다.
			if (!retarget->Is_Boolean())
			{
				outStatus = "KoukuSaydon Stage retargetOnEnter must be boolean.";
				return false;
			}

			stagedStage.bRetargetOnEnter = retarget->Get_Boolean();
		}

		if (const auto* target = stageValue.Find("retargetTarget"))
		{
			if (!stagedStage.bRetargetOnEnter || !target->Is_String() ||
				(target->Get_String() != "RANDOM_ALIVE" && target->Get_String() != "NEAREST_ALIVE"))
			{
				outStatus =
					"KoukuSaydon Stage retargetTarget requires retargetOnEnter and RANDOM_ALIVE or NEAREST_ALIVE.";
				return false;
			}

			stagedStage.RetargetTarget = target->Get_String();
		}

		parsedOccurrences += occurrences->Get_Array().size();
		stagedStage.AnimationOccurrences.reserve(occurrences->Get_Array().size());

		// 판단 3. 애니메이션 배치는 원본 profile/action/stage/slot/revision과 런타임 clip을 값으로 보관한다.
		// 원본 시각·단계 offset·재생 길이/속도·blend의 숫자를 읽고 실제 참조 대조는 별도 검증에 맡긴다.
		for (const DATA_JSON_VALUE& occurrenceValue : occurrences->Get_Array())
		{
			if (!CDataFieldReader::Has_Properties(
					occurrenceValue,
					{"occurrenceId",
					 "profileId",
					 "sourceActionId",
					 "sourceStageId",
					 "sourceSlotId",
					 "referenceRevision",
					 "runtimeClip",
					 "startOffsetMs",
					 "sourceStartMs",
					 "playMs",
					 "playRate",
					 "endPolicy"},
					{"blendInMs", "sourceEndMs"}))
			{
				outStatus = "KoukuSaydon animation occurrence has unexpected properties.";
				return false;
			}

			const DATA_JSON_VALUE* const occurrenceId =
				Required(occurrenceValue, "occurrenceId", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* const profileId = Required(occurrenceValue, "profileId", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* const sourceActionId =
				Required(occurrenceValue, "sourceActionId", DATA_JSON_TYPE::NUMBER);
			const DATA_JSON_VALUE* const sourceStageId =
				Required(occurrenceValue, "sourceStageId", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* const sourceSlotId =
				Required(occurrenceValue, "sourceSlotId", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* const referenceRevision =
				Required(occurrenceValue, "referenceRevision", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* const runtimeClip = Required(occurrenceValue, "runtimeClip", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* const startOffsetMs =
				Required(occurrenceValue, "startOffsetMs", DATA_JSON_TYPE::NUMBER);
			const DATA_JSON_VALUE* const sourceStartMs =
				Required(occurrenceValue, "sourceStartMs", DATA_JSON_TYPE::NUMBER);
			const DATA_JSON_VALUE* const playMs = Required(occurrenceValue, "playMs", DATA_JSON_TYPE::NUMBER);
			const DATA_JSON_VALUE* const playRate = Required(occurrenceValue, "playRate", DATA_JSON_TYPE::NUMBER);
			const DATA_JSON_VALUE* const endPolicy = Required(occurrenceValue, "endPolicy", DATA_JSON_TYPE::STRING);
			const auto* blendInMs = occurrenceValue.Find("blendInMs");
			const auto* sourceEndMs = occurrenceValue.Find("sourceEndMs");
			KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE stagedOccurrence;

			// 예외 1. 애니메이션 발생·배우·단계·슬롯과 원본 행동의 값부터 읽는다. 잘못된 참조 값을 가진 행은 이후 재생 입력으로 쓸
			// 수 없다.
			// 예외 2. 원본 구간·오프셋·재생 길이·속도·블렌드·종료 정책 중 파싱하지 못한 값이 있으면 발생 후보를 거절한다.
			if (nullptr == occurrenceId || nullptr == profileId || nullptr == sourceActionId ||
				!CDataFieldReader::Try_ParseUnsigned(
					*sourceActionId,
					(numeric_limits<uint32_t>::max)(),
					stagedOccurrence.iSourceActionId) ||
				nullptr == sourceStageId || nullptr == sourceSlotId || nullptr == referenceRevision ||
				nullptr == runtimeClip || nullptr == startOffsetMs ||
				!CDataFieldReader::Try_ParseUnsigned(*startOffsetMs, MAX_TIME_MS, stagedOccurrence.iStartOffsetMs) ||
				nullptr == sourceStartMs ||
				!CDataFieldReader::Try_ParseUnsigned(*sourceStartMs, MAX_TIME_MS, stagedOccurrence.iSourceStartMs) ||
				(sourceEndMs &&
				 !CDataFieldReader::Try_ParseUnsigned(*sourceEndMs, MAX_TIME_MS, stagedOccurrence.iSourceEndMs)) ||
				nullptr == playMs ||
				!CDataFieldReader::Try_ParseUnsigned(*playMs, MAX_TIME_MS, stagedOccurrence.iPlayMs) ||
				0u == stagedOccurrence.iPlayMs || nullptr == playRate ||
				!Try_ParsePlayRate(*playRate, stagedOccurrence.fPlayRate) || nullptr == endPolicy ||
				(blendInMs && !CDataFieldReader::Try_ParseUnsigned(*blendInMs, 1000u, stagedOccurrence.iBlendInMs)))
			{
				outStatus = "KoukuSaydon animation occurrence value or type is invalid.";
				return false;
			}

			stagedOccurrence.strOccurrenceId = occurrenceId->Get_String();
			stagedOccurrence.strProfileId = profileId->Get_String();
			stagedOccurrence.strSourceStageId = sourceStageId->Get_String();
			stagedOccurrence.strSourceSlotId = sourceSlotId->Get_String();
			stagedOccurrence.strReferenceRevision = referenceRevision->Get_String();
			stagedOccurrence.strRuntimeClip = runtimeClip->Get_String();
			stagedOccurrence.strEndPolicy = endPolicy->Get_String();
			stagedStage.AnimationOccurrences.push_back(std::move(stagedOccurrence));
		}

		stagedPattern.Stages.push_back(std::move(stagedStage));
	}

	return true;
}

// Logic 배치는 패턴 시계의 startMs/durationMs와 결과 슬롯 목록을 읽는다.
// roomPlayerArrival의 슬롯/XYZ, hold 참조, enabled는 선택값이며 키가 없으면 기본값을 유지한다.
// 호출 위치 · CKoukuCompositionParser::Parse_Pattern
bool_t CKoukuCompositionParser::Parse_LogicBoxes(
	const DATA_JSON_VALUE& patternValue, KOUKU_SAYDON_COMPOSITION_PATTERN& stagedPattern, string& outStatus)
{
	const DATA_JSON_VALUE* const nextLogicOccurrenceOrdinal = patternValue.Find("nextLogicOccurrenceOrdinal");
	const DATA_JSON_VALUE* const logicOccurrences = patternValue.Find("logicOccurrences");

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 logicOccurrences의 JSON 형식을 먼저 확인한다.
	if ((nullptr != nextLogicOccurrenceOrdinal && (!CDataFieldReader::Try_ParseUnsigned(
													   *nextLogicOccurrenceOrdinal,
													   MAX_NEXT_ORDINAL,
													   stagedPattern.iNextLogicOccurrenceOrdinal) ||
												   0u == stagedPattern.iNextLogicOccurrenceOrdinal)) ||
		(nullptr != logicOccurrences &&
		 (!logicOccurrences->Is_Array() || logicOccurrences->Get_Array().size() > MAX_LOGIC_OCCURRENCES_PER_PATTERN)))
	{
		outStatus = "KoukuSaydon Pattern Logic counter or box list is invalid.";
		return false;
	}

	// 판단 2. logicOccurrences의 멤버 Get_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == logicOccurrences)
	{
		return true;
	}

	stagedPattern.LogicOccurrences.reserve(logicOccurrences->Get_Array().size());

	// 판단 3. logicOccurrences->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& boxValue : logicOccurrences->Get_Array())
	{
		if (!CDataFieldReader::Has_Properties(
				boxValue,
				{"occurrenceId", "logicId", "startMs", "durationMs"},
				{"onSuccessLogicId",
				 "onTimeoutLogicId",
				 "onSuccessLogicIds",
				 "onFailLogicIds",
				 "onTimeoutLogicIds",
				 "enabled",
				 "holdLogicOccurrenceId",
				 "roomPlayerArrival"}))
		{
			outStatus = "KoukuSaydon Logic box has unexpected properties.";
			return false;
		}

		const DATA_JSON_VALUE* const boxId = Required(boxValue, "occurrenceId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* const boxLogicId = Required(boxValue, "logicId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* const boxStart = Required(boxValue, "startMs", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* const boxDuration = Required(boxValue, "durationMs", DATA_JSON_TYPE::NUMBER);

		// 이전 단일 결과 키는 항목 하나의 목록으로 읽는다.
		// 단일 키와 목록 키가 함께 있으면 목록 키가 우선한다.
		const DATA_JSON_VALUE* const onSuccess = boxValue.Find("onSuccessLogicId");
		const DATA_JSON_VALUE* const onTimeout = boxValue.Find("onTimeoutLogicId");
		KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE stagedBox;

		// 예외 1. 로직 박스의 ID·참조 ID 및 시작·길이·활성 상태가 지정 타입에 맞아야 한다.
		// 예외 2. 성공·실패·시간초과의 후속 ID 목록도 각각 읽을 수 있어야 한다. 어느 입력이든 실패하면 연결이 끊긴 행을 정상
		// 박스로 넣지 않는다.
		if (nullptr == boxId || nullptr == boxLogicId || nullptr == boxStart ||
			!CDataFieldReader::Try_ParseUnsigned(*boxStart, MAX_TIME_MS, stagedBox.iStartMs) ||
			nullptr == boxDuration ||
			!CDataFieldReader::Try_ParseUnsigned(*boxDuration, MAX_TIME_MS, stagedBox.iDurationMs) ||
			0u == stagedBox.iDurationMs || (nullptr != onSuccess && !onSuccess->Is_String()) ||
			(nullptr != onTimeout && !onTimeout->Is_String()) ||
			!Try_ParseTextList(
				boxValue.Find("onSuccessLogicIds"),
				KOUKU_SAYDON_MAX_OUTCOMES_PER_SLOT,
				stagedBox.OnSuccessLogicIds) ||
			!Try_ParseTextList(
				boxValue.Find("onFailLogicIds"),
				KOUKU_SAYDON_MAX_OUTCOMES_PER_SLOT,
				stagedBox.OnFailLogicIds) ||
			!Try_ParseTextList(
				boxValue.Find("onTimeoutLogicIds"),
				KOUKU_SAYDON_MAX_OUTCOMES_PER_SLOT,
				stagedBox.OnTimeoutLogicIds))
		{
			outStatus = "KoukuSaydon Logic box value or type is invalid.";
			return false;
		}

		stagedBox.strOccurrenceId = boxId->Get_String();
		stagedBox.strLogicId = boxLogicId->Get_String();

		if (const auto* arrival = boxValue.Find("roomPlayerArrival"))
		{
			KOUKU_SAYDON_ROOM_PLAYER_ARRIVAL value;
			const auto* slot = Required(*arrival, "playerSlot", DATA_JSON_TYPE::NUMBER);
			const auto* position = Required(*arrival, "position", DATA_JSON_TYPE::ARRAY);

			if (!CDataFieldReader::Has_Properties(*arrival, {"playerSlot", "position"}, {}) || !slot || !position ||
				!CDataFieldReader::Try_ParseUnsigned(*slot, 3u, value.iPlayerSlot) ||
				position->Get_Array().size() != 3u)
			{
				outStatus = "Room player arrival needs slot 0..3 and XYZ.";
				return false;
			}

			for (size_t axis = 0u; axis < 3u; ++axis)
			{
				if (!Try_ParseFinite(position->Get_Array()[axis], -100000.0, 100000.0, value.Position[axis]))
				{
					outStatus = "Room player arrival position must be finite.";
					return false;
				}
			}

			stagedBox.RoomPlayerArrival = value;
		}

		if (const auto* hold = boxValue.Find("holdLogicOccurrenceId"))
		{
			// 판단 3-2. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 hold의 JSON 형식을 먼저 확인한다.
			if (!hold->Is_String())
			{
				outStatus = "Hold Logic occurrence ID must be text.";
				return false;
			}

			stagedBox.strHoldLogicOccurrenceId = hold->Get_String();
		}

		if (const auto* enabled = boxValue.Find("enabled"))
		{
			if (!enabled->Is_Boolean())
			{
				outStatus = "Logic enabled must be boolean.";
				return false;
			}

			stagedBox.bEnabled = enabled->Get_Boolean();
		}

		if (nullptr != onSuccess && nullptr == boxValue.Find("onSuccessLogicIds") && !onSuccess->Get_String().empty())
		{
			stagedBox.OnSuccessLogicIds.push_back(onSuccess->Get_String());
		}

		if (nullptr != onTimeout && nullptr == boxValue.Find("onTimeoutLogicIds") && !onTimeout->Get_String().empty())
		{
			stagedBox.OnTimeoutLogicIds.push_back(onTimeout->Get_String());
		}

		stagedPattern.LogicOccurrences.push_back(std::move(stagedBox));
	}

	return true;
}

// Summon 배치는 정의 ID와 시간 구간을 읽고 선택 patternSpawns를 연결한다.
// 자식 spawn은 MAP이면 절대 위치 범위, BOSS이면 상대 offset 범위를 사용해 위치와 yaw 입력을 제한한다.
// 호출 위치 · CKoukuCompositionParser::Parse_Pattern
bool_t CKoukuCompositionParser::Parse_SummonBoxes(
	const DATA_JSON_VALUE& patternValue, KOUKU_SAYDON_COMPOSITION_PATTERN& stagedPattern, string& outStatus)
{
	const DATA_JSON_VALUE* const nextSummonOccurrenceOrdinal = patternValue.Find("nextSummonOccurrenceOrdinal");
	const DATA_JSON_VALUE* const summonOccurrences = patternValue.Find("summonOccurrences");

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 summonOccurrences의 JSON 형식을 먼저 확인한다.
	if ((nullptr != nextSummonOccurrenceOrdinal && (!CDataFieldReader::Try_ParseUnsigned(
														*nextSummonOccurrenceOrdinal,
														MAX_NEXT_ORDINAL,
														stagedPattern.iNextSummonOccurrenceOrdinal) ||
													0u == stagedPattern.iNextSummonOccurrenceOrdinal)) ||
		(nullptr != summonOccurrences && (!summonOccurrences->Is_Array() ||
										  summonOccurrences->Get_Array().size() > MAX_SUMMON_OCCURRENCES_PER_PATTERN)))
	{
		outStatus = "KoukuSaydon Pattern Summon counter or box list is invalid.";
		return false;
	}

	// 판단 2. summonOccurrences의 멤버 Get_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == summonOccurrences)
	{
		return true;
	}

	stagedPattern.SummonOccurrences.reserve(summonOccurrences->Get_Array().size());

	// 판단 3. summonOccurrences->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& boxValue : summonOccurrences->Get_Array())
	{
		if (!CDataFieldReader::Has_Properties(
				boxValue,
				{"occurrenceId", "summonId", "startMs", "durationMs"},
				{"patternSpawns"}))
		{
			outStatus = "KoukuSaydon Summon box has unexpected properties.";
			return false;
		}

		const DATA_JSON_VALUE* const boxId = Required(boxValue, "occurrenceId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* const boxSummonId = Required(boxValue, "summonId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* const boxStart = Required(boxValue, "startMs", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* const boxDuration = Required(boxValue, "durationMs", DATA_JSON_TYPE::NUMBER);
		KOUKU_SAYDON_COMPOSITION_SUMMON_OCCURRENCE stagedBox;

		// 판단 3-1. boxId의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == boxId || nullptr == boxSummonId || nullptr == boxStart ||
			!CDataFieldReader::Try_ParseUnsigned(*boxStart, MAX_TIME_MS, stagedBox.iStartMs) ||
			nullptr == boxDuration ||
			!CDataFieldReader::Try_ParseUnsigned(*boxDuration, MAX_TIME_MS, stagedBox.iDurationMs) ||
			0u == stagedBox.iDurationMs)
		{
			outStatus = "KoukuSaydon Summon box value or type is invalid.";
			return false;
		}

		stagedBox.strOccurrenceId = boxId->Get_String();
		stagedBox.strSummonId = boxSummonId->Get_String();

		if (const auto* spawns = boxValue.Find("patternSpawns"))
		{
			// 판단 3-2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 spawns의 JSON 형식을 먼저 확인한다.
			if (!spawns->Is_Array() || spawns->Get_Array().size() > MAX_SUMMON_PATTERN_SPAWNS)
			{
				outStatus = "Summon patternSpawns requires at most sixteen rows.";
				return false;
			}

			// 판단 3-3. stagedBox.PatternSpawns에 넣을 값은 spawns->Get_Array()의 각 항목에서 가져온다.
			for (const auto& value : spawns->Get_Array())
			{
				KOUKU_SAYDON_COMPOSITION_SUMMON_PATTERN_SPAWN spawn;
				const auto* id = Required(value, "spawnId", DATA_JSON_TYPE::STRING);
				const auto* target = Required(value, "patternId", DATA_JSON_TYPE::STRING);
				const auto* yaw = Required(value, "yawOffsetDegrees", DATA_JSON_TYPE::NUMBER);
				const auto* anchor = value.Find("anchorKind");

				// 판단 3-3-1. anchor의 JSON 태그를 검사한 뒤 Get_String로 값을 읽는다.
				if (anchor && anchor->Is_String())
				{
					spawn.strAnchorKind = anchor->Get_String();
				}

				const double positionLimit = spawn.strAnchorKind == "MAP" ? 100000.0 : 1000.0;

				// 판단 3-3-2. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
				if (!CDataFieldReader::Has_Properties(
						value,
						{"spawnId", "patternId", "positionOffset", "yawOffsetDegrees"},
						{"anchorKind"}) ||
					(anchor && !anchor->Is_String()) ||
					(spawn.strAnchorKind != "BOSS" && spawn.strAnchorKind != "MAP") || !id || !target || !yaw ||
					!value.Find("positionOffset") ||
					!Read_PresentationVector(
						value,
						"positionOffset",
						spawn.PositionOffset,
						-positionLimit,
						positionLimit) ||
					!Try_ParseFinite(*yaw, -360.0, 360.0, spawn.fYawOffsetDegrees))
				{
					outStatus = "Summon Pattern spawn fields or transform are invalid.";
					return false;
				}

				spawn.strSpawnId = id->Get_String();
				spawn.strPatternId = target->Get_String();
				stagedBox.PatternSpawns.push_back(std::move(spawn));
			}
		}

		stagedPattern.SummonOccurrences.push_back(std::move(stagedBox));
	}

	return true;
}

// World 배치는 정의 ID·패턴 시각·재생 속도를 읽는다. 선택 placement가 있으면 위치 m,
// 회전 degree, 양수 배율의 세 벡터를 모두 요구하며 기존 시퀀스 자산을 변경하지 않는다.
// 호출 위치 · CKoukuCompositionParser::Parse_Pattern
bool_t CKoukuCompositionParser::Parse_WorldBoxes(
	const DATA_JSON_VALUE& patternValue, KOUKU_SAYDON_COMPOSITION_PATTERN& stagedPattern, string& outStatus)
{
	const DATA_JSON_VALUE* const nextWorldOccurrenceOrdinal = patternValue.Find("nextWorldOccurrenceOrdinal");
	const DATA_JSON_VALUE* const worldOccurrences = patternValue.Find("worldOccurrences");

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 worldOccurrences의 JSON 형식을 먼저 확인한다.
	if ((nullptr != nextWorldOccurrenceOrdinal && (!CDataFieldReader::Try_ParseUnsigned(
													   *nextWorldOccurrenceOrdinal,
													   MAX_NEXT_ORDINAL,
													   stagedPattern.iNextWorldOccurrenceOrdinal) ||
												   0u == stagedPattern.iNextWorldOccurrenceOrdinal)) ||
		(nullptr != worldOccurrences &&
		 (!worldOccurrences->Is_Array() || worldOccurrences->Get_Array().size() > MAX_WORLD_OCCURRENCES_PER_PATTERN)))
	{
		outStatus = "KoukuSaydon Pattern World counter or box list is invalid.";
		return false;
	}

	// 판단 2. worldOccurrences의 멤버 Get_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == worldOccurrences)
	{
		return true;
	}

	// 판단 3. worldOccurrences->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& boxValue : worldOccurrences->Get_Array())
	{
		if (!CDataFieldReader::Has_Properties(
				boxValue,
				{"occurrenceId", "worldId", "startMs", "durationMs", "playbackSpeed"},
				{"placement"}))
		{
			outStatus = "KoukuSaydon World box has unexpected properties.";
			return false;
		}

		const DATA_JSON_VALUE* const boxId = Required(boxValue, "occurrenceId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* const boxWorldId = Required(boxValue, "worldId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* const boxStart = Required(boxValue, "startMs", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* const boxDuration = Required(boxValue, "durationMs", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* const boxSpeed = Required(boxValue, "playbackSpeed", DATA_JSON_TYPE::NUMBER);
		KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE stagedBox;
		double speed = 1.0;

		// 판단 3-1. boxId의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == boxId || nullptr == boxWorldId || nullptr == boxStart ||
			!CDataFieldReader::Try_ParseUnsigned(*boxStart, MAX_TIME_MS, stagedBox.iStartMs) ||
			nullptr == boxDuration ||
			!CDataFieldReader::Try_ParseUnsigned(*boxDuration, MAX_TIME_MS, stagedBox.iDurationMs) ||
			0u == stagedBox.iDurationMs || nullptr == boxSpeed ||
			!Try_ParseFinite(*boxSpeed, MIN_WORLD_PLAYBACK_SPEED, MAX_WORLD_PLAYBACK_SPEED, speed))
		{
			outStatus = "KoukuSaydon World box value or type is invalid.";
			return false;
		}

		stagedBox.strOccurrenceId = boxId->Get_String();
		stagedBox.strWorldId = boxWorldId->Get_String();
		stagedBox.fPlaybackSpeed = static_cast<f32_t>(speed);

		if (const auto* placementValue = boxValue.Find("placement"))
		{
			KOUKU_SAYDON_WORLD_PLACEMENT placement;

			if (!Has_ExactProperties(*placementValue, {"position", "rotationDegrees", "scale"}) ||
				!Read_PresentationVector(*placementValue, "position", placement.Position, -100000.0, 100000.0) ||
				!Read_PresentationVector(
					*placementValue,
					"rotationDegrees",
					placement.RotationDegrees,
					-36000.0,
					36000.0) ||
				!Read_PresentationVector(*placementValue, "scale", placement.Scale, 0.001, 1000.0))
			{
				outStatus = "World occurrence placement requires position, rotationDegrees and positive scale vectors.";
				return false;
			}

			stagedBox.Placement = placement;
		}

		stagedPattern.WorldOccurrences.push_back(std::move(stagedBox));
	}

	return true;
}

// Scene Profile 배치는 시간 구간과 blendMs를 읽는다. profile 존재와 전체 패턴 구간은
// 아래 Validate_Shape가 검사하며 이 순회는 렌더링 상태를 적용하지 않는다.
// 호출 위치 · CKoukuCompositionParser::Parse_Pattern
bool_t CKoukuCompositionParser::Parse_SceneProfileBoxes(
	const DATA_JSON_VALUE& patternValue, KOUKU_SAYDON_COMPOSITION_PATTERN& stagedPattern, string& outStatus)
{
	const DATA_JSON_VALUE* const nextSceneProfileOccurrenceOrdinal =
		patternValue.Find("nextSceneProfileOccurrenceOrdinal");
	const DATA_JSON_VALUE* const sceneProfileOccurrences = patternValue.Find("sceneProfileOccurrences");

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 sceneProfileOccurrences의 JSON 형식을 먼저 확인한다.
	if ((nullptr != nextSceneProfileOccurrenceOrdinal && (!CDataFieldReader::Try_ParseUnsigned(
															  *nextSceneProfileOccurrenceOrdinal,
															  MAX_NEXT_ORDINAL,
															  stagedPattern.iNextSceneProfileOccurrenceOrdinal) ||
														  0u == stagedPattern.iNextSceneProfileOccurrenceOrdinal)) ||
		(nullptr != sceneProfileOccurrences &&
		 (!sceneProfileOccurrences->Is_Array() ||
		  sceneProfileOccurrences->Get_Array().size() > MAX_SCENE_PROFILE_OCCURRENCES_PER_PATTERN)))
	{
		outStatus = "KoukuSaydon Pattern Scene Profile counter or box list is invalid.";
		return false;
	}

	// 판단 2. sceneProfileOccurrences의 멤버 Get_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == sceneProfileOccurrences)
	{
		return true;
	}

	// 판단 3. stagedPattern.SceneProfileOccurrences에 넣을 값은 sceneProfileOccurrences->Get_Array()의 각 항목에서
	// 가져온다.
	for (const DATA_JSON_VALUE& boxValue : sceneProfileOccurrences->Get_Array())
	{
		if (!Has_ExactProperties(boxValue, {"occurrenceId", "sceneProfileId", "startMs", "durationMs", "blendMs"}))
		{
			outStatus = "KoukuSaydon Scene Profile box has unexpected properties.";
			return false;
		}

		const DATA_JSON_VALUE* const boxId = Required(boxValue, "occurrenceId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* const boxProfileId = Required(boxValue, "sceneProfileId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* const boxStart = Required(boxValue, "startMs", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* const boxDuration = Required(boxValue, "durationMs", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* const boxBlend = Required(boxValue, "blendMs", DATA_JSON_TYPE::NUMBER);
		KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_OCCURRENCE stagedBox;

		// 판단 3-1. boxId의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == boxId || nullptr == boxProfileId || nullptr == boxStart ||
			!CDataFieldReader::Try_ParseUnsigned(*boxStart, MAX_TIME_MS, stagedBox.iStartMs) ||
			nullptr == boxDuration ||
			!CDataFieldReader::Try_ParseUnsigned(*boxDuration, MAX_TIME_MS, stagedBox.iDurationMs) ||
			0u == stagedBox.iDurationMs || nullptr == boxBlend ||
			!CDataFieldReader::Try_ParseUnsigned(*boxBlend, MAX_TIME_MS, stagedBox.iBlendMs))
		{
			outStatus = "KoukuSaydon Scene Profile box value or type is invalid.";
			return false;
		}

		stagedBox.strOccurrenceId = boxId->Get_String();
		stagedBox.strSceneProfileId = boxProfileId->Get_String();
		stagedPattern.SceneProfileOccurrences.push_back(std::move(stagedBox));
	}

	return true;
}

// 패턴 종료 후 전투 진입·spawn reset·root scale 옵션을 읽는다.
// 명시 yaw는 spawn reset이 켜져 있어야 하며 두 root scale은 각각 0~1이다.
// 호출 위치 · CKoukuCompositionParser::Parse_Pattern
bool_t CKoukuCompositionParser::Parse_BossMotionAndCompletion(
	const DATA_JSON_VALUE& patternValue, KOUKU_SAYDON_COMPOSITION_PATTERN& stagedPattern, string& outStatus)
{
	if (const auto* completion = patternValue.Find("enterCombatOnFinish"); nullptr != completion)
	{
		// 판단 1. 뒤에서 Get_Boolean로 같은 값을 읽으므로 여기서 completion의 JSON 형식을 먼저 확인한다.
		if (!completion->Is_Boolean())
		{
			outStatus = "Invalid enterCombatOnFinish.";
			return false;
		}

		stagedPattern.bEnterCombatOnFinish = completion->Get_Boolean();
	}

	if (const auto* reset = patternValue.Find("resetBossToSpawn"); nullptr != reset)
	{
		if (!reset->Is_Boolean())
		{
			outStatus = "Invalid resetBossToSpawn.";
			return false;
		}

		stagedPattern.bResetBossToSpawn = reset->Get_Boolean();
	}

	if (const auto* yaw = patternValue.Find("resetBossYawDegrees"); nullptr != yaw)
	{
		double degrees = 0.0;

		if (!stagedPattern.bResetBossToSpawn || !Try_ParseFinite(*yaw, -360.0, 360.0, degrees))
		{
			outStatus = "Invalid resetBossYawDegrees: enable spawn reset and use -360..360 degrees.";
			return false;
		}

		stagedPattern.ResetBossYawDegrees = degrees;
	}

	if (const auto* scale = patternValue.Find("animationRootVerticalScale"); nullptr != scale)
	{
		if (!Try_ParseFinite(*scale, 0.0, 1.0, stagedPattern.fAnimationRootVerticalScale))
		{
			outStatus = "Invalid animationRootVerticalScale: use 0..1.";
			return false;
		}
	}

	if (const auto* scale = patternValue.Find("animationRootHorizontalScale"); nullptr != scale)
	{
		if (!Try_ParseFinite(*scale, 0.0, 1.0, stagedPattern.fAnimationRootHorizontalScale))
		{
			outStatus = "Invalid animationRootHorizontalScale: use 0..1.";
			return false;
		}
	}

	// 절대 Boss Motion은 시작/끝 시각·월드 위치·yaw를 읽는다. keys가 있으면 2~512개이며
	// 키 시각의 엄격 증가와 끝점 일치도 확인한다. 실제 boss 이동은 여기서 일어나지 않는다.
	if (const auto* value = patternValue.Find("bossMotion"); nullptr != value)
	{
		KOUKU_SAYDON_BOSS_MOTION motion;

		if (!CDataFieldReader::Has_Properties(
				*value,
				{"startMs", "endMs", "startPosition", "endPosition", "yawDegrees"},
				{"keys"}) ||
			!CDataFieldReader::Try_ParseUnsigned(*value->Find("startMs"), MAX_TIME_MS, motion.iStartMs) ||
			!CDataFieldReader::Try_ParseUnsigned(*value->Find("endMs"), MAX_TIME_MS, motion.iEndMs) ||
			!Read_PresentationVector(*value, "startPosition", motion.StartPosition, -100000.0, 100000.0) ||
			!Read_PresentationVector(*value, "endPosition", motion.EndPosition, -100000.0, 100000.0) ||
			!Try_ParseFinite(*value->Find("yawDegrees"), -360.0, 360.0, motion.fYawDegrees))
		{
			outStatus = "Invalid Boss Motion fields.";
			return false;
		}

		if (const auto* keys = value->Find("keys"))
		{
			if (!keys->Is_Array() || keys->Get_Array().size() < 2u || keys->Get_Array().size() > 512u)
			{
				outStatus = "Boss Motion keys require 2..512 samples.";
				return false;
			}

			// 판단 2. motion.Keys에 넣을 값은 keys->Get_Array()의 각 항목에서 가져온다.
			for (const auto& row : keys->Get_Array())
			{
				KOUKU_SAYDON_BOSS_MOTION_KEY key;

				if (!Has_ExactProperties(row, {"timeMs", "position"}) ||
					!CDataFieldReader::Try_ParseUnsigned(*row.Find("timeMs"), MAX_TIME_MS, key.iTimeMs) ||
					!Read_PresentationVector(row, "position", key.Position, -100000.0, 100000.0))
				{
					outStatus = "Invalid Boss Motion key fields.";
					return false;
				}

				motion.Keys.push_back(key);
			}

			if (!Valid_BossMotionKeys(motion))
			{
				outStatus = "Boss Motion keys must increase strictly and match the interval/endpoints.";
				return false;
			}
		}

		stagedPattern.BossMotion = motion;
	}

	return true;
}

// 표현 배치의 순번과 최대 1024개 행은 전용 reader로 읽어 현재 패턴에만 모은다.
// 호출 위치 · CKoukuCompositionParser::Parse_Pattern
bool_t CKoukuCompositionParser::Parse_PresentationBoxes(
	const DATA_JSON_VALUE& patternValue, KOUKU_SAYDON_COMPOSITION_PATTERN& stagedPattern, string& outStatus)
{
	if (const auto* ordinal = patternValue.Find("nextPresentationOccurrenceOrdinal"); nullptr != ordinal)
	{
		if (!CDataFieldReader::Try_ParseUnsigned(
				*ordinal,
				MAX_NEXT_ORDINAL,
				stagedPattern.iNextPresentationOccurrenceOrdinal) ||
			stagedPattern.iNextPresentationOccurrenceOrdinal == 0u)
		{
			outStatus = "Invalid presentation occurrence counter.";
			return false;
		}
	}

	const auto* rows = patternValue.Find("presentationOccurrences");

	// 판단 1. rows의 멤버 Is_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == rows)
	{
		return true;
	}

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 rows의 JSON 형식을 먼저 확인한다.
	if (!rows->Is_Array() || rows->Get_Array().size() > 1024u)
	{
		outStatus = "Invalid presentation occurrence list.";
		return false;
	}

	// 판단 3. stagedPattern.PresentationOccurrences에 넣을 값은 rows->Get_Array()의 각 항목에서 가져온다.
	for (const auto& value : rows->Get_Array())
	{
		KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE row;

		if (!Parse_PresentationBox(value, row))
		{
			outStatus = "Invalid presentation occurrence value or property.";
			return false;
		}

		stagedPattern.PresentationOccurrences.push_back(std::move(row));
	}

	return true;
}

// 대표 호출 위치 · CKoukuCompositionParser::Parse_Hierarchy
// source에서 name로 지정한 필드를 문자열 형식으로 조회한 뒤 그 값으로 검사를 진행한다.
bool CKoukuCompositionParser::Read_HierarchyText(const DATA_JSON_VALUE& source, const char* name, string& value)
{
	const auto* field = Required(source, name, DATA_JSON_TYPE::STRING);

	// 판단 1. field의 멤버 Get_String에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!field)
	{
		return false;
	}

	value = field->Get_String();

	return true;
}

// 호출 위치 · CKoukuCompositionParser::Parse_Hierarchy
// 계층 항목의 순서를 나타내는 ordinal을 문서에서 검증해 읽는다.
bool CKoukuCompositionParser::Read_HierarchyOrdinal(const DATA_JSON_VALUE& source, const char* name, uint32_t& value)
{
	const auto* field = source.Find(name);

	return field && CDataFieldReader::Try_ParseUnsigned(*field, MAX_NEXT_ORDINAL, value) && value > 0;
}

NS_END
