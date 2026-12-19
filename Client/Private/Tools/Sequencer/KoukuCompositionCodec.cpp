#include "KoukuCompositionCodec.h"
#include "Client_StdDefines.h"
#include "KoukuCompositionParser.h"
#include "DataJson.h"
#include "KoukuSaydonCompositionDocument.h"

NS_BEGIN(Client::KoukuCompositionCodec)

// NaN과 무한대 및 지정 범위 밖의 수치를 거절한다. 성공할 때만 출력 값을 교체한다.
// 대표 호출 위치 · KoukuCompositionCodec::Parse_AttackHits
bool_t Try_ParseFinite(const DATA_JSON_VALUE& value, const double minimum, const double maximum, double& outValue)
{
	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value.Is_Number())
	{
		return false;
	}

	const double number = value.Get_Number();

	// 판단 2. number가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(number) || number < minimum || number > maximum)
	{
		return false;
	}

	outValue = number;

	return true;
}

// Parse_Text가 임시 Logic의 공격 목록을 채울 때 호출한다. 필드 생략은 기존 기본값을 유지한다.
// 이 helper는 성공한 행을 hits에 추가하므로 실패 시 일부 행이 남을 수 있다. 호출자가 임시 문서를
// 폐기하고 전체 Parse_Text 성공 뒤에만 outDocument를 교체하여 기존 편집 문서를 보존한다.
// 보충 설명: 이 helper의 hits는 전체 파싱 중인 임시 문서에 속한다.
// 앞의 행을 추가한 뒤 실패해도 호출자가 임시 문서를 폐기하므로 기존 편집 문서는 유지된다.
// 호출 위치 · KoukuCompositionParser.cpp의 CKoukuCompositionParser::Parse_LogicResources
bool Parse_AttackHits(const DATA_JSON_VALUE* value, vector<LostArk::Shared::ATTACK_HIT_TEMPLATE>& hits)
{
	// 판단 1. value의 멤버 Is_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!value)
	{
		return true;
	}

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value->Is_Array())
	{
		return false;
	}

	if (value->Get_Array().size() > 32u)
	{
		return false;
	}

	// 판단 3. value->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const auto& row : value->Get_Array())
	{
		LostArk::Shared::ATTACK_HIT_TEMPLATE hit;

		// 판단 3-1. JSON의 허용 키와 타입을 먼저 읽고, shape·시간·피해 정책 사이의 관계는 아래 Shared 검증에 맡긴다.
		// 예외 1. 타격 한 행은 hitId가 필수다. 트리거·형상·피해·시각·밀침은 열거한 선택 키 안에서만 넣을 수 있다.
		// 예외 2. 이 조건은 키 집합만 검사한다. 오타나 알 수 없는 속성이 있으면 값을 파싱하기 전에 false를 반환한다.
		if (!CDataFieldReader::Has_Properties(row, {"hitId"}, {"trigger",
															   "shape",
															   "damageKind",
															   "damageProfileId",
															   "atMs",
															   "endMs",
															   "repeatCount",
															   "repeatIntervalMs",
															   "damagePercent",
															   "radiusM",
															   "innerRadiusM",
															   "lengthM",
															   "halfWidthM",
															   "angleDegrees",
															   "offsetForwardM",
															   "offsetRightM",
															   "yawOffsetDegrees",
															   "riseHeightM",
															   "pushMs",
															   "pushRangeM",
															   "forcePush",
															   "pushDirection"}))
		{
			return false;
		}

		if (const auto* item = row.Find("hitId"))
		{
			// 판단 3-2. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 item의 JSON 형식을 먼저 확인한다.
			if (!item->Is_String())
			{
				return false;
			}

			hit.strHitId = item->Get_String();
		}

		if (const auto* item = row.Find("trigger"))
		{
			if (!item->Is_String())
			{
				return false;
			}

			hit.strTrigger = item->Get_String();
		}

		if (const auto* item = row.Find("shape"))
		{
			if (!item->Is_String())
			{
				return false;
			}

			hit.strShape = item->Get_String();
		}

		if (const auto* item = row.Find("damageKind"))
		{
			if (!item->Is_String())
			{
				return false;
			}

			hit.strDamageKind = item->Get_String();
		}

		if (const auto* item = row.Find("damageProfileId"))
		{
			if (!item->Is_String())
			{
				return false;
			}

			hit.strDamageProfileId = item->Get_String();
		}

		// 시각은 ms, 크기와 이동 거리는 m, 회전은 degree로 읽는다.
		if (const auto* item = row.Find("atMs"))
		{
			if (!CDataFieldReader::Try_ParseUnsigned(*item, 600000u, hit.iAtMs))
			{
				return false;
			}
		}

		if (const auto* item = row.Find("endMs"))
		{
			if (!CDataFieldReader::Try_ParseUnsigned(*item, 600000u, hit.iEndMs))
			{
				return false;
			}
		}

		if (const auto* item = row.Find("repeatCount"))
		{
			if (!CDataFieldReader::Try_ParseUnsigned(*item, 600000u, hit.iRepeatCount))
			{
				return false;
			}
		}

		if (const auto* item = row.Find("repeatIntervalMs"))
		{
			if (!CDataFieldReader::Try_ParseUnsigned(*item, 600000u, hit.iRepeatIntervalMs))
			{
				return false;
			}
		}

		if (const auto* item = row.Find("damagePercent"))
		{
			if (!CDataFieldReader::Try_ParseUnsigned(*item, 600000u, hit.iDamagePercent))
			{
				return false;
			}
		}

		if (const auto* item = row.Find("radiusM"))
		{
			if (!Try_ParseFinite(*item, -1000., 1000., hit.fRadiusM))
			{
				return false;
			}
		}

		if (const auto* item = row.Find("innerRadiusM"))
		{
			if (!Try_ParseFinite(*item, -1000., 1000., hit.fInnerRadiusM))
			{
				return false;
			}
		}

		if (const auto* item = row.Find("lengthM"))
		{
			if (!Try_ParseFinite(*item, -1000., 1000., hit.fLengthM))
			{
				return false;
			}
		}

		if (const auto* item = row.Find("halfWidthM"))
		{
			if (!Try_ParseFinite(*item, -1000., 1000., hit.fHalfWidthM))
			{
				return false;
			}
		}

		if (const auto* item = row.Find("angleDegrees"))
		{
			if (!Try_ParseFinite(*item, -1000., 1000., hit.fAngleDegrees))
			{
				return false;
			}
		}

		if (const auto* item = row.Find("offsetForwardM"))
		{
			if (!Try_ParseFinite(*item, -1000., 1000., hit.fOffsetForwardM))
			{
				return false;
			}
		}

		if (const auto* item = row.Find("offsetRightM"))
		{
			if (!Try_ParseFinite(*item, -1000., 1000., hit.fOffsetRightM))
			{
				return false;
			}
		}

		if (const auto* item = row.Find("yawOffsetDegrees"))
		{
			if (!Try_ParseFinite(*item, -1000., 1000., hit.fYawOffsetDegrees))
			{
				return false;
			}
		}

		// 판단 3-3. forcePush의 생략과 false를 구분해 기존 피격 반응 정책을 보존한다.
		if (const auto* item = row.Find("forcePush"))
		{
			// 판단 3-3-1. 뒤에서 Get_Boolean로 같은 값을 읽으므로 여기서 item의 JSON 형식을 먼저 확인한다.
			if (!item->Is_Boolean())
			{
				return false;
			}

			hit.ForcePush = item->Get_Boolean();
		}

		if (const auto* item = row.Find("pushDirection"))
		{
			if (!item->Is_String())
			{
				return false;
			}

			hit.strPushDirection = item->Get_String();
		}

		if (const auto* item = row.Find("pushRangeM"))
		{
			if (!Try_ParseFinite(*item, 0., 100., hit.fPushRangeM))
			{
				return false;
			}
		}

		if (const auto* item = row.Find("riseHeightM"))
		{
			if (!Try_ParseFinite(*item, 0., 100., hit.fRiseHeightM))
			{
				return false;
			}
		}

		if (const auto* item = row.Find("pushMs"))
		{
			if (!CDataFieldReader::Try_ParseUnsigned(*item, 5000u, hit.iPushMs))
			{
				return false;
			}
		}

		hits.push_back(std::move(hit));
	}

	// 중복 hitId, 반복 간격, 도형 크기와 피해 종류의 조합을 Client/Server 공용 계약으로 확인한다.
	return LostArk::Shared::Validate_AttackHitTemplates(hits);
}

// 저장 가능한 연출 리소스 종류를 JSON 이름으로 바꾼다. 이 경로가 지원하지 않는 종류는 빈 문자열이다.
// 대표 호출 위치 · KoukuCompositionParser.cpp의 CKoukuCompositionParser::Parse_PresentationResource
const char* Presentation_KindName(const KOUKU_SAYDON_PRESENTATION_KIND kind)
{
	// 판단 1. kind의 각 값에 대응하는 문자열을 여기서 선택한다. KOUKU_SAYDON_PRESENTATION_KIND::EFFECT에는 "EFFECT"이 대응한다.
	switch (kind)
	{
	case KOUKU_SAYDON_PRESENTATION_KIND::EFFECT:
		return "EFFECT";
	case KOUKU_SAYDON_PRESENTATION_KIND::SOUND:
		return "SOUND";
	case KOUKU_SAYDON_PRESENTATION_KIND::SUBTITLE:
		return "SUBTITLE";
	case KOUKU_SAYDON_PRESENTATION_KIND::CAMERA:
		return "CAMERA";
	case KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER:
		return "COLLIDER";
	case KOUKU_SAYDON_PRESENTATION_KIND::LIGHT:
		return "LIGHT";
	default:
		return "";
	}
}

// Serialize가 이미 구성한 공격 템플릿을 JSON 배열로 쓴다. 기본값인 선택 필드는 생략하며 검증은 호출자가 맡는다.
// 호출 위치 · CKoukuCompositionParser::Write_LogicResources
void Write_AttackHits(ostringstream& output, const vector<LostArk::Shared::ATTACK_HIT_TEMPLATE>& hits)
{
	output << "[";

	// 판단 1. 피격 행마다 강제 밀침과 밀침 방향·거리·상승을 확인한다. 기본값과 다른 선택 필드만 기록해 기존 공격
	// 문서의 생략 규칙을 유지한다.
	for (size_t index = 0; index < hits.size(); ++index)
	{
		const auto& hit = hits[index];
		output << (index ? ", {" : "{");
		output << "\"hitId\": \"" << CDataJson::Escape(hit.strHitId) << "\"";
		output << ", \"trigger\": \"" << CDataJson::Escape(hit.strTrigger) << "\"";
		output << ", \"shape\": \"" << CDataJson::Escape(hit.strShape) << "\"";
		output << ", \"damageKind\": \"" << CDataJson::Escape(hit.strDamageKind) << "\"";
		output << ", \"damageProfileId\": \"" << CDataJson::Escape(hit.strDamageProfileId) << "\"";
		output << ", \"atMs\": " << hit.iAtMs;
		output << ", \"endMs\": " << hit.iEndMs;
		output << ", \"repeatCount\": " << hit.iRepeatCount;
		output << ", \"repeatIntervalMs\": " << hit.iRepeatIntervalMs;
		output << ", \"damagePercent\": " << hit.iDamagePercent;
		output << ", \"radiusM\": " << hit.fRadiusM;
		output << ", \"innerRadiusM\": " << hit.fInnerRadiusM;
		output << ", \"lengthM\": " << hit.fLengthM;
		output << ", \"halfWidthM\": " << hit.fHalfWidthM;
		output << ", \"angleDegrees\": " << hit.fAngleDegrees;
		output << ", \"offsetForwardM\": " << hit.fOffsetForwardM;
		output << ", \"offsetRightM\": " << hit.fOffsetRightM;
		output << ", \"yawOffsetDegrees\": " << hit.fYawOffsetDegrees;

		if (hit.ForcePush.has_value())
		{
			output << ", \"forcePush\": " << (*hit.ForcePush ? "true" : "false");
		}

		if (hit.strPushDirection != "AWAY_FROM_CONTACT")
		{
			output << ", \"pushDirection\": \"" << hit.strPushDirection << "\"";
		}

		if (hit.fPushRangeM > 0.0)
		{
			output << ", \"pushRangeM\": " << hit.fPushRangeM;
		}

		if (hit.fRiseHeightM > 0.0 || hit.iPushMs != 0u)
		{
			output << ", \"riseHeightM\": " << hit.fRiseHeightM << ", \"pushMs\": " << hit.iPushMs;
		}

		output << "}";
	}

	output << "]";
}

// XYZ 좌표를 같은 순서의 JSON 배열로 출력하여 파서의 벡터 계약을 유지한다.
// 대표 호출 위치 · CKoukuCompositionParser::Write_Bundles
void Write_PresentationVector(ostringstream& out, const array<double, 3u>& value)
{
	out << '[' << value[0] << ", " << value[1] << ", " << value[2] << ']';
}

// 대표 호출 위치 · CKoukuCompositionParser::Write_Header
// 문자열 목록을 지정된 JSON 키와 들여쓰기로 직렬화한다.
void Write_TextList(
	ostringstream& output,
	const char_t* const key,
	const vector<string>& list,
	const char_t* const indent,
	const bool_t last)
{
	output << indent << "\"" << key << "\": [";

	for (size_t index = 0u; index < list.size(); ++index)
	{
		output << (0u == index ? "" : ", ") << "\"" << CDataJson::Escape(list[index]) << "\"";
	}

	output << "]" << (last ? "" : ",") << "\n";
}

NS_END

using namespace Client::KoukuCompositionCodec;

NS_BEGIN(Client)

// 호출 위치 · KoukuSaydonCompositionDocument.cpp의 CKoukuSaydonCompositionDocument::Serialize
string CKoukuCompositionParser::Write_Document(const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document)
{
	// 저장용 문자열은 double 왕복에 필요한 유효 자릿수로 작성한다. 입력 문서를 변경하지 않으며
	// 비유한 값·잘못된 enum 문자열·stream 실패를 이 함수가 검증 결과로 반환하지는 않는다.
	ostringstream output;
	output << std::setprecision(numeric_limits<double>::max_digits10);

	Write_Header(output, document);
	Write_LogicResources(output, document);
	Write_SummonResources(output, document);
	Write_WorldResources(output, document);
	Write_SceneProfileResources(output, document);
	Write_PresentationResources(output, document);
	Write_Patterns(output, document);
	Write_Folders(output, document);
	Write_Bundles(output, document);
	Write_PatternFlows(output, document);

	return output.str();
}

// 호출 위치 · CKoukuCompositionParser::Write_Document
void CKoukuCompositionParser::Write_Header(ostringstream& output, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document)
{
	// 문서 identity·revision·시계·다음 순번과 광기 정책을 먼저 쓴다.
	// revision을 올리는 책임은 저장 경로에 있으므로 여기서는 입력 값을 그대로 사용한다.
	output << "{\n"
		   << "  \"schema\": \"" << KoukuCompositionCodec::COMPOSITION_SCHEMA << "\",\n"
		   << "  \"formatVersion\": " << document.iFormatVersion << ",\n"
		   << "  \"revision\": " << document.iRevision << ",\n"
		   << "  \"compositionId\": \"" << CDataJson::Escape(document.strCompositionId) << "\",\n"
		   << "  \"encounterId\": \"" << CDataJson::Escape(document.strEncounterId) << "\",\n"
		   << "  \"bossArchetypeId\": \"" << CDataJson::Escape(document.strBossArchetypeId) << "\",\n"
		   << "  \"bossPlacementId\": \"" << CDataJson::Escape(document.strBossPlacementId) << "\",\n"
		   << "  \"areaId\": \"" << CDataJson::Escape(document.strAreaId) << "\",\n"
		   << "  \"fixedTickHz\": " << document.iFixedTickHz << ",\n"
		   << "  \"nextPatternOrdinal\": " << document.iNextPatternOrdinal << ",\n"
		   << "  \"nextFolderOrdinal\": " << document.iNextFolderOrdinal << ",\n"
		   << "  \"nextBundleOrdinal\": " << document.iNextBundleOrdinal << ",\n"
		   << "  \"nextLogicOrdinal\": " << document.iNextLogicOrdinal << ",\n"
		   << "  \"nextSummonOrdinal\": " << document.iNextSummonOrdinal << ",\n"
		   << "  \"nextWorldOrdinal\": " << document.iNextWorldOrdinal << ",\n"
		   << "  \"nextSceneProfileOrdinal\": " << document.iNextSceneProfileOrdinal << ",\n"
		   << "  \"madnessPolicy\": {\n"
		   << "    \"maximum\": " << document.MadnessPolicy.iMaximum << ",\n"
		   << "    \"clownHoldMs\": " << document.MadnessPolicy.iClownHoldMs << "\n"
		   << "  },\n";
	Write_TextList(output, "playAllPatternIds", document.PlayAllPatternIds, "  ", false);
}

// 호출 위치 · CKoukuCompositionParser::Write_Document
void CKoukuCompositionParser::Write_LogicResources(
	ostringstream& output, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document)
{
	output << "  \"logics\": [\n";

	for (size_t logicIndex = 0u; logicIndex < document.Logics.size(); ++logicIndex)
	{
		const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& logic = document.Logics[logicIndex];
		output << "    {\n"
			   << "      \"logicId\": \"" << CDataJson::Escape(logic.strLogicId) << "\",\n"
			   << "      \"displayName\": \"" << CDataJson::Escape(logic.strDisplayName) << "\",\n"
			   << "      \"logicType\": \"" << CDataJson::Escape(logic.strLogicType) << "\"";

		if (!logic.strSourceLogicId.empty())
		{
			output << ",\n      \"sourceLogicId\": \"" << CDataJson::Escape(logic.strSourceLogicId) << "\"";
		}

		// 판단 1. 공격 템플릿 배열은 비어 있지 않을 때만 쓴다. 무작위 volley의 바깥/안쪽 배열 순서도 그대로 보존한다.
		if (!logic.Tracking.FixedHits.empty())
		{
			output << ",\n      \"fixedHits\": ";
			Write_AttackHits(output, logic.Tracking.FixedHits);
		}

		if (!logic.Tracking.TrackingHits.empty())
		{
			output << ",\n      \"trackingHits\": ";
			Write_AttackHits(output, logic.Tracking.TrackingHits);
		}

		if (!logic.Tracking.ProjectileHits.empty())
		{
			output << ",\n      \"projectileHits\": ";
			Write_AttackHits(output, logic.Tracking.ProjectileHits);
		}

		const auto& volleyHits = logic.RandomVolley.*RandomVolleyFields::Hits.Member;

		if (!volleyHits.empty())
		{
			output << ",\n      \"" << RandomVolleyFields::Hits.Key << "\": [";

			for (size_t index = 0; index < volleyHits.size(); ++index)
			{
				if (index)
				{
					output << ", ";
				}

				Write_AttackHits(output, volleyHits[index]);
			}

			output << "]";
		}

		// 판단 2. 정의 종류에 해당하는 키만 쓴다. 다른 종류의 기본 필드를 섞지 않는 직렬화 규칙이다.
		// 게시 가능 여부는 이 함수 밖의 검증과 publisher에서 별도로 판단한다.
		if ("DURATION" == logic.strLogicType && !logic.strJudgementKind.empty())
		{
			output << ",\n      \"judgementKind\": \"" << CDataJson::Escape(logic.strJudgementKind) << "\"";

			if ("BINGO_BOARD" == logic.strJudgementKind)
			{
				output << ",\n      \"" << BINGO_ACTIVE_MODE_KEY << "\": \""
					   << CDataJson::Escape(logic.Bingo.strBingoActiveMode) << "\"";
				CDataFieldReader::Write_UnsignedFields(output, BINGO_FIELDS, logic.Bingo, "      ");
			}
			else if ("SHOWTIME_PLAYER_TARGETS" == logic.strJudgementKind)
			{
				output << ",\n      \"fixedSelectionGroupId\": \""
					   << CDataJson::Escape(logic.Tracking.strFixedSelectionGroupId)
					   << "\",\n      \"trackingPresentationOccurrenceId\": \""
					   << CDataJson::Escape(logic.Tracking.strTrackingPresentationOccurrenceId)
					   << "\",\n      \"spawnIntervalMs\": " << logic.Tracking.iSpawnIntervalMs
					   << ",\n      \"followSpeedScale\": " << logic.Tracking.fFollowSpeedScale;

				// 무작위 배치 집합이 있을 때만 간격·아레나 범위·anchor·배율을 함께 출력한다.
				// 이 직렬화가 무작위 배치를 생성하거나 실제 좌표를 결정하지 않는다.
				const auto& volleyOccurrences = logic.RandomVolley.*RandomVolleyFields::Occurrences.Member;

				if (!volleyOccurrences.empty())
				{
					output << ",\n      \"" << RandomVolleyFields::Occurrences.Key << "\": [";

					for (size_t set = 0; set < volleyOccurrences.size(); ++set)
					{
						output << (set ? ", [" : "[");

						const auto& ids = volleyOccurrences[set];

						for (size_t i = 0; i < ids.size(); ++i)
						{
							output << (i ? ", \"" : "\"") << CDataJson::Escape(ids[i]) << "\"";
						}

						output << "]";
					}

					output << "]";
					CDataFieldReader::Write_Fields(output, logic.RandomVolley, RandomVolleyFields::Fields, "      ");
				}
			}
			else if ("BOSS_RANDOM_TARGET" == logic.strJudgementKind)
			{
				output << ",\n      \"trackingPresentationOccurrenceId\": \""
					   << CDataJson::Escape(logic.Tracking.strTrackingPresentationOccurrenceId) << "\"";
			}
			else if ("BOSS_TRACK_TARGET" == logic.strJudgementKind)
			{
				// 판단 2-1. 회전만 하는 구간의 0 배율은 생략하여 기존 선택 필드 형식을 유지한다.
				if (logic.Tracking.fFollowSpeedScale != 0.0)
				{
					output << ",\n      \"followSpeedScale\": " << logic.Tracking.fFollowSpeedScale;
				}

				if (!logic.Bomb.strBombPresentationOccurrenceId.empty())
				{
					CDataFieldReader::Write_Fields(output, logic.Bomb, BombFields::Fields, "      ");
				}
			}

			else if ("CROSS_DIRECTION_CLONES" == logic.strJudgementKind)
			{
				output << ",\n      \"cloneEndStageId\": \"" << CDataJson::Escape(logic.Clones.strCloneEndStageId)
					   << "\",\n";
				output << "      \"summonOccurrenceId\": \""
					   << CDataJson::Escape(logic.PatternCompletion.strSummonOccurrenceId) << "\",\n";
				Write_TextList(output, "directionPatternIds", logic.Clones.DirectionPatternIds, "      ", true);
			}
			else if ("PATTERN_COMPLETION_COUNT" == logic.strJudgementKind)
			{
				output << ",\n      \"completionCount\": " << logic.PatternCompletion.iCompletionCount << ",\n";
				Write_TextList(output, "patternIds", logic.PatternCompletion.PatternIds, "      ", true);
			}
			else if ("ROULETTE_CARD_MATCH" == logic.strJudgementKind)
			{
				output << ",\n";
				Write_TextList(output, "regionIds", logic.Region.RegionIds, "      ", true);

				if (logic.Region.iSectorCount != 0u || !logic.Region.SectorSymbols.empty() ||
					!logic.Region.strWorldSequenceInstanceId.empty())
				{
					output << "      ,\"sectorCount\": " << logic.Region.iSectorCount << ",\n";
					Write_TextList(output, "sectorSymbols", logic.Region.SectorSymbols, "      ", true);
					output << "      ,\"centerX\": " << logic.Region.fCenterX
						   << ",\n      \"centerZ\": " << logic.Region.fCenterZ
						   << ",\n      \"outerRadiusM\": " << logic.Region.fOuterRadiusM
						   << ",\n      \"worldSequenceInstanceId\": \""
						   << CDataJson::Escape(logic.Region.strWorldSequenceInstanceId) << "\"";
				}
			}
			else if ("EXTERNAL_SIGNAL" == logic.strJudgementKind || "COUNTER_WINDOW" == logic.strJudgementKind)
			{
				output << ",\n      \"endsPatternOnSuccess\": "
					   << (logic.Judgement.bEndsPatternOnSuccess ? "true" : "false");
			}
			else if ("OBJECT_OVERLAP" == logic.strJudgementKind)
			{
				output << ",\n      \"targetWorldInstanceId\": \""
					   << CDataJson::Escape(logic.Attachment.strTargetWorldInstanceId)
					   << "\",\n      \"targetRadiusM\": " << logic.Attachment.fTargetRadiusM
					   << ",\n      \"insideOutcome\": \"" << logic.Judgement.strInsideOutcome << "\"";
			}
			else if ("AREA_OVERLAP" == logic.strJudgementKind)
			{
				output << ",\n      \"insideOutcome\": \"" << logic.Judgement.strInsideOutcome << "\"";

				if (logic.Contact.iRepeatIntervalMs)
				{
					output << ",\n      \"repeatIntervalMs\": " << logic.Contact.iRepeatIntervalMs;
				}
			}
			else if ("GAZE_REAL_BOSS" == logic.strJudgementKind)
			{
				output << ",\n      \"halfAngleDegrees\": " << logic.Region.fHalfAngleDegrees
					   << ",\n      \"maxDistanceM\": " << logic.Region.fMaxDistanceM
					   << ",\n      \"insideOutcome\": \"" << logic.Judgement.strInsideOutcome << "\"";

				if (logic.Judgement.bGazeDuringWindow)
				{
					output << ",\n      \"gazeDuringWindow\": true";
				}
			}
			else if ("POSE_INPUT" == logic.strJudgementKind)
			{
				output << ",\n      \"poseIndex\": " << logic.Judgement.iPoseIndex;
			}
			else if (
				"BINGO_COMPLETED_LINES" == logic.strJudgementKind || "INVULNERABILITY_ZONE" == logic.strJudgementKind)
			{
				output << ",\n      \"threshold\": " << logic.Judgement.iThreshold;
			}
			else if ("STAGGER_WINDOW" == logic.strJudgementKind)
			{
				output << ",\n      \"threshold\": " << logic.Judgement.iThreshold
					   << ",\n      \"shieldArcDegrees\": " << logic.Judgement.fShieldArcDegrees
					   << ",\n      \"endsPatternOnSuccess\": "
					   << (logic.Judgement.bEndsPatternOnSuccess ? "true" : "false")
					   << ",\n      \"normalYawOffsetDegrees\": " << logic.Judgement.fNormalYawOffsetDegrees;
			}
		}

		// RESULT는 공통 결과 종류·비율·기간·후속 패턴을 쓰고 종류별 선택 필드를 덧붙인다.
		// 피해량·밀치기·FEAR·잡기·World motion의 허용 조합은 호출 전 검증을 전제로 한다.
		else if ("RESULT" == logic.strLogicType && !logic.strOutcomeKind.empty())
		{
			output << ",\n      \"outcomeKind\": \"" << CDataJson::Escape(logic.strOutcomeKind) << "\""
				   << ",\n      \"percent\": " << logic.Outcome.iPercent
				   << ",\n      \"durationMs\": " << logic.Outcome.iDurationMs << ",\n      \"followupPatternId\": \""
				   << CDataJson::Escape(logic.Outcome.strFollowupPatternId) << "\"";

			if (logic.strOutcomeKind == "FIXED_DAMAGE")
			{
				output << ",\n      \"damageAmount\": " << logic.Outcome.iDamageAmount;
			}

			// 판단 2-2. 0이면 MARIO_ENTER 선택 필드를 생략하여 기존 저장 형식을 유지한다.
			if (logic.strOutcomeKind == "MARIO_ENTER" && logic.Outcome.iMarioEntryStage != 0u)
			{
				output << ",\n      \"marioStage\": " << logic.Outcome.iMarioEntryStage;
			}

			if ((logic.strOutcomeKind == "MAX_HP_PERCENT_DAMAGE" || logic.strOutcomeKind == "FIXED_DAMAGE") &&
				(logic.Push.fPushRangeM != 0.0 || logic.Push.fPushHeightM != 0.0 || logic.Push.iPushMs != 0u))
			{
				CDataFieldReader::Write_Field(output, logic.Push, PushFields::Range, "      ");
				CDataFieldReader::Write_Field(output, logic.Push, PushFields::Time, "      ");
			}

			if (logic.Push.strPushDirection != "AWAY_FROM_BOSS")
			{
				CDataFieldReader::Write_Field(output, logic.Push, PushFields::Direction, "      ");
			}

			if (logic.Push.bForcePush)
			{
				CDataFieldReader::Write_Field(output, logic.Push, PushFields::Force, "      ");
			}

			if (logic.Push.bPushCanLeaveArena)
			{
				CDataFieldReader::Write_Field(output, logic.Push, PushFields::LeaveArena, "      ");
			}

			if (logic.Push.fPushHeightM > 0.0)
			{
				CDataFieldReader::Write_Field(output, logic.Push, PushFields::Height, "      ");
			}

			if (logic.Push.bPushBallistic)
			{
				CDataFieldReader::Write_Field(output, logic.Push, PushFields::Ballistic, "      ");
			}

			if (logic.Push.fPushYawOffsetDegrees != 0.0)
			{
				CDataFieldReader::Write_Field(output, logic.Push, PushFields::Yaw, "      ");
			}

			if (logic.strOutcomeKind == "FEAR")
			{
				output << ",\n      \"sceneProfileId\": \"" << CDataJson::Escape(logic.Outcome.strSceneProfileId)
					   << "\",\n      \"effectResourceId\": \"" << CDataJson::Escape(logic.Outcome.strEffectResourceId)
					   << "\",\n      \"lightResourceId\": \"" << CDataJson::Escape(logic.Outcome.strLightResourceId)
					   << "\",\n      \"effectDelayMs\": " << logic.Outcome.iEffectDelayMs;
			}

			if (logic.strOutcomeKind == "FEAR" && !logic.Outcome.strSoundResourceId.empty())
			{
				output << ",\n      \"soundResourceId\": \"" << CDataJson::Escape(logic.Outcome.strSoundResourceId)
					   << "\"";
			}

			// 잡기 offset은 forward/up/right 순서로 기록한다. 접촉 motion 결과는 대상 배치별 motion ID 목록이며
			// 완료 신호 결과는 대상 Logic 배치와 선택 접촉 대상 ID를 기록한다.
			if (logic.strOutcomeKind == "CAPTURE_PLAYER")
			{
				output << ",\n      \"attachmentSlot\": \"" << CDataJson::Escape(logic.Attachment.strAttachmentSlot)
					   << "\",\n      \"gripLocalOffset\": {\"forwardM\": " << logic.Attachment.GripLocalOffset[0]
					   << ", \"upM\": " << logic.Attachment.GripLocalOffset[1]
					   << ", \"rightM\": " << logic.Attachment.GripLocalOffset[2] << "}";
			}

			if (logic.strOutcomeKind == "PLAY_WORLD_OBJECT_MOTION")
			{
				output << ",\n      \"targetWorldInstanceId\": \""
					   << CDataJson::Escape(logic.Attachment.strTargetWorldInstanceId)
					   << "\",\n      \"motionInstanceId\": \""
					   << CDataJson::Escape(logic.Attachment.strMotionInstanceId) << "\"";
			}

			if (logic.strOutcomeKind == "PLAY_CONTACT_WORLD_OBJECT_MOTION")
			{
				output << ",\n      \"contactMotions\": [";

				for (size_t i = 0; i < logic.Contact.ContactMotions.size(); ++i)
				{
					const auto& row = logic.Contact.ContactMotions[i];
					output << (i ? ", " : "") << "{\"targetWorldOccurrenceId\": \""
						   << CDataJson::Escape(row.strTargetWorldOccurrenceId) << "\", \"motionInstanceId\": \""
						   << CDataJson::Escape(row.strMotionInstanceId) << "\"}";
				}

				output << "]";
			}
			else if (logic.strOutcomeKind == "COMPLETE_LOGIC_WINDOW")
			{
				output << ",\n      \"targetLogicOccurrenceId\": \""
					   << CDataJson::Escape(logic.BossMovement.strTargetLogicOccurrenceId)
					   << "\",\n      \"contactTargetWorldOccurrenceId\": \""
					   << CDataJson::Escape(logic.Contact.strContactTargetWorldOccurrenceId) << "\"";
			}
		}

		// TRIGGER는 발생 종류와 필요한 전용 키를 쓴다. 생략 가능한 기본값은 조건에 따라 제외하며
		// 서버 판정·소환·이동이나 HUD 상태를 여기서 실행하지 않는다.
		if (logic.strLogicType == "TRIGGER" && !logic.strTriggerKind.empty())
		{
			output << ",\n      \"triggerKind\": \"" << logic.strTriggerKind << "\"";

			if (!logic.Contact.strColliderDamageContactRole.empty())
			{
				output << ",\n      \"colliderDamageContactRole\": \"" << logic.Contact.strColliderDamageContactRole
					   << "\"";
			}

			if (logic.strTriggerKind == "CARD_RAIN_SOLDIERS")
			{
				output << ",\n      \"soldierCounts\": [" << logic.Soldiers.SoldierCounts[0] << ", "
					   << logic.Soldiers.SoldierCounts[1] << ", " << logic.Soldiers.SoldierCounts[2] << "]"
					   << ",\n      \"spawnRadiusMinM\": " << logic.Soldiers.fSpawnRadiusMinM
					   << ",\n      \"spawnRadiusMaxM\": " << logic.Soldiers.fSpawnRadiusMaxM
					   << ",\n      \"soldierMaxHp\": " << logic.Soldiers.iSoldierMaxHp
					   << ",\n      \"soldierDamage\": " << logic.Soldiers.iSoldierDamage;
			}

			if (logic.strTriggerKind == "ENTER_AREA" && logic.Contact.bRearmOnExit)
			{
				output << ",\n      \"rearmOnExit\": true";
			}

			if (logic.Contact.iRepeatIntervalMs)
			{
				output << ",\n      \"repeatIntervalMs\": " << logic.Contact.iRepeatIntervalMs;
			}

			if (logic.strTriggerKind == "ENTER_AREA" && logic.Contact.bRepeatAfterKnockback)
			{
				output << ",\n      \"repeatAfterKnockback\": true";
			}

			if (logic.strTriggerKind == "ENTER_AREA" && logic.BossMovement.fBossChargeDistanceM != 0.0)
			{
				output << ",\n      \"bossChargeDistanceM\": " << logic.BossMovement.fBossChargeDistanceM;
			}

			if (logic.strTriggerKind == "ENTER_AREA" && logic.BossMovement.fChargeYawOffsetDegrees != 0.0)
			{
				output << ",\n      \"chargeYawOffsetDegrees\": " << logic.BossMovement.fChargeYawOffsetDegrees;
			}

			if (logic.strTriggerKind == "ALBION_AIRBORNE")
			{
				CDataFieldReader::Write_Fields(output, logic.Airborne, AirborneFields::Required, "      ");
				output << ",\n      \"teleportPosition\": [" << logic.BossMovement.TeleportPosition[0] << ", "
					   << logic.BossMovement.TeleportPosition[1] << ", " << logic.BossMovement.TeleportPosition[2]
					   << "]";

				if (logic.SelectedFlight.iSelectedFlightMs)
				{
					output << ",\n      \"selectedFlightMs\": " << logic.SelectedFlight.iSelectedFlightMs
						   << ",\n      \"selectedFlightArcHeightM\": "
						   << logic.SelectedFlight.fSelectedFlightArcHeightM
						   << ",\n      \"selectedFlightSourceOffset\": ["
						   << logic.SelectedFlight.SelectedFlightSourceOffset[0] << ", "
						   << logic.SelectedFlight.SelectedFlightSourceOffset[1] << ", "
						   << logic.SelectedFlight.SelectedFlightSourceOffset[2] << "]";
				}

				if (logic.Airborne.strAirborneTargetPositionPolicy != "APPEAR")
				{
					CDataFieldReader::Write_Field(output, logic.Airborne, AirborneFields::Policy, "      ");
				}

				if (!logic.SelectedFlight.strSelectedEffectGroupId.empty())
				{
					output << ",\n      \"selectedEffectGroupId\": \""
						   << CDataJson::Escape(logic.SelectedFlight.strSelectedEffectGroupId) << "\"";
				}
			}
			else if (logic.strTriggerKind == "ALBION_BLUE_CIRCLE")
			{
				output << ",\n      \"countPerPlayer\": " << logic.PlayerEffects.iCountPerPlayer
					   << ",\n      \"radiusM\": " << logic.PlayerEffects.fPlayerEffectRadiusM
					   << ",\n      \"effectLifetimeMs\": " << logic.PlayerEffects.iEffectLifetimeMs;

				if (logic.PlayerEffects.iArenaRandomCount != 0u)
				{
					output << ",\n      \"arenaRandomCount\": " << logic.PlayerEffects.iArenaRandomCount
						   << ",\n      \"arenaRandomRadiusM\": " << logic.PlayerEffects.fArenaRandomRadiusM
						   << ",\n      \"arenaHeightToleranceM\": " << logic.PlayerEffects.fArenaHeightToleranceM
						   << ",\n      \"arenaMinimumSpacingM\": " << logic.PlayerEffects.fArenaMinimumSpacingM;
				}

				if (logic.PlayerEffects.bRandomPlayerOnly)
				{
					output << ",\n      \"randomPlayerOnly\": true";
				}
			}

			// 판단 3. 접촉 대상은 World 배치 ID 목록으로, 카드 미로 입장은 순서가 있는 이펙트 배치 ID 목록으로 저장한다.
			else if (logic.strTriggerKind == "OBJECT_CONTACT")
			{
				output << ",\n";
				Write_TextList(
					output,
					"targetWorldOccurrenceIds",
					logic.BossMovement.TargetWorldOccurrenceIds,
					"      ",
					true);
				output << "      ,\"targetRadiusM\": " << logic.Attachment.fTargetRadiusM
					   << ",\n      \"contactPriority\": " << logic.Contact.iContactPriority;

				if (!logic.Contact.strContactGroupId.empty())
				{
					output << ",\n      \"contactGroupId\": \"" << CDataJson::Escape(logic.Contact.strContactGroupId)
						   << "\"";
				}
			}
			else if (logic.strTriggerKind == "CARD_MAZE_STAGE_PLAYERS")
			{
				output << ",\n";
				Write_TextList(
					output,
					"playerEntryEffectOccurrenceIds",
					logic.PlayerEffects.PlayerEntryEffectOccurrenceIds,
					"      ",
					true);
			}
			else if (logic.strTriggerKind == "HUD_ENTER")
			{
				output << ",\n      \"hudMode\": \"" << logic.BossMovement.strHudMode << "\"";
			}
			else if (
				logic.strTriggerKind == "CARD_MAZE_ENTER" ||
				((logic.strTriggerKind == "BOSS_TELEPORT_XZ" || logic.strTriggerKind == "BOSS_TELEPORT_GROUNDED") ||
				 logic.strTriggerKind == "BOSS_TELEPORT_FACE_CENTER" || logic.strTriggerKind == "MARIO_PHASE2_PLAYERS"))
			{
				output << ",\n      \"teleportPosition\": [" << logic.BossMovement.TeleportPosition[0] << ", "
					   << logic.BossMovement.TeleportPosition[1] << ", " << logic.BossMovement.TeleportPosition[2]
					   << "]";
			}
			else if (logic.strTriggerKind == "REAL_GAZE_TELEPORT")
			{
				output << ",\n      \"faceCenterYawOffsetDegrees\": " << logic.Clones.fFaceCenterYawOffsetDegrees;
				output << ",\n      \"teleportPosition\": [" << logic.BossMovement.TeleportPosition[0] << ", "
					   << logic.BossMovement.TeleportPosition[1] << ", " << logic.BossMovement.TeleportPosition[2]
					   << "]"
					   << ",\n      \"clonePatternId\": \"" << CDataJson::Escape(logic.Clones.strClonePatternId)
					   << "\",\n      \"clockHours\": [";

				for (size_t i = 0; i < logic.Clones.ClockHours.size(); ++i)
				{
					output << (i ? ", " : "") << logic.Clones.ClockHours[i];
				}

				output << "]";
			}
		}

		// 판단 4. 추적 투사체는 DURATION/TRIGGER 양쪽에서 같은 표현·속도·반경·수명 값을 기록한다.
		// 선택 카드 기호, 0이 아닌 회당 개수, 양수 최대 거리는 해당 값이 있을 때만 추가한다.
		if (Kouku_LogicHasPursuitPolicy(logic))
		{
			output << ",\n      \"visualIds\": [";

			for (size_t i = 0; i < logic.Pursuit.PursuitVisualIds.size(); ++i)
			{
				output << (i ? ", \"" : "\"") << CDataJson::Escape(logic.Pursuit.PursuitVisualIds[i]) << "\"";
			}

			output << "]";

			if (!logic.Pursuit.PursuitCardSymbols.empty())
			{
				output << ",\n      \"cardSymbols\": [";

				for (size_t i = 0; i < logic.Pursuit.PursuitCardSymbols.size(); ++i)
				{
					output << (i ? ", \"" : "\"") << CDataJson::Escape(logic.Pursuit.PursuitCardSymbols[i]) << "\"";
				}

				output << "]";
			}

			output << ",\n      \"contactVisualId\": \"" << CDataJson::Escape(logic.Pursuit.strContactVisualId)
				   << "\",\n      \"speedMps\": " << logic.Pursuit.fPursuitSpeedMps
				   << ",\n      \"contactRadiusM\": " << logic.Pursuit.fContactRadiusM
				   << ",\n      \"spawnRadiusM\": " << logic.Pursuit.fSpawnRadiusM
				   << ",\n      \"lifetimeMs\": " << logic.Pursuit.iPursuitLifetimeMs
				   << ",\n      \"spawnIntervalMs\": " << logic.Tracking.iSpawnIntervalMs
				   << ",\n      \"homing\": " << (logic.Pursuit.bPursuitHoming ? "true" : "false");

			if (logic.Pursuit.iCountPerWave)
			{
				output << ",\n      \"countPerWave\": " << logic.Pursuit.iCountPerWave;
			}

			if (logic.Pursuit.fPursuitMaxDistanceM > 0.0)
			{
				output << ",\n      \"maxDistanceM\": " << logic.Pursuit.fPursuitMaxDistanceM;
			}
		}

		output << "\n    }" << (logicIndex + 1u < document.Logics.size() ? "," : "") << "\n";
	}
}

// 호출 위치 · CKoukuCompositionParser::Write_Document
void CKoukuCompositionParser::Write_SummonResources(
	ostringstream& output, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document)
{
	// 판단 1. Summon 정의를 독립 목록으로 쓴다. 종류가 있을 때만 방향 패턴과 종료 단계를 기록하고
	// 명시 실체 패턴이 비어 있으면 그 선택 키를 생략한다.
	output << "  ],\n  \"summons\": [\n";

	for (size_t summonIndex = 0u; summonIndex < document.Summons.size(); ++summonIndex)
	{
		const KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION& summon = document.Summons[summonIndex];
		output << "    {\n"
			   << "      \"summonId\": \"" << CDataJson::Escape(summon.strSummonId) << "\",\n"
			   << "      \"displayName\": \"" << CDataJson::Escape(summon.strDisplayName) << "\"";

		if (summon.strSummonKind == "REAL_GAZE_CLONES")
		{
			output << ",\n      \"summonKind\": \"REAL_GAZE_CLONES\",\n      \"sourceLogicId\": \""
				   << CDataJson::Escape(summon.strSourceLogicId) << "\"";

			if (summon.bRandomRealSlot)
			{
				output << ",\n      \"randomRealSlot\": true";
			}
		}
		else if (summon.strSummonKind == "CROSS_DIRECTION_CLONES")
		{
			output << ",\n      \"summonKind\": \"" << CDataJson::Escape(summon.strSummonKind)
				   << "\",\n      \"cloneEndStageId\": \"" << CDataJson::Escape(summon.strCloneEndStageId) << "\",\n";
			Write_TextList(output, "directionPatternIds", summon.DirectionPatternIds, "      ", true);

			if (!summon.strRealPatternId.empty())
			{
				output << ",\n      \"realPatternId\": \"" << CDataJson::Escape(summon.strRealPatternId) << "\"";
			}
		}

		output << "\n    }" << (summonIndex + 1u < document.Summons.size() ? "," : "") << "\n";
	}
}

// 호출 위치 · CKoukuCompositionParser::Write_Document
void CKoukuCompositionParser::Write_WorldResources(
	ostringstream& output, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document)
{
	// World 정의에는 시퀀스 ID와 anchor/위치 보정·동반 이펙트 참조를 쓴다.
	// objectResourceId는 비어 있지 않을 때만 기록하며 시퀀스 본문을 복제하지 않는다.
	output << "  ],\n  \"worlds\": [\n";

	for (size_t worldIndex = 0u; worldIndex < document.Worlds.size(); ++worldIndex)
	{
		const KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION& world = document.Worlds[worldIndex];
		output << "    {\n"
			   << "      \"worldId\": \"" << CDataJson::Escape(world.strWorldId) << "\",\n"
			   << "      \"displayName\": \"" << CDataJson::Escape(world.strDisplayName) << "\",\n"
			   << "      \"sequenceInstanceId\": \"" << CDataJson::Escape(world.strSequenceInstanceId) << "\",\n"
			   << (world.strObjectResourceId.empty()
					   ? string{}
					   : "      \"objectResourceId\": \"" + CDataJson::Escape(world.strObjectResourceId) + "\",\n")
			   << "      \"positionOffset\": [" << world.PositionOffset[0] << ", " << world.PositionOffset[1] << ", "
			   << world.PositionOffset[2] << "],\n"
			   << "      \"anchorKind\": \"" << CDataJson::Escape(world.strAnchorKind) << "\",\n"
			   << "      \"anchorPosition\": [" << world.AnchorPosition[0] << ", " << world.AnchorPosition[1] << ", "
			   << world.AnchorPosition[2] << "],\n"
			   << "      \"companionEffectResourceId\": \"" << CDataJson::Escape(world.strCompanionEffectResourceId)
			   << "\"\n"
			   << "    }" << (worldIndex + 1u < document.Worlds.size() ? "," : "") << "\n";
	}
}

// 호출 위치 · CKoukuCompositionParser::Write_Document
void CKoukuCompositionParser::Write_SceneProfileResources(
	ostringstream& output, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document)
{
	// Scene Profile 정의의 저작 ID와 렌더링 profile ID를 연결해 저장한다. 렌더링 옵션 값 자체는 이 목록이 소유하지 않는다.
	output << "  ],\n  \"sceneProfiles\": [\n";

	for (size_t profileIndex = 0u; profileIndex < document.SceneProfiles.size(); ++profileIndex)
	{
		const KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_DEFINITION& profile = document.SceneProfiles[profileIndex];
		output << "    {\n"
			   << "      \"sceneProfileId\": \"" << CDataJson::Escape(profile.strSceneProfileId) << "\",\n"
			   << "      \"displayName\": \"" << CDataJson::Escape(profile.strDisplayName) << "\",\n"
			   << "      \"renderingProfileId\": \"" << CDataJson::Escape(profile.strRenderingProfileId) << "\"\n"
			   << "    }" << (profileIndex + 1u < document.SceneProfiles.size() ? "," : "") << "\n";
	}
}

// 호출 위치 · CKoukuCompositionParser::Write_Document
void CKoukuCompositionParser::Write_PresentationResources(
	ostringstream& output, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document)
{
	// 판단 1. 표현 리소스는 공통 asset/종류/수치 필드를 기록한다. 자막 문자열은 SUBTITLE에만 쓰고
	// innerRadiusM은 값이 양수일 때만 추가한다.
	output << "  ],\n  \"nextPresentationResourceOrdinal\": " << document.iNextPresentationResourceOrdinal
		   << ",\n  \"presentationResources\": [\n";

	for (size_t i = 0u; i < document.PresentationResources.size(); ++i)
	{
		const auto& row = document.PresentationResources[i];
		output << "    {\"resourceId\": \"" << CDataJson::Escape(row.strResourceId) << "\", \"displayName\": \""
			   << CDataJson::Escape(row.strDisplayName) << "\", \"defaultAnchorKind\": \""
			   << CDataJson::Escape(row.strDefaultAnchorKind) << "\", \"kind\": \""
			   << KoukuCompositionCodec::Presentation_KindName(row.eKind) << "\", \"assetId\": \""
			   << CDataJson::Escape(row.strAssetId) << "\", \"soundEvent\": \"" << CDataJson::Escape(row.strSoundEvent)
			   << "\", \"resourceKind\": \"" << CDataJson::Escape(row.strResourceKind) << "\", \"elementId\": \""
			   << CDataJson::Escape(row.strElementId) << "\", \"durationMs\": " << row.iDurationMs << ", \"shape\": \""
			   << CDataJson::Escape(row.Collider.strShape) << "\", \"colliderKind\": \""
			   << CDataJson::Escape(row.Collider.strColliderKind) << "\", \"halfExtents\": ";
		Write_PresentationVector(output, row.Collider.HalfExtents);

		if (row.eKind == KOUKU_SAYDON_PRESENTATION_KIND::SUBTITLE)
		{
			output << ", \"subtitleText\": \"" << CDataJson::Escape(row.strSubtitleText)
				   << "\", \"subtitlePosition\": \"" << CDataJson::Escape(row.strSubtitlePosition) << "\"";
		}

		if (row.Collider.fInnerRadiusM > 0.0)
		{
			output << ", \"innerRadiusM\": " << row.Collider.fInnerRadiusM;
		}

		output << ", \"radiusM\": " << row.Collider.fRadiusM
			   << ", \"halfAngleDegrees\": " << row.Collider.fHalfAngleDegrees << '}'
			   << (i + 1u < document.PresentationResources.size() ? "," : "") << '\n';
	}
}

// 호출 위치 · CKoukuCompositionParser::Write_Document
void CKoukuCompositionParser::Write_Patterns(ostringstream& output, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document)
{
	output << "  ],\n  \"patterns\": [\n";

	for (size_t patternIndex = 0u; patternIndex < document.Patterns.size(); ++patternIndex)
	{
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern = document.Patterns[patternIndex];

		// 판단 1. 격리된 패턴은 편집 화면용 임시 ID나 DRAFT 값으로 재작성하지 않고 strPreservedJson을 그대로 출력한다.
		// 이 문자열의 유효성은 앞선 파싱/검증이 보장해야 하며 이 분기에서 다시 파싱하지 않는다.
		if (!pattern.strLoadError.empty())
		{
			output << "    " << pattern.strPreservedJson << (patternIndex + 1u < document.Patterns.size() ? "," : "")
				   << "\n";
			continue;
		}

		output << "    {\n"
			   << "      \"patternId\": \"" << CDataJson::Escape(pattern.strPatternId) << "\",\n"
			   << "      \"actorProfileId\": \"" << CDataJson::Escape(pattern.strActorProfileId) << "\",\n"
			   << "      \"gateId\": \"" << CDataJson::Escape(pattern.strGateId) << "\",\n"
			   << "      \"targetBossPlacementId\": \"" << CDataJson::Escape(pattern.strTargetBossPlacementId)
			   << "\",\n";

		if (!pattern.strFolderId.empty())
		{
			output << "      \"folderId\": \"" << CDataJson::Escape(pattern.strFolderId) << "\",\n";
		}

		if (pattern.iDurationMs)
		{
			output << "      \"durationMs\": " << pattern.iDurationMs << ",\n";
		}

		if (pattern.bPlayChildrenSequentially)
		{
			output << "      \"playChildrenSequentially\": true,\n";
		}

		if (!pattern.strLoopStartPatternOccurrenceId.empty())
		{
			output << "      \"loopStartPatternOccurrenceId\": \""
				   << CDataJson::Escape(pattern.strLoopStartPatternOccurrenceId) << "\",\n";
		}

		if (!pattern.TimelineSelectionGroups.empty() || pattern.iNextTimelineSelectionGroupOrdinal != 1u)
		{
			output << "      \"nextTimelineSelectionGroupOrdinal\": " << pattern.iNextTimelineSelectionGroupOrdinal
				   << ",\n      \"timelineSelectionGroups\": [";

			for (size_t index = 0; index < pattern.TimelineSelectionGroups.size(); ++index)
			{
				const auto& group = pattern.TimelineSelectionGroups[index];
				output << (index ? ", " : "") << "{\"groupId\": \"" << CDataJson::Escape(group.strGroupId)
					   << "\", \"occurrenceIds\": [";

				for (size_t member = 0; member < group.OccurrenceIds.size(); ++member)
				{
					output << (member ? ", " : "") << "\"" << CDataJson::Escape(group.OccurrenceIds[member]) << "\"";
				}

				output << "]}";
			}

			output << "],\n";
		}

		// 판단 2. 아래 occurrence 목록은 재사용 정의의 ID와 패턴 기준 배치 값을 저장한다. 목록 index를 저장 identity로 쓰지 않는다.
		if (!pattern.PatternOccurrences.empty() || pattern.iNextPatternOccurrenceOrdinal != 1u)
		{
			output << "      \"nextPatternOccurrenceOrdinal\": " << pattern.iNextPatternOccurrenceOrdinal
				   << ",\n      \"patternOccurrences\": [";

			for (size_t i = 0; i < pattern.PatternOccurrences.size(); ++i)
			{
				const auto& row = pattern.PatternOccurrences[i];
				output << "{\"occurrenceId\": \"" << CDataJson::Escape(row.strOccurrenceId) << "\", \"patternId\": \""
					   << CDataJson::Escape(row.strPatternId) << "\", \"startMs\": " << row.iStartMs
					   << ", \"durationMs\": " << row.iDurationMs
					   << ", \"repeat\": " << (row.bRepeat ? "true" : "false") << "}"
					   << (i + 1 < pattern.PatternOccurrences.size() ? ", " : "");
			}

			output << "],\n";
		}

		output << "      \"displayName\": \"" << CDataJson::Escape(pattern.strDisplayName) << "\",\n"
			   << "      \"authoringStatus\": \"" << CDataJson::Escape(pattern.strAuthoringStatus) << "\",\n"
			   << "      \"category\": \"" << CDataJson::Escape(pattern.strCategory) << "\",\n"
			   << "      \"nextStageOrdinal\": " << pattern.iNextStageOrdinal << ",\n"
			   << "      \"nextAnimationOrdinal\": " << pattern.iNextAnimationOrdinal << ",\n"
			   << "      \"nextLogicOccurrenceOrdinal\": " << pattern.iNextLogicOccurrenceOrdinal << ",\n"
			   << "      \"nextSummonOccurrenceOrdinal\": " << pattern.iNextSummonOccurrenceOrdinal << ",\n"
			   << "      \"nextWorldOccurrenceOrdinal\": " << pattern.iNextWorldOccurrenceOrdinal << ",\n"
			   << "      \"nextSceneProfileOccurrenceOrdinal\": " << pattern.iNextSceneProfileOccurrenceOrdinal << ",\n"
			   << "      \"stages\": [\n";

		// 판단 3. stage와 애니메이션 배치를 입력 배열 순서대로 쓴다. 원본 참조 ID와 재생 시각/속도는 저장하지만
		// 실행에서 파생한 blend window는 저장 목록에 넣지 않는다.
		for (size_t stageIndex = 0u; stageIndex < pattern.Stages.size(); ++stageIndex)
		{
			const KOUKU_SAYDON_COMPOSITION_STAGE& stage = pattern.Stages[stageIndex];
			output << "        {\n"
				   << "          \"stageId\": \"" << CDataJson::Escape(stage.strStageId) << "\",\n"
				   << "          \"actionId\": \"" << CDataJson::Escape(stage.strActionId) << "\",\n"
				   << "          \"stageKind\": \"" << CDataJson::Escape(stage.strStageKind) << "\",\n"
				   << "          \"durationMs\": " << stage.iDurationMs << ",\n";

			if (stage.bRetargetOnEnter)
			{
				output << "          \"retargetOnEnter\": true,\n";
			}

			if (stage.RetargetTarget)
			{
				output << "          \"retargetTarget\": \"" << CDataJson::Escape(*stage.RetargetTarget) << "\",\n";
			}

			output << "          \"animationOccurrences\": [\n";

			for (size_t occurrenceIndex = 0u; occurrenceIndex < stage.AnimationOccurrences.size(); ++occurrenceIndex)
			{
				const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& occurrence =
					stage.AnimationOccurrences[occurrenceIndex];

				output << "            {\n"
					   << "              \"occurrenceId\": \"" << CDataJson::Escape(occurrence.strOccurrenceId)
					   << "\",\n"
					   << "              \"profileId\": \"" << CDataJson::Escape(occurrence.strProfileId) << "\",\n"
					   << "              \"sourceActionId\": " << occurrence.iSourceActionId << ",\n"
					   << "              \"sourceStageId\": \"" << CDataJson::Escape(occurrence.strSourceStageId)
					   << "\",\n"
					   << "              \"sourceSlotId\": \"" << CDataJson::Escape(occurrence.strSourceSlotId)
					   << "\",\n"
					   << "              \"referenceRevision\": \""
					   << CDataJson::Escape(occurrence.strReferenceRevision) << "\",\n"
					   << "              \"runtimeClip\": \"" << CDataJson::Escape(occurrence.strRuntimeClip) << "\",\n"
					   << "              \"startOffsetMs\": " << occurrence.iStartOffsetMs << ",\n"
					   << "              \"sourceStartMs\": " << occurrence.iSourceStartMs << ",\n"
					   << (occurrence.iSourceEndMs
							   ? "              \"sourceEndMs\": " + std::to_string(occurrence.iSourceEndMs) + ",\n"
							   : "")
					   << "              \"playMs\": " << occurrence.iPlayMs << ",\n"
					   << (occurrence.iBlendInMs
							   ? "              \"blendInMs\": " + std::to_string(occurrence.iBlendInMs) + ",\n"
							   : "")
					   << "              \"playRate\": " << static_cast<double>(occurrence.fPlayRate) << ",\n"
					   << "              \"endPolicy\": \"" << CDataJson::Escape(occurrence.strEndPolicy) << "\"\n"
					   << "            }" << (occurrenceIndex + 1u < stage.AnimationOccurrences.size() ? "," : "")
					   << "\n";
			}

			output << "          ]\n        }" << (stageIndex + 1u < pattern.Stages.size() ? "," : "") << "\n";
		}

		// Logic 배치는 enabled를 항상 기록하고 선택 도착 정보와 hold 참조를 덧붙인다.
		// 결과 슬롯은 이전 단일 키 대신 성공/실패/timeout 목록 세 개로 저장한다.
		output << "      ],\n      \"logicOccurrences\": [\n";

		for (size_t boxIndex = 0u; boxIndex < pattern.LogicOccurrences.size(); ++boxIndex)
		{
			const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE& box = pattern.LogicOccurrences[boxIndex];
			output << "        {\n"
				   << "          \"occurrenceId\": \"" << CDataJson::Escape(box.strOccurrenceId) << "\",\n"
				   << "          \"logicId\": \"" << CDataJson::Escape(box.strLogicId) << "\",\n"
				   << "          \"startMs\": " << box.iStartMs << ",\n"
				   << "          \"durationMs\": " << box.iDurationMs << ",\n";
			output << "          \"enabled\": " << (box.bEnabled ? "true" : "false") << ",\n";

			if (box.RoomPlayerArrival)
			{
				output << "          \"roomPlayerArrival\": { \"playerSlot\": " << box.RoomPlayerArrival->iPlayerSlot
					   << ", \"position\": ";
				Write_PresentationVector(output, box.RoomPlayerArrival->Position);
				output << " },\n";
			}

			if (!box.strHoldLogicOccurrenceId.empty())
			{
				output << "          \"holdLogicOccurrenceId\": \"" << CDataJson::Escape(box.strHoldLogicOccurrenceId)
					   << "\",\n";
			}

			Write_TextList(output, "onSuccessLogicIds", box.OnSuccessLogicIds, "          ", false);
			Write_TextList(output, "onFailLogicIds", box.OnFailLogicIds, "          ", false);
			Write_TextList(output, "onTimeoutLogicIds", box.OnTimeoutLogicIds, "          ", true);
			output << "        }" << (boxIndex + 1u < pattern.LogicOccurrences.size() ? "," : "") << "\n";
		}

		// Summon 배치는 선택 자식 spawn 목록을 보존한다. 기본 BOSS anchor는 키를 생략하고
		// 다른 anchor만 명시하며 위치와 yaw를 함께 쓴다.
		output << "      ],\n      \"summonOccurrences\": [\n";

		for (size_t boxIndex = 0u; boxIndex < pattern.SummonOccurrences.size(); ++boxIndex)
		{
			const KOUKU_SAYDON_COMPOSITION_SUMMON_OCCURRENCE& box = pattern.SummonOccurrences[boxIndex];
			output << "        {\n"
				   << "          \"occurrenceId\": \"" << CDataJson::Escape(box.strOccurrenceId) << "\",\n"
				   << "          \"summonId\": \"" << CDataJson::Escape(box.strSummonId) << "\",\n"
				   << "          \"startMs\": " << box.iStartMs << ",\n"
				   << "          \"durationMs\": " << box.iDurationMs;

			if (!box.PatternSpawns.empty())
			{
				output << ",\n          \"patternSpawns\": [";

				for (size_t spawnIndex = 0u; spawnIndex < box.PatternSpawns.size(); ++spawnIndex)
				{
					const auto& spawn = box.PatternSpawns[spawnIndex];

					if (spawnIndex)
					{
						output << ",";
					}

					output << "\n            { \"spawnId\": \"" << CDataJson::Escape(spawn.strSpawnId)
						   << "\", \"patternId\": \"" << CDataJson::Escape(spawn.strPatternId)
						   << "\", \"positionOffset\": ";
					Write_PresentationVector(output, spawn.PositionOffset);

					if (spawn.strAnchorKind != "BOSS")
					{
						output << ", \"anchorKind\": \"" << CDataJson::Escape(spawn.strAnchorKind) << "\"";
					}

					output << ", \"yawOffsetDegrees\": " << spawn.fYawOffsetDegrees << " }";
				}

				output << "\n          ]";
			}

			output << "\n        }" << (boxIndex + 1u < pattern.SummonOccurrences.size() ? "," : "") << "\n";
		}

		// World 배치는 재생 속도와 선택 placement의 위치·회전·배율을 기록한다.
		// 이 값은 시퀀스 인스턴스 배치용이며 원본 World 파일을 수정하지 않는다.
		output << "      ],\n      \"worldOccurrences\": [\n";

		for (size_t boxIndex = 0u; boxIndex < pattern.WorldOccurrences.size(); ++boxIndex)
		{
			const KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE& box = pattern.WorldOccurrences[boxIndex];
			output << "        {\n"
				   << "          \"occurrenceId\": \"" << CDataJson::Escape(box.strOccurrenceId) << "\",\n"
				   << "          \"worldId\": \"" << CDataJson::Escape(box.strWorldId) << "\",\n"
				   << "          \"startMs\": " << box.iStartMs << ",\n"
				   << "          \"durationMs\": " << box.iDurationMs << ",\n"
				   << "          \"playbackSpeed\": " << static_cast<double>(box.fPlaybackSpeed);

			if (box.Placement)
			{
				output << ",\n          \"placement\": { \"position\": ";
				Write_PresentationVector(output, box.Placement->Position);
				output << ", \"rotationDegrees\": ";
				Write_PresentationVector(output, box.Placement->RotationDegrees);
				output << ", \"scale\": ";
				Write_PresentationVector(output, box.Placement->Scale);
				output << " }";
			}

			output << "\n        }" << (boxIndex + 1u < pattern.WorldOccurrences.size() ? "," : "") << "\n";
		}

		// Scene Profile 배치의 ID·시간 구간·blendMs를 순서대로 기록한다.
		output << "      ],\n      \"sceneProfileOccurrences\": [\n";

		for (size_t boxIndex = 0u; boxIndex < pattern.SceneProfileOccurrences.size(); ++boxIndex)
		{
			const KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_OCCURRENCE& box = pattern.SceneProfileOccurrences[boxIndex];
			output << "        {\n"
				   << "          \"occurrenceId\": \"" << CDataJson::Escape(box.strOccurrenceId) << "\",\n"
				   << "          \"sceneProfileId\": \"" << CDataJson::Escape(box.strSceneProfileId) << "\",\n"
				   << "          \"startMs\": " << box.iStartMs << ",\n"
				   << "          \"durationMs\": " << box.iDurationMs << ",\n"
				   << "          \"blendMs\": " << box.iBlendMs << "\n"
				   << "        }" << (boxIndex + 1u < pattern.SceneProfileOccurrences.size() ? "," : "") << "\n";
		}

		// spawn reset은 항상 쓰고 기본 1이 아닌 root scale, 선택 Boss Motion·yaw만 추가한다.
		// Boss Motion 키의 저장 순서는 입력 그대로이며 여기서 재표본화하거나 정렬하지 않는다.
		output << "      ],\n      \"resetBossToSpawn\": " << (pattern.bResetBossToSpawn ? "true" : "false");

		if (pattern.bEnterCombatOnFinish)
		{
			output << ",\n      \"enterCombatOnFinish\": true";
		}

		if (pattern.fAnimationRootVerticalScale != 1.0)
		{
			output << ",\n      \"animationRootVerticalScale\": " << pattern.fAnimationRootVerticalScale;
		}

		if (pattern.fAnimationRootHorizontalScale != 1.0)
		{
			output << ",\n      \"animationRootHorizontalScale\": " << pattern.fAnimationRootHorizontalScale;
		}

		if (pattern.BossMotion)
		{
			const auto& motion = *pattern.BossMotion;
			output << ",\n      \"bossMotion\": {\"startMs\": " << motion.iStartMs << ", \"endMs\": " << motion.iEndMs
				   << ", \"startPosition\": ";
			Write_PresentationVector(output, motion.StartPosition);
			output << ", \"endPosition\": ";
			Write_PresentationVector(output, motion.EndPosition);
			output << ", \"yawDegrees\": " << motion.fYawDegrees;

			if (!motion.Keys.empty())
			{
				output << ", \"keys\": [";

				for (size_t i = 0u; i < motion.Keys.size(); ++i)
				{
					output << (i ? ", " : "") << "{\"timeMs\": " << motion.Keys[i].iTimeMs << ", \"position\": ";
					Write_PresentationVector(output, motion.Keys[i].Position);
					output << "}";
				}

				output << "]";
			}

			output << "}";
		}

		if (pattern.ResetBossYawDegrees)
		{
			output << ",\n      \"resetBossYawDegrees\": " << *pattern.ResetBossYawDegrees;
		}

		// 패턴의 표현 배치는 공통 TRS·시간·재질/소리·부착 값을 기록한다.
		// Collider 종료값, 이펙트 원본 시간 키와 선택 World/그룹 연결은 각 생략 조건을 유지한다.
		output << ",\n      \"nextPresentationOccurrenceOrdinal\": " << pattern.iNextPresentationOccurrenceOrdinal
			   << ",\n      \"presentationOccurrences\": [\n";

		for (size_t i = 0u; i < pattern.PresentationOccurrences.size(); ++i)
		{
			const auto& row = pattern.PresentationOccurrences[i];
			output << "        {\"occurrenceId\": \"" << CDataJson::Escape(row.strOccurrenceId)
				   << "\", \"resourceId\": \"" << CDataJson::Escape(row.strResourceId)
				   << "\", \"startMs\": " << row.iStartMs << ", \"durationMs\": " << row.iDurationMs
				   << ", \"positionOffset\": ";
			Write_PresentationVector(output, row.Transform.PositionOffset);
			output << ", \"rotationDegrees\": ";
			Write_PresentationVector(output, row.Transform.RotationDegrees);
			output << ", \"scale\": ";
			Write_PresentationVector(output, row.Transform.Scale);

			if (row.ColliderMotion.strColliderMotion == "LINEAR" ||
				row.ColliderMotion.ColliderEndPositionOffset != array<double, 3u>{} ||
				row.ColliderMotion.ColliderEndScale != array<double, 3u>{1.0, 1.0, 1.0})
			{
				output << ", \"colliderMotion\": \"" << row.ColliderMotion.strColliderMotion
					   << "\", \"colliderEndPositionOffset\": ";
				Write_PresentationVector(output, row.ColliderMotion.ColliderEndPositionOffset);
				output << ", \"colliderEndScale\": ";
				Write_PresentationVector(output, row.ColliderMotion.ColliderEndScale);
			}

			if (!row.Anchor.strAnchorPresentationOccurrenceId.empty())
			{
				output << ", \"anchorPresentationOccurrenceId\": \""
					   << CDataJson::Escape(row.Anchor.strAnchorPresentationOccurrenceId) << "\"";
			}

			if (row.Effect.iEffectSourceStartMs)
			{
				output << ", \"effectSourceStartMs\": " << row.Effect.iEffectSourceStartMs;
			}

			if (!row.Effect.EffectSourceTimeKeys.empty())
			{
				output << ", \"effectSourceTimeKeys\": [";

				for (size_t i = 0; i < row.Effect.EffectSourceTimeKeys.size(); ++i)
				{
					if (i)
					{
						output << ", ";
					}

					output << "{\"timeMs\": " << row.Effect.EffectSourceTimeKeys[i][0]
						   << ", \"sourceMs\": " << row.Effect.EffectSourceTimeKeys[i][1] << '}';
				}

				output << ']';
			}

			if (row.Effect.bFitEffectToDuration)
			{
				output << ", \"fitEffectToDuration\": true";
			}

			if (row.Effect.bLoopEffectToDuration)
			{
				output << ", \"loopEffectToDuration\": true";
			}

			output << ", \"fadeInMs\": " << row.Effect.iFadeInMs << ", \"fadeOutMs\": " << row.Effect.iFadeOutMs
				   << ", \"dissolveStart\": " << row.Effect.fDissolveStart
				   << ", \"dissolveEnd\": " << row.Effect.fDissolveEnd
				   << ", \"brightnessMultiplier\": " << row.Effect.fBrightnessMultiplier
				   << ", \"volume\": " << row.Sound.fVolume
				   << ", \"soundSourceStartMs\": " << row.Sound.iSoundSourceStartMs
				   << ", \"followBoss\": " << (row.Anchor.bFollowBoss ? "true" : "false")
				   << ", \"debugRender\": " << (row.bDebugRender ? "true" : "false") << ", \"bone\": \""
				   << CDataJson::Escape(row.Anchor.strBone) << "\", \"boneTarget\": \"" << row.Anchor.strBoneTarget
				   << "\", \"regionId\": \"" << CDataJson::Escape(row.Card.strRegionId) << "\", \"cardSymbol\": \""
				   << CDataJson::Escape(row.Card.strCardSymbol) << "\", \"cardColor\": \""
				   << CDataJson::Escape(row.Card.strCardColor) << "\", \"anchorKind\": \""
				   << CDataJson::Escape(row.Anchor.strAnchorKind) << "\", \"worldId\": \""
				   << CDataJson::Escape(row.Anchor.strWorldId) << "\", \"logicOccurrenceId\": \""
				   << CDataJson::Escape(row.Anchor.strLogicOccurrenceId) << "\", \"worldOccurrenceId\": \""
				   << CDataJson::Escape(row.Anchor.strWorldOccurrenceId) << "\""
				   << (!row.Anchor.strWorldEffectTrackId.empty()
						   ? ", \"worldEffectTrackId\": \"" + CDataJson::Escape(row.Anchor.strWorldEffectTrackId) + "\""
						   : string{})
				   << (0u != row.Anchor.iWorldEmissionIndex
						   ? ", \"worldEmissionIndex\": " + std::to_string(row.Anchor.iWorldEmissionIndex)
						   : string{})
				   << (!row.strSelectionGroupId.empty()
						   ? ", \"selectionGroupId\": \"" + CDataJson::Escape(row.strSelectionGroupId) + "\""
						   : string{})
				   << (row.Anchor.strBoneRotation != "TARGET_YAW"
						   ? ", \"boneRotation\": \"" + CDataJson::Escape(row.Anchor.strBoneRotation) + "\""
						   : string{})
				   << "}" << (i + 1u < pattern.PresentationOccurrences.size() ? "," : "") << '\n';
		}

		output << "      ]\n    }" << (patternIndex + 1u < document.Patterns.size() ? "," : "") << "\n";
	}
}

// 호출 위치 · CKoukuCompositionParser::Write_Document
void CKoukuCompositionParser::Write_Folders(ostringstream& output, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document)
{
	// 판단 1. 폴더도 오류 행이면 보존 JSON을 그대로 쓰고 정상 행만 ID·관문·표시 이름·선택 timeline 참조로 직렬화한다.
	output << "  ],\n  \"folders\": [\n";

	for (size_t i = 0; i < document.Folders.size(); ++i)
	{
		const auto& folder = document.Folders[i];

		if (!folder.strLoadError.empty())
		{
			output << folder.strPreservedJson;
		}
		else
		{
			output << "    {\"folderId\": \"" << CDataJson::Escape(folder.strFolderId) << "\", \"gateId\": \""
				   << CDataJson::Escape(folder.strGateId) << "\", \"displayName\": \""
				   << CDataJson::Escape(folder.strDisplayName) << "\"";

			if (!folder.strTimelinePatternId.empty())
			{
				output << ", \"timelinePatternId\": \"" << CDataJson::Escape(folder.strTimelinePatternId) << "\"";
			}

			output << "}";
		}

		output << (i + 1 < document.Folders.size() ? "," : "") << '\n';
	}
}

// 호출 위치 · CKoukuCompositionParser::Write_Document
void CKoukuCompositionParser::Write_Bundles(ostringstream& output, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document)
{
	// 판단 1. Bundle의 오류 행은 보존 JSON으로 출력한다. 정상 Bundle은 멤버·Scene Profile·표현 배치를
	// 각각의 저장 순서대로 쓰며 런타임으로 펼친 자식 패턴을 여기에 추가하지 않는다.
	output << "  ],\n  \"bundles\": [\n";

	for (size_t i = 0; i < document.Bundles.size(); ++i)
	{
		const auto& bundle = document.Bundles[i];

		if (!bundle.strLoadError.empty())
		{
			output << bundle.strPreservedJson;
		}
		else
		{
			output << "    {\"bundleId\": \"" << CDataJson::Escape(bundle.strBundleId) << "\", \"gateId\": \""
				   << CDataJson::Escape(bundle.strGateId) << "\", \"folderId\": \""
				   << CDataJson::Escape(bundle.strFolderId) << "\", \"displayName\": \""
				   << CDataJson::Escape(bundle.strDisplayName) << "\", \"authoringStatus\": \""
				   << CDataJson::Escape(bundle.strAuthoringStatus)
				   << "\", \"nextMemberOrdinal\": " << bundle.iNextMemberOrdinal
				   << ", \"nextSceneProfileOccurrenceOrdinal\": " << bundle.iNextSceneProfileOccurrenceOrdinal
				   << ", \"nextPresentationOccurrenceOrdinal\": " << bundle.iNextPresentationOccurrenceOrdinal
				   << ", \"members\": [";

			for (size_t j = 0; j < bundle.Members.size(); ++j)
			{
				const auto& member = bundle.Members[j];
				output << (j ? "," : "") << "{\"memberId\": \"" << CDataJson::Escape(member.strMemberId)
					   << "\", \"patternId\": \"" << CDataJson::Escape(member.strPatternId)
					   << "\", \"startOffsetMs\": " << member.iStartOffsetMs << '}';
			}

			output << "], \"sceneProfileOccurrences\": [";

			for (size_t j = 0; j < bundle.SceneProfileOccurrences.size(); ++j)
			{
				const auto& row = bundle.SceneProfileOccurrences[j];
				output << (j ? "," : "") << "{\"occurrenceId\": \"" << CDataJson::Escape(row.strOccurrenceId)
					   << "\", \"sceneProfileId\": \"" << CDataJson::Escape(row.strSceneProfileId)
					   << "\", \"startMs\": " << row.iStartMs << ", \"durationMs\": " << row.iDurationMs
					   << ", \"blendMs\": " << row.iBlendMs << '}';
			}

			// Bundle 표현 배치는 이 목록이 지원하는 필드만 기록한다. 패턴 표현 배치 출력과 별개 경로이므로
			// 두 출력이 모든 선택 필드를 동일하게 보존한다고 가정하지 않는다.
			output << "], \"presentationOccurrences\": [\n";

			for (size_t j = 0; j < bundle.PresentationOccurrences.size(); ++j)
			{
				const auto& row = bundle.PresentationOccurrences[j];
				output << "{\"occurrenceId\": \"" << CDataJson::Escape(row.strOccurrenceId) << "\", \"resourceId\": \""
					   << CDataJson::Escape(row.strResourceId) << "\", \"startMs\": " << row.iStartMs
					   << ", \"durationMs\": " << row.iDurationMs << ", \"positionOffset\": ";
				Write_PresentationVector(output, row.Transform.PositionOffset);
				output << ", \"rotationDegrees\": ";
				Write_PresentationVector(output, row.Transform.RotationDegrees);
				output << ", \"scale\": ";
				Write_PresentationVector(output, row.Transform.Scale);

				if (row.ColliderMotion.strColliderMotion == "LINEAR" ||
					row.ColliderMotion.ColliderEndPositionOffset != array<double, 3u>{} ||
					row.ColliderMotion.ColliderEndScale != array<double, 3u>{1.0, 1.0, 1.0})
				{
					output << ", \"colliderMotion\": \"" << row.ColliderMotion.strColliderMotion
						   << "\", \"colliderEndPositionOffset\": ";
					Write_PresentationVector(output, row.ColliderMotion.ColliderEndPositionOffset);
					output << ", \"colliderEndScale\": ";
					Write_PresentationVector(output, row.ColliderMotion.ColliderEndScale);
				}

				if (row.Effect.iEffectSourceStartMs)
				{
					output << ", \"effectSourceStartMs\": " << row.Effect.iEffectSourceStartMs;
				}

				if (!row.Effect.EffectSourceTimeKeys.empty())
				{
					output << ", \"effectSourceTimeKeys\": [";

					for (size_t i = 0; i < row.Effect.EffectSourceTimeKeys.size(); ++i)
					{
						if (i)
						{
							output << ", ";
						}

						output << "{\"timeMs\": " << row.Effect.EffectSourceTimeKeys[i][0]
							   << ", \"sourceMs\": " << row.Effect.EffectSourceTimeKeys[i][1] << '}';
					}

					output << ']';
				}

				if (row.Effect.bFitEffectToDuration)
				{
					output << ", \"fitEffectToDuration\": true";
				}

				if (row.Effect.bLoopEffectToDuration)
				{
					output << ", \"loopEffectToDuration\": true";
				}

				output << ", \"fadeInMs\": " << row.Effect.iFadeInMs << ", \"fadeOutMs\": " << row.Effect.iFadeOutMs
					   << ", \"dissolveStart\": " << row.Effect.fDissolveStart
					   << ", \"dissolveEnd\": " << row.Effect.fDissolveEnd
					   << ", \"soundSourceStartMs\": " << row.Sound.iSoundSourceStartMs
					   << ", \"brightnessMultiplier\": " << row.Effect.fBrightnessMultiplier
					   << ", \"volume\": " << row.Sound.fVolume
					   << ", \"followBoss\": " << (row.Anchor.bFollowBoss ? "true" : "false")
					   << ", \"debugRender\": " << (row.bDebugRender ? "true" : "false") << ", \"bone\": \""
					   << CDataJson::Escape(row.Anchor.strBone) << "\", \"boneTarget\": \"" << row.Anchor.strBoneTarget
					   << "\", \"regionId\": \"" << CDataJson::Escape(row.Card.strRegionId) << "\", \"cardSymbol\": \""
					   << CDataJson::Escape(row.Card.strCardSymbol) << "\", \"cardColor\": \""
					   << CDataJson::Escape(row.Card.strCardColor) << "\", \"anchorKind\": \""
					   << CDataJson::Escape(row.Anchor.strAnchorKind) << "\", \"worldId\": \""
					   << CDataJson::Escape(row.Anchor.strWorldId) << "\", \"logicOccurrenceId\": \""
					   << CDataJson::Escape(row.Anchor.strLogicOccurrenceId) << "\", \"worldOccurrenceId\": \""
					   << CDataJson::Escape(row.Anchor.strWorldOccurrenceId) << "\""
					   << (!row.Anchor.strWorldEffectTrackId.empty()
							   ? ", \"worldEffectTrackId\": \"" + CDataJson::Escape(row.Anchor.strWorldEffectTrackId) +
									 "\""
							   : string{})
					   << (0u != row.Anchor.iWorldEmissionIndex
							   ? ", \"worldEmissionIndex\": " + std::to_string(row.Anchor.iWorldEmissionIndex)
							   : string{})
					   << (row.Anchor.strBoneRotation != "TARGET_YAW"
							   ? ", \"boneRotation\": \"" + CDataJson::Escape(row.Anchor.strBoneRotation) + "\""
							   : string{})
					   << "}" << (j + 1 < bundle.PresentationOccurrences.size() ? "," : "") << '\n';
			}

			output << "]}";
		}

		output << (i + 1 < document.Bundles.size() ? "," : "") << '\n';
	}
}

// 호출 위치 · CKoukuCompositionParser::Write_Document
void CKoukuCompositionParser::Write_PatternFlows(
	ostringstream& output, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document)
{
	// Flow는 엔트리 순서와 대기 시간, 선택 루프/빙고 특수 패턴 및 그룹 경계를 기록한다.
	// 실제 재생 순서를 실행하거나 관문 진행 상태를 저장하지 않는다.
	output << "  ],\n  \"patternFlows\": [\n";

	for (size_t i = 0; i < document.PatternFlows.size(); ++i)
	{
		const auto& flow = document.PatternFlows[i];
		output << "    {\"flowId\": \"" << CDataJson::Escape(flow.strFlowId) << "\", \"gateId\": \""
			   << CDataJson::Escape(flow.strGateId) << "\", \"displayName\": \""
			   << CDataJson::Escape(flow.strDisplayName) << "\"";

		if (!flow.strIntroSequenceId.empty())
		{
			output << ", \"introSequenceId\": \"" << CDataJson::Escape(flow.strIntroSequenceId) << "\"";
		}

		if (!flow.strClearSequenceId.empty())
		{
			output << ", \"clearSequenceId\": \"" << CDataJson::Escape(flow.strClearSequenceId) << "\"";
		}

		if (!flow.strLoopStartEntryId.empty())
		{
			output << ", \"loopStartEntryId\": \"" << CDataJson::Escape(flow.strLoopStartEntryId) << "\"";
		}

		if (!flow.strBingoSpecialPatternId.empty())
		{
			output << ", \"bingoSpecialPatternId\": \"" << CDataJson::Escape(flow.strBingoSpecialPatternId) << "\"";
		}

		output << ", \"entries\": [";

		for (size_t j = 0; j < flow.Entries.size(); ++j)
		{
			const auto& entry = flow.Entries[j];
			output << (j ? "," : "") << "{\"entryId\": \"" << CDataJson::Escape(entry.strEntryId) << "\", \"kind\": \""
				   << CDataJson::Escape(entry.strKind) << "\", \"targetId\": \"" << CDataJson::Escape(entry.strTargetId)
				   << "\", \"waitAfterMs\": " << entry.iWaitAfterMs << '}';
		}

		output << "]";

		if (!flow.EntryGroups.empty())
		{
			output << ", \"entryGroups\": [";

			for (size_t j = 0; j < flow.EntryGroups.size(); ++j)
			{
				const auto& group = flow.EntryGroups[j];
				output << (j ? "," : "") << "{\"groupId\": \"" << CDataJson::Escape(group.strGroupId)
					   << "\", \"displayName\": \"" << CDataJson::Escape(group.strDisplayName)
					   << "\", \"startEntryId\": \"" << CDataJson::Escape(group.strStartEntryId)
					   << "\", \"endEntryId\": \"" << CDataJson::Escape(group.strEndEntryId) << "\"";

				// 판단 1. 체력 반복 optional이 있으면 값이 0이어도 기록하고 완료 경계를 함께 쓴다.
				// optional이 없으면 두 키를 모두 생략한다.
				if (group.RepeatUntilHealthBars)
				{
					output << ", \"repeatUntilHealthBars\": " << *group.RepeatUntilHealthBars
						   << ", \"transitionAt\": \"" << (group.bTransitionAtGroupEnd ? "GROUP_END" : "PATTERN_END")
						   << "\"";
				}

				output << '}';
			}

			output << ']';
		}

		output << "}" << (i + 1 < document.PatternFlows.size() ? "," : "") << '\n';
	}

	output << "  ]\n}\n";
}

NS_END
