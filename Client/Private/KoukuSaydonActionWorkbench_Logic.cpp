// Logic 정의·타임라인 박스와 선택 패널 draft를 편집한다. 적용은 검증한 후보를 세션에 commit한다.
#include "imgui.h"
#include "Client_StdDefines.h"
#include "KoukuSaydonActionWorkbench.h"
#include "KoukuSaydonActionWorkbench_Internal.h"

// 격리된 Pattern의 보존 JSON에서도 정의 참조를 확인해 삭제 가능 여부를 판단한다.
#include "DataJson.h"

// stable ID 조회, 선택 후보의 값 복사와 시간 범위 계산에 필요한 표준 타입이다.

#include "KoukuWorkbenchGameplayOperations.h"

using namespace Client::KoukuWorkbenchLogic;

using namespace Client::KoukuWorkbenchDetail;

NS_BEGIN(Client::KoukuWorkbenchLogic)
// Logic 리소스의 Preview가 사용할 실제 배치를 고른다. 활성 배치 중 선택한 배치가 우선이며,
// 선택이 없으면 시작 시간이 가장 이른 배치를 쓴다. 같은 시간은 원래 vector 순서를 유지한다.
// 직접 ID가 맞으면 정의 조회 없이 사용하고, 다른 ID만 원본 Logic 별칭을 확인한다.
// 반환 포인터는 pattern.LogicOccurrences를 빌리므로 draft 교체나 배치 편집 뒤에 보관하지 않는다.
// 직접 호출 · CKoukuSaydonActionWorkbench::Render_LogicResources
const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE* Find_LogicPreviewOccurrence(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const string_view logicId,
	const string_view selectedOccurrenceId)
{
	const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE* previewBox = nullptr;

	// 판단 1. 조건을 만족한 시점의 반환값은 &box이다. 끝까지 순회한 뒤의 반환값은 previewBox이다.
	for (const auto& box : pattern.LogicOccurrences)
	{
		if (!box.bEnabled)
		{
			continue;
		}

		if (box.strLogicId != logicId)
		{
			const auto* definition = Find_Logic(document, box.strLogicId);

			// 판단 1-1. 이번 순회의 ID 기준은 logicId이다. definition->strSourceLogicId 값이 다르면 이 항목을 건너뛴다.
			if (!definition || definition->strSourceLogicId != logicId)
			{
				continue;
			}
		}

		if (box.strOccurrenceId == selectedOccurrenceId)
		{
			return &box;
		}

		if (!previewBox || box.iStartMs < previewBox->iStartMs)
		{
			previewBox = &box;
		}
	}

	return previewBox;
}

// Render_LogicOutcomeSlots가 연 콤보에 현재 문서의 공유 RESULT 정의를 순서대로 보여 준다.
// 교체할 행이 있으면 그 위치의 ID를 바꾸고, 추가 콤보에서는 끝에 붙여 Server 적용 순서를 유지한다.
// targets는 한 슬롯의 편집 사본이다. 실제 연결 검증과 문서 교체는 호출자의 Set_LogicBoxOutcomes가 맡는다.
bool_t Edit_OutcomeResultPicker(
	const vector<KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION>& definitions,
	vector<string>& targets,
	const optional<size_t> replaceIndex)
{
	bool_t changed = false;

	// 판단 1. targets에 넣을 값은 definitions의 각 항목에서 가져온다.
	for (const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& definition : definitions)
	{
		if (definition.strLogicType != "RESULT")
		{
			continue;
		}

		const bool_t selected = replaceIndex && targets[*replaceIndex] == definition.strLogicId;
		const string item = definition.strDisplayName + "##" + definition.strLogicId;

		if (!ImGui::Selectable(item.c_str(), selected) || selected)
		{
			continue;
		}

		if (replaceIndex)
		{
			targets[*replaceIndex] = definition.strLogicId;
		}
		else
		{
			targets.push_back(definition.strLogicId);
		}

		changed = true;
	}

	return changed;
}

// 새 주사위 Box를 추가할 때만 저장된 추적 Duration의 설정을 후보 정의에 복사한다.
// 원본 Pattern이나 공유 주사위 정의는 조회·수정하지 않으며, 성공한 후보는 Append의 기존 ID 발급 경로로 독립 저장한다.
// 일부 값만 입력한 정책은 기본값으로 덮어쓰지 않고 뒤의 문서 검증에서 실패시킨다.
bool_t Seed_DicePursuitForAppend(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& definition,
	string& outStatus)
{
	if (definition.strLogicType != "DURATION" || definition.strJudgementKind != "CARD_DICE_BIND")
	{
		return true;
	}

	if (!definition.Pursuit.PursuitVisualIds.empty() || !definition.Pursuit.PursuitCardSymbols.empty() ||
		!definition.Pursuit.strContactVisualId.empty() || !definition.Tracking.ProjectileHits.empty() ||
		definition.Pursuit.fPursuitSpeedMps != 0.0 || definition.Pursuit.fPursuitMaxDistanceM != 0.0 ||
		definition.Pursuit.fContactRadiusM != 0.0 || definition.Pursuit.fSpawnRadiusM != 0.0 ||
		definition.Pursuit.iPursuitLifetimeMs != 0u || definition.Tracking.iSpawnIntervalMs != 0u ||
		definition.Pursuit.iCountPerWave != 0u || definition.Pursuit.bPursuitHoming)
	{
		return true;
	}

	const auto* source = Find_Logic(document, "koukusaydon.g1.logic.73");

	// 판단 1. source의 멤버 Pursuit에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!source || source->strLogicType != "DURATION" || source->strJudgementKind != "PURSUIT_PROJECTILES")
	{
		outStatus =
			"Appending CARD_DICE_BIND requires saved DURATION/PURSUIT_PROJECTILES Logic koukusaydon.g1.logic.73, or complete explicit pursuit values.";
		return false;
	}

	definition.Pursuit.PursuitVisualIds = source->Pursuit.PursuitVisualIds;
	definition.Pursuit.PursuitCardSymbols = source->Pursuit.PursuitCardSymbols;
	definition.Pursuit.strContactVisualId = source->Pursuit.strContactVisualId;
	definition.Pursuit.fPursuitSpeedMps = source->Pursuit.fPursuitSpeedMps;
	definition.Pursuit.fPursuitMaxDistanceM = source->Pursuit.fPursuitMaxDistanceM;
	definition.Pursuit.fContactRadiusM = source->Pursuit.fContactRadiusM;
	definition.Pursuit.fSpawnRadiusM = source->Pursuit.fSpawnRadiusM;
	definition.Pursuit.iPursuitLifetimeMs = source->Pursuit.iPursuitLifetimeMs;
	definition.Tracking.iSpawnIntervalMs = source->Tracking.iSpawnIntervalMs;
	definition.Pursuit.iCountPerWave = source->Pursuit.iCountPerWave;
	definition.Pursuit.bPursuitHoming = source->Pursuit.bPursuitHoming;
	definition.Tracking.ProjectileHits = source->Tracking.ProjectileHits;

	return true;
}

// 로직 유형이 DURATION이고 판정 종류가 SHOWTIME_PLAYER_TARGETS인 항목만 쇼타임 처리 대상으로 인정한다.
bool_t Is_Showtime(const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& definition)
{
	return definition.strLogicType == "DURATION" && definition.strJudgementKind == "SHOWTIME_PLAYER_TARGETS";
}

// ID가 이미 Pattern에 귀속되므로 모든 참조가 같은 편집 가능한 Pattern에서 해결되어야 한다.
// gate/actor/boss가 다른 템플릿과 불완전한 set은 추측해서 연결하지 않는다.
bool_t Collect_ShowtimeTemplate(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& target,
	const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& definition,
	SHOWTIME_APPEND_TEMPLATE& result)
{
	if (!Is_Showtime(definition) || std::any_of(
										definition.RandomVolley.RandomVolleyOccurrenceSets.begin(),
										definition.RandomVolley.RandomVolleyOccurrenceSets.end(),
										[](const auto& set)
										{
											return set.empty();
										}))
	{
		return false;
	}

	const KOUKU_SAYDON_COMPOSITION_PATTERN* source = nullptr;
	vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE> rows;

	for (const auto& pattern : document.Patterns)
	{
		// 판단 1. 이번 순회의 ID 기준은 target이다. pattern.strGateId 값이 다르면 이 항목을 건너뛴다.
		if (!pattern.strLoadError.empty() || pattern.strGateId != target.strGateId ||
			pattern.strActorProfileId != target.strActorProfileId ||
			pattern.strTargetBossPlacementId != target.strTargetBossPlacementId)
		{
			continue;
		}

		unordered_set<string> ids;
		bool complete = true;

		for (const auto& set : definition.RandomVolley.RandomVolleyOccurrenceSets)
		{
			bool hasMap = false;

			for (const auto& id : set)
			{
				const auto* row = Find_PresentationBox(pattern, id);
				const auto* resource = row ? Find_PresentationResource(document, row->strResourceId) : nullptr;

				// 판단 2. row의 멤버 Anchor에 접근하기 전에 참조할 대상이 있는지 확인한다.
				if (!row || !resource || !row->Anchor.strBone.empty() || row->Anchor.strBoneTarget != "BODY" ||
					!row->Anchor.strWorldId.empty() || !row->Anchor.strWorldOccurrenceId.empty() ||
					row->Anchor.iWorldEmissionIndex || !row->Anchor.strLogicOccurrenceId.empty() ||
					!row->Anchor.strAnchorPresentationOccurrenceId.empty() ||
					!((row->Anchor.strAnchorKind == "MAP" && !row->Anchor.bFollowBoss) ||
					  (row->Anchor.strAnchorKind == "BOSS" && row->Anchor.bFollowBoss)) ||
					(resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT &&
					 !(resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::SOUND && row->Anchor.strAnchorKind == "MAP" &&
					   !row->Anchor.bFollowBoss)))
				{
					complete = false;
					break;
				}

				hasMap |=
					resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::EFFECT && row->Anchor.strAnchorKind == "MAP";
				ids.insert(id);
			}

			complete &= hasMap;
		}

		if (!definition.Tracking.strTrackingPresentationOccurrenceId.empty())
		{
			const auto* row = Find_PresentationBox(pattern, definition.Tracking.strTrackingPresentationOccurrenceId);
			const auto* resource = row ? Find_PresentationResource(document, row->strResourceId) : nullptr;
			complete &= row && resource && resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::EFFECT;

			if (row)
			{
				ids.insert(row->strOccurrenceId);
			}
		}

		if (!definition.Tracking.strFixedSelectionGroupId.empty())
		{
			size_t members = 0u;

			for (const auto& row : pattern.PresentationOccurrences)
			{
				if (row.strSelectionGroupId == definition.Tracking.strFixedSelectionGroupId)
				{
					ids.insert(row.strOccurrenceId);
					++members;
				}
			}

			complete &= members > 0u;
		}

		if (!complete || ids.empty())
		{
			continue;
		}

		if (source)
		{
			return false;
		}

		source = &pattern;

		// 판단 3. rows에 넣을 값은 pattern.PresentationOccurrences의 각 항목에서 가져온다.
		for (const auto& row : pattern.PresentationOccurrences)
		{
			if (ids.contains(row.strOccurrenceId))
			{
				rows.push_back(row);
			}
		}
	}

	if (!source)
	{
		return false;
	}

	result.Definition = definition;
	result.Rows = std::move(rows);

	return true;
}

bool_t Resolve_ShowtimeTemplate(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& target,
	const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& selected,
	SHOWTIME_APPEND_TEMPLATE& result,
	string& status)
{
	if (Collect_ShowtimeTemplate(document, target, selected, result))
	{
		return true;
	}

	// 판단 1. 예전 일반 Append가 만든 빈 (copy)만 복구 후보로 인정한다. 이름을 한 단계씩 벗긴 깊이에서
	// 정책이 정확히 같은 유효 원본 하나가 있어야 하며 모호한 경우 원본을 임의 선택하지 않는다.
	if (!selected.strSourceLogicId.empty() || !Is_Showtime(selected) ||
		!std::any_of(
			selected.RandomVolley.RandomVolleyOccurrenceSets.begin(),
			selected.RandomVolley.RandomVolleyOccurrenceSets.end(),
			[](const auto& set)
			{
				return set.empty();
			}))
	{
		status = "SHOWTIME Append requires complete Effect/Sound template references in one compatible Pattern.";
		return false;
	}

	const auto policy = [](auto definition)
	{
		definition.strLogicId.clear();
		definition.strDisplayName.clear();
		definition.strSourceLogicId.clear();
		definition.Tracking.strFixedSelectionGroupId.clear();
		definition.Tracking.strTrackingPresentationOccurrenceId.clear();

		for (auto& set : definition.RandomVolley.RandomVolleyOccurrenceSets)
		{
			set.clear();
		}

		return definition;
	};
	string name = selected.strDisplayName;
	constexpr string_view suffix = " (copy)";

	while (name.ends_with(suffix))
	{
		name.resize(name.size() - suffix.size());
		size_t matches = 0u;

		for (const auto& definition : document.Logics)
		{
			if (definition.strLogicId == selected.strLogicId || !definition.strSourceLogicId.empty() ||
				definition.strDisplayName != name || policy(definition) != policy(selected))
			{
				continue;
			}

			SHOWTIME_APPEND_TEMPLATE candidate;

			if (Collect_ShowtimeTemplate(document, target, definition, candidate))
			{
				result = std::move(candidate);
				++matches;
			}
		}

		if (matches == 1u)
		{
			return true;
		}

		if (matches > 1u)
		{
			status = "Legacy SHOWTIME copy has multiple compatible originals; select the intended original resource.";
			return false;
		}
	}

	status = "Legacy SHOWTIME copy has no unique complete original template.";

	return false;
}

// candidate에만 새 표현 ID를 발급하고 set 순서·피격값·Sound 상대 지연을 보존한다.
// 실패한 후보는 호출자가 버리므로 현재 문서/선택/원본 정의는 변경되지 않는다.
bool_t Append_ShowtimeTemplate(
	KOUKU_SAYDON_COMPOSITION_PATTERN& target,
	const SHOWTIME_APPEND_TEMPLATE& source,
	const uint32_t startMs,
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& definition,
	string& status)
{
	const auto first = std::min_element(
		source.Rows.begin(),
		source.Rows.end(),
		[](const auto& a, const auto& b)
		{
			return a.iStartMs < b.iStartMs;
		});

	// 판단 1. source.Rows의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (first == source.Rows.end())
	{
		return false;
	}

	unordered_map<string, string> ids, groups;
	const auto nextId = [&](const char* suffix, string& id)
	{
		if (!target.iNextPresentationOccurrenceOrdinal || target.iNextPresentationOccurrenceOrdinal >= 1000000u)
		{
			return false;
		}

		id = target.strPatternId + suffix + std::to_string(target.iNextPresentationOccurrenceOrdinal++);
		return true;
	};

	for (const auto& row : source.Rows)
	{
		string id;

		if (!nextId(".presentation.", id))
		{
			status = "SHOWTIME presentation stable IDs are exhausted.";
			return false;
		}

		ids.emplace(row.strOccurrenceId, std::move(id));

		if (!row.strSelectionGroupId.empty() && !groups.contains(row.strSelectionGroupId))
		{
			if (!nextId(".effectgroup.", id))
			{
				status = "SHOWTIME group stable IDs are exhausted.";
				return false;
			}

			groups.emplace(row.strSelectionGroupId, std::move(id));
		}
	}

	// 판단 2. target.PresentationOccurrences에 넣을 값은 source.Rows의 각 항목에서 가져온다.
	for (auto row : source.Rows)
	{
		const uint64_t shifted = uint64_t(startMs) + row.iStartMs - first->iStartMs;

		if (shifted + row.iDurationMs > MAX_EDITOR_TIME_MS)
		{
			status = "SHOWTIME Effect/Sound templates exceed the 600000 ms Pattern limit.";
			return false;
		}

		row.iStartMs = static_cast<uint32_t>(shifted);
		row.strOccurrenceId = ids.at(row.strOccurrenceId);

		if (!row.strSelectionGroupId.empty())
		{
			const auto members = std::count_if(
				source.Rows.begin(),
				source.Rows.end(),
				[&](const auto& other)
				{
					return other.strSelectionGroupId == row.strSelectionGroupId;
				});

			row.strSelectionGroupId =
				members > 1u || row.strSelectionGroupId == source.Definition.Tracking.strFixedSelectionGroupId
					? groups.at(row.strSelectionGroupId)
					: string{};
		}

		target.PresentationOccurrences.push_back(std::move(row));
	}

	definition = source.Definition;
	definition.strSourceLogicId =
		source.Definition.strSourceLogicId.empty() ? source.Definition.strLogicId : source.Definition.strSourceLogicId;

	if (!definition.Tracking.strFixedSelectionGroupId.empty())
	{
		definition.Tracking.strFixedSelectionGroupId = groups.at(definition.Tracking.strFixedSelectionGroupId);
	}

	if (!definition.Tracking.strTrackingPresentationOccurrenceId.empty())
	{
		definition.Tracking.strTrackingPresentationOccurrenceId =
			ids.at(definition.Tracking.strTrackingPresentationOccurrenceId);
	}

	for (auto& set : definition.RandomVolley.RandomVolleyOccurrenceSets)
	{
		for (auto& id : set)
		{
			id = ids.at(id);
		}
	}

	return true;
}

// Delete_Logic와 리소스 목록이 사용하는 참조 집계다. 정상 문서는 typed occurrence를, 격리 문서는 보존 JSON을 읽는다.
// outUnresolved는 참조가 없다는 결론을 내릴 수 없는 상태를 별도로 전달해 잘못된 정의 삭제를 막는다.
size_t Count_LogicReferences(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const string_view logicId, bool_t* const outUnresolved)
{
	size_t count = 0u;

	// 판단 1. 배치 소유 정의의 출처도 저장 참조이므로 원본 카탈로그의 삭제를 막는다.
	for (const auto& definition : document.Logics)
	{
		if (definition.strSourceLogicId == logicId)
		{
			++count;
		}
	}

	// 판단 2. 배치가 없는 재사용 Summon도 이 정의를 소유하므로 먼저 참조를 보존한다.
	for (const auto& summon : document.Summons)
	{
		if (summon.strSourceLogicId == logicId)
		{
			++count;
		}
	}

	bool_t unresolved = false;

	for (const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern : document.Patterns)
	{
		if (pattern.strLoadError.empty())
		{
			for (const auto& box : pattern.LogicOccurrences)
			{
				if (box.strLogicId == logicId)
				{
					++count;
				}

				for (const KOUKU_SAYDON_OUTCOME_SLOT slot :
					 {KOUKU_SAYDON_OUTCOME_SLOT::SUCCESS,
					  KOUKU_SAYDON_OUTCOME_SLOT::FAIL,
					  KOUKU_SAYDON_OUTCOME_SLOT::TIMEOUT})
				{
					for (const string& target : box.Outcomes(slot))
					{
						if (target == logicId)
						{
							++count;
						}
					}
				}
			}

			continue;
		}

		// 로드에 실패해 격리된 Pattern도 보존한 원본 JSON 안에 참조가 남아 있으므로 삭제 판정에서 제외하지 않는다.
		DATA_JSON_VALUE preserved;
		string error;

		if (!CDataJson::Parse(pattern.strPreservedJson, preserved, error) || !preserved.Is_Object())
		{
			unresolved = true;
			continue;
		}

		const auto* boxes = preserved.Find("logicOccurrences");

		// 판단 3. boxes의 멤버 Is_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == boxes)
		{
			continue;
		}

		// 판단 4. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 boxes의 JSON 형식을 먼저 확인한다.
		if (!boxes->Is_Array())
		{
			unresolved = true;
			continue;
		}

		for (const auto& box : boxes->Get_Array())
		{
			const auto* reference = box.Find("logicId");

			if (nullptr == reference || !reference->Is_String())
			{
				unresolved = true;
			}
			else if (reference->Get_String() == logicId)
			{
				++count;
			}

			// 판단 5. 구형 단일 Outcome 키는 생략할 수 있지만, 존재하면서 문자열이 아니면 참조 여부를 확정할 수 없다.
			for (const char_t* const outcomeKey : {"onSuccessLogicId", "onTimeoutLogicId"})
			{
				const auto* outcome = box.Find(outcomeKey);

				// 판단 5-1. outcome의 멤버 Is_String에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
				if (nullptr == outcome)
				{
					continue;
				}

				if (!outcome->Is_String())
				{
					unresolved = true;
				}
				else if (outcome->Get_String() == logicId)
				{
					++count;
				}
			}

			for (const char_t* const outcomeKey : {"onSuccessLogicIds", "onFailLogicIds", "onTimeoutLogicIds"})
			{
				const auto* outcomes = box.Find(outcomeKey);

				if (nullptr == outcomes)
				{
					continue;
				}

				if (!outcomes->Is_Array())
				{
					unresolved = true;
					continue;
				}

				for (const auto& outcome : outcomes->Get_Array())
				{
					if (!outcome.Is_String())
					{
						unresolved = true;
					}
					else if (outcome.Get_String() == logicId)
					{
						++count;
					}
				}
			}
		}
	}

	if (nullptr != outUnresolved)
	{
		*outUnresolved = unresolved;
	}

	return count;
}

void Set_ObjectContactTargetSelection(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft,
	const string& targetId,
	const bool selected)
{
	if (!Find_WorldBox(pattern, targetId))
	{
		return;
	}

	std::erase_if(
		draft.BossMovement.TargetWorldOccurrenceIds,
		[&](const auto& id)
		{
			return !Find_WorldBox(pattern, id);
		});

	// 판단 1. 접촉 대상 체크박스의 명시 선택을 현재 Pattern의 배치 목록으로 갱신한다. 다른 Pattern에서
	// 가져온 공유 정의의 대상은 화면에 없으므로 새 선택과 섞지 않는다. 문서와 공유 정의는 바꾸지 않고 패널 draft만
	// 갱신하며, Append/Apply의 전체 검증은 누락된 대상과 시간창을 그대로 거절한다.
	if (!selected)
	{
		std::erase(draft.BossMovement.TargetWorldOccurrenceIds, targetId);
	}
	else if (
		draft.BossMovement.TargetWorldOccurrenceIds.size() < 64u &&
		std::find(
			draft.BossMovement.TargetWorldOccurrenceIds.begin(),
			draft.BossMovement.TargetWorldOccurrenceIds.end(),
			targetId) == draft.BossMovement.TargetWorldOccurrenceIds.end())
	{
		draft.BossMovement.TargetWorldOccurrenceIds.push_back(targetId);
	}
}

// Render_LogicDefinitionValues가 소유한 편집 draft의 공격 목록을 표시하고 수정한다.
// 여기서는 미완성 값을 경고와 함께 유지한다. 실제 문서 반영은 Apply Values의
// Set_LogicDefinitionValues가 검증하며, 이 UI는 Server 피해 판정을 실행하지 않는다.
void Render_AttackHitTemplates(const char* label, vector<LostArk::Shared::ATTACK_HIT_TEMPLATE>& hits)
{
	ImGui::PushID(label);

	if (ImGui::TreeNode(label))
	{
		ImGui::TextWrapped(
			"One shape per attack; time is relative to each spawned object. Offsets and direction follow that object's pivot. Damage is Server-owned.");

		const auto integer = [](const char* name, uint32_t& value, const int minimum, const int maximum)
		{
			int editedValue = int(value);

			if (ImGui::InputInt(name, &editedValue))
			{
				value = uint32_t(std::clamp(editedValue, minimum, maximum));
			}
		};
		const auto choice = [](const char* name, string& value, initializer_list<const char*> options)
		{
			if (ImGui::BeginCombo(name, value.c_str()))
			{
				for (const char* option : options)
				{
					if (ImGui::Selectable(option, value == option))
					{
						value = option;
					}
				}

				ImGui::EndCombo();
			}
		};

		for (size_t index = 0; index < hits.size();)
		{
			auto& hit = hits[index];
			ImGui::PushID(int(index));
			bool removed = false;

			if (ImGui::TreeNode(hit.strHitId.c_str()))
			{
				// 각 spawn을 기준으로 예약 시각 또는 접촉 구간을 편집한다.
				choice("Trigger", hit.strTrigger, {"TIMED", "CONTACT"});
				integer("Start / pulse (ms)", hit.iAtMs, 0, 600000);

				if (hit.strTrigger == "CONTACT")
				{
					integer("Contact end (ms)", hit.iEndMs, 1, 600000);
				}
				else
				{
					hit.iEndMs = 0u;
				}

				integer("Maximum hits per player", hit.iRepeatCount, 1, 64);
				integer("Repeat interval (ms)", hit.iRepeatIntervalMs, 0, 600000);

				// 도형마다 필요한 입력만 표시하며 사용하지 않는 편집값을 임의로 재설정하지 않는다.
				choice("Shape", hit.strShape, {"CIRCLE", "RING", "BOX", "CONE"});

				if (hit.strShape == "CIRCLE" || hit.strShape == "RING")
				{
					ImGui::InputDouble("Radius (m)", &hit.fRadiusM, .1, 1, "%.3f");
				}

				if (hit.strShape == "RING" || hit.strShape == "CONE")
				{
					ImGui::InputDouble("Inner radius (m)", &hit.fInnerRadiusM, .1, 1, "%.3f");
				}

				if (hit.strShape == "BOX" || hit.strShape == "CONE")
				{
					ImGui::InputDouble("Length (m)", &hit.fLengthM, .1, 1, "%.3f");
				}

				if (hit.strShape == "BOX")
				{
					ImGui::InputDouble("Half width (m)", &hit.fHalfWidthM, .1, 1, "%.3f");
				}

				if (hit.strShape == "CONE")
				{
					ImGui::InputDouble("Angle (deg)", &hit.fAngleDegrees, 1, 10, "%.2f");
				}

				ImGui::InputDouble("Forward offset (m)", &hit.fOffsetForwardM, .1, 1, "%.3f");
				ImGui::InputDouble("Right offset (m)", &hit.fOffsetRightM, .1, 1, "%.3f");
				ImGui::InputDouble("Yaw offset (deg)", &hit.fYawOffsetDegrees, 1, 10, "%.2f");

				// 피해 종류를 바꾸면 해당 정책이 허용하지 않는 percent/profile 값을 기존 규칙대로 비운다.
				choice("Damage", hit.strDamageKind, {"PROFILE", "MAX_HP_PERCENT", "INSTANT_DEATH"});

				if (hit.strDamageKind == "MAX_HP_PERCENT")
				{
					integer("Maximum HP damage (%)", hit.iDamagePercent, 1, 100);
				}
				else
				{
					hit.iDamagePercent = 0u;
				}

				if (hit.strDamageKind == "PROFILE")
				{
					char value[129]{};
					std::copy_n(
						hit.strDamageProfileId.data(),
						(std::min)(hit.strDamageProfileId.size(), size_t(128)),
						value);

					// 판단 1. ‘Damage profile ID’의 값이 실제로 바뀐 경우에만 hit.strDamageProfileId에 value 값을 저장한다.
					if (ImGui::InputText("Damage profile ID", value, sizeof(value)))
					{
						hit.strDamageProfileId = value;
					}
				}
				else
				{
					hit.strDamageProfileId.clear();
				}

				bool rise = hit.fRiseHeightM > 0.0;

				if (ImGui::Checkbox("Rise and fall", &rise))
				{
					hit.fRiseHeightM = rise ? 3.0 : 0.0;
					hit.iPushMs = rise ? 1200u : 0u;
				}

				if (rise)
				{
					ImGui::InputDouble("Rise height (m)", &hit.fRiseHeightM, .1, 1., "%.3f");
					integer("Flight time (ms)", hit.iPushMs, 100, 5000);
				}

				if (ImGui::SmallButton("Remove attack hit"))
				{
					removed = true;
				}

				ImGui::TreePop();
			}

			ImGui::PopID();

			// 판단 2. erase로 다음 행이 같은 index로 이동한다. 제거한 프레임에는 증가시키지 않아 행을 건너뛰지 않는다.
			if (removed)
			{
				hits.erase(hits.begin() + index);
			}
			else
			{
				++index;
			}
		}

		if (hits.size() < 32u && ImGui::Button("Add attack hit"))
		{
			LostArk::Shared::ATTACK_HIT_TEMPLATE hit;
			uint32_t ordinal = 1u;

			// 판단 3. 저장 ID는 vector 위치가 아니다. 현재 목록에서 사용하지 않는 ID를 찾아 새 행에 부여한다.
			do
			{
				hit.strHitId = "attack.hit." + std::to_string(ordinal++);
			} while (std::any_of(
				hits.begin(),
				hits.end(),
				[&](const auto& row)
				{
					return row.strHitId == hit.strHitId;
				}));

			hits.push_back(std::move(hit));
		}

		if (!LostArk::Shared::Validate_AttackHitTemplates(hits))
		{
			ImGui::TextWrapped(
				"Attack values are invalid; correct the shape, damage policy or bounded hit window before applying.");
		}

		ImGui::TreePop();
	}

	ImGui::PopID();
}
NS_END

// 모든 typed commit이 호출한다. 자동 배치 정의 중 실제 참조가 사라진 것만 후보에서 정리한다.
// 격리 JSON의 참조를 판정할 수 없으면 보존하며, 먼저 ID를 모아 vector 이동 중 재조회하지 않는다.
// 원본 카탈로그와 이전 draft/history는 건드리지 않아 Undo/Redo가 정의와 연결을 함께 복원한다.
void Client::KoukuWorkbenchDetail::Prune_UnreferencedPlacementLogics(KOUKU_SAYDON_COMPOSITION_DOCUMENT& document)
{
	unordered_set<string> unused;

	for (const auto& definition : document.Logics)
	{
		// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 이 항목은 건너뛴다.
		if (definition.strSourceLogicId.empty())
		{
			continue;
		}

		bool_t unresolved = false;

		if (Count_LogicReferences(document, definition.strLogicId, &unresolved) == 0u && !unresolved)
		{
			unused.insert(definition.strLogicId);
		}
	}

	std::erase_if(
		document.Logics,
		[&](const auto& definition)
		{
			return unused.contains(definition.strLogicId);
		});
}

NS_BEGIN(Client)

// Logic 리소스 패널의 Create가 부른다. 새 stable ID와 정의를 후보 문서에서 만들고 검증·commit 성공 뒤에만 선택과 출력 ID를 바꾼다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_LogicResources
bool_t CKoukuSaydonActionWorkbench::Create_Logic(
	const string_view displayName, const string_view logicType, string& outLogicId, string& outStatus)
{
	// 판단 1. ordinal 소진이나 문서 검증 실패는 현재 draft와 기존 선택을 보존한다. 여기서는 timeline
	// occurrence를 만들지 않는다.
	if (!Has_Composition() || m_DraftEditor.Read().iNextLogicOrdinal >= 1000000u)
	{
		outStatus = m_strStatus = "Logic creation requires a loaded draft and an available ordinal.";
		return false;
	}

	KOUKU_SAYDON_COMPOSITION_DOCUMENT candidate = m_DraftEditor.Read();
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION logic;
	logic.strLogicId = "koukusaydon.g1.logic." + std::to_string(candidate.iNextLogicOrdinal++);
	logic.strDisplayName = string(displayName);
	logic.strLogicType = string(logicType);

	const string logicId = logic.strLogicId;
	candidate.Logics.push_back(std::move(logic));

	if (!Commit_Candidate(std::move(candidate), "Created Logic " + logicId + ".", outStatus))
	{
		return false;
	}

	m_strSelectedLogicId = logicId;
	outLogicId = logicId;

	return true;
}

// Logic 리소스 패널의 Delete가 부른다. 정의를 지우기 전에 정상·격리 Pattern의 직접 참조와 Outcome 참조를 함께 센다.
// 참조가 있거나 원본을 읽지 못해 참조 여부를 확정할 수 없으면 보존하고, 참조 없는 후보만 공통 commit에 넘긴다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_LogicResources
bool_t CKoukuSaydonActionWorkbench::Delete_Logic(const string_view logicId, string& outStatus)
{
	KOUKU_SAYDON_COMPOSITION_DOCUMENT candidate = m_DraftEditor.Read();
	const auto found = std::find_if(
		candidate.Logics.begin(),
		candidate.Logics.end(),
		[logicId](const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& logic)
		{
			return logic.strLogicId == logicId;
		});

	// 판단 1. candidate.Logics의 끝 반복자는 실제 항목을 가리키지 않는다. 찾지 못한 이유를 outStatus에 기록한다.
	if (found == candidate.Logics.end())
	{
		outStatus = m_strStatus = "Logic delete target is absent.";
		return false;
	}

	bool_t unresolvedReferences = false;
	const size_t references = Count_LogicReferences(candidate, logicId, &unresolvedReferences);

	if (unresolvedReferences)
	{
		outStatus = m_strStatus = "Repair the invalid Pattern Logic references before deleting a Logic.";
		return false;
	}

	if (0u != references)
	{
		outStatus = m_strStatus = "Delete its " + std::to_string(references) +
								  " Logic/Summon reference(s) first; a referenced Logic is preserved.";
		return false;
	}

	candidate.Logics.erase(found);

	if (!Commit_Candidate(std::move(candidate), "Deleted Logic.", outStatus))
	{
		return false;
	}

	if (m_strSelectedLogicId == logicId)
	{
		m_strSelectedLogicId.clear();
	}

	return true;
}

// 리소스 Append와 기존 typed 편집 경로가 재사용하는 occurrence 생성이다. typed 호출자가 values를
// 넘기면 그 입력을 독립 정의에 고정한다. 값이 같거나 입력이 없으면 기존 정의를 재사용하되,
// 정책 없는 새 주사위 배치는 저장 기본값을 복사한다. 전체 후보 검증 뒤 선택과 입력을 동기화한다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_LogicResources
bool_t CKoukuSaydonActionWorkbench::Append_LogicBox(
	const string_view patternId,
	const string_view logicId,
	const uint32_t startMs,
	const uint32_t durationMs,
	string& outOccurrenceId,
	string& outStatus,
	const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION* const values)
{
	KOUKU_SAYDON_COMPOSITION_DOCUMENT candidate = m_DraftEditor.Read();
	KOUKU_SAYDON_COMPOSITION_PATTERN* const pattern = Find_Pattern(candidate, patternId);

	// 판단 1. pattern의 멤버 iNextLogicOccurrenceOrdinal에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pattern || !pattern->strLoadError.empty())
	{
		outStatus = m_strStatus = "Append Logic requires an editable Pattern selected in Patterns.";
		return false;
	}

	const auto* definition = Find_Logic(candidate, logicId);

	if (nullptr == definition)
	{
		outStatus = m_strStatus = "Append Logic target definition is absent.";
		return false;
	}

	if (pattern->iNextLogicOccurrenceOrdinal >= 1000000u)
	{
		outStatus = m_strStatus = "Logic box stable ID ordinals are exhausted.";
		return false;
	}

	uint32_t lifetimeMs = Pattern_DurationMs(*pattern);

	if (0u == lifetimeMs)
	{
		// 빈 Pattern도 Logic만으로 시간을 소유할 수 있다. Collider·Result는 사용자가
		// 별도로 연결하며, 여기서는 첫 박스의 끝까지만 재생 구간을 확보한다.
		// 합은 넓은 정수로 계산하고 초과 입력은 candidate 전체와 함께 버린다.
		const uint64_t requestedEndMs = static_cast<uint64_t>(startMs) + (std::max)(durationMs, 1u);

		if (requestedEndMs > MAX_EDITOR_TIME_MS)
		{
			outStatus = m_strStatus = "The first Logic box must end within the 600000 ms Pattern limit.";
			return false;
		}

		pattern->iDurationMs = static_cast<uint32_t>(requestedEndMs);
		lifetimeMs = pattern->iDurationMs;
	}

	string placedLogicId(logicId);
	auto placedDefinition = values ? *values : *definition;
	placedDefinition.strLogicId = definition->strLogicId;
	placedDefinition.strDisplayName = definition->strDisplayName;
	placedDefinition.strLogicType = definition->strLogicType;
	placedDefinition.strSourceLogicId = definition->strSourceLogicId;

	if (!Seed_DicePursuitForAppend(candidate, placedDefinition, outStatus))
	{
		m_strStatus = outStatus;
		return false;
	}

	// 다른 Pattern의 Effect 참조는 새 박스에 재사용할 수 없다. 일반 Append는 연결만 비운
	// 독립 Draft를 만들고 사용자가 Box Detail에서 직접 연결한다. 명시 입력의 잘못된 참조는
	// 자동 교정하지 않고 공통 검증에 맡긴다. 빈 정의도 공유하면 뒤 연결 편집이 다른 박스를 바꾸므로 복제한다.
	const bool_t randomTarget =
		placedDefinition.strLogicType == "DURATION" && placedDefinition.strJudgementKind == "BOSS_RANDOM_TARGET";

	if (randomTarget && !values &&
		std::none_of(
			pattern->PresentationOccurrences.begin(),
			pattern->PresentationOccurrences.end(),
			[&](const auto& row)
			{
				return row.strOccurrenceId == placedDefinition.Tracking.strTrackingPresentationOccurrenceId;
			}))
	{
		placedDefinition.Tracking.strTrackingPresentationOccurrenceId.clear();
	}

	const bool_t unlinkedRandomTarget =
		randomTarget && placedDefinition.Tracking.strTrackingPresentationOccurrenceId.empty();

	// 일반 카드비 Append는 참조를 비우지 않고 연출 템플릿과 정의를 한 transaction으로 복제한다.
	// 명시 values 경로는 입력을 그대로 검증하며 Joker의 기존 연결 Draft 정책과 분리한다.
	const bool_t showtime = Is_Showtime(placedDefinition);
	const bool_t automaticShowtime = showtime && !values;

	if (automaticShowtime)
	{
		SHOWTIME_APPEND_TEMPLATE source;

		if (!Resolve_ShowtimeTemplate(candidate, *pattern, *definition, source, outStatus) ||
			!Append_ShowtimeTemplate(*pattern, source, startMs, placedDefinition, outStatus))
		{
			m_strStatus = outStatus;
			return false;
		}

		const uint64_t requestedEnd = uint64_t(startMs) + (std::max)(durationMs, 1u);

		if (requestedEnd > MAX_EDITOR_TIME_MS)
		{
			outStatus = m_strStatus = "SHOWTIME Logic must end within the 600000 ms Pattern limit.";
			return false;
		}

		pattern->iDurationMs = (std::max)(lifetimeMs, static_cast<uint32_t>(requestedEnd));

		if (!Extend_PatternLifetimeForAuthoredLanes(*pattern, outStatus))
		{
			m_strStatus = outStatus;
			return false;
		}

		lifetimeMs = Pattern_DurationMs(*pattern);
	}

	const string resourceLogicId = automaticShowtime ? placedDefinition.strSourceLogicId : string(logicId);
	const bool_t unlinkedShowtime = showtime && std::any_of(
													placedDefinition.RandomVolley.RandomVolleyOccurrenceSets.begin(),
													placedDefinition.RandomVolley.RandomVolleyOccurrenceSets.end(),
													[](const auto& set)
													{
														return set.empty();
													});
	const bool_t placedOwnDefinition =
		automaticShowtime || unlinkedRandomTarget || unlinkedShowtime || placedDefinition != *definition;

	if (placedOwnDefinition)
	{
		if (!candidate.iNextLogicOrdinal || candidate.iNextLogicOrdinal >= 1000000u)
		{
			outStatus = m_strStatus = "Logic definition stable ID ordinals are exhausted.";
			return false;
		}

		placedLogicId = "koukusaydon.g1.logic." + std::to_string(candidate.iNextLogicOrdinal++);
		placedDefinition.strLogicId = placedLogicId;

		if (!automaticShowtime)
		{
			placedDefinition.strDisplayName += " (copy)";
		}

		candidate.Logics.push_back(std::move(placedDefinition));
	}

	KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE box;
	box.strOccurrenceId = pattern->strPatternId + ".logic." + std::to_string(pattern->iNextLogicOccurrenceOrdinal++);
	box.strLogicId = placedLogicId;
	box.iStartMs = (std::min)(startMs, lifetimeMs - 1u);
	box.iDurationMs = std::clamp(durationMs, 1u, lifetimeMs - box.iStartMs);

	const string occurrenceId = box.strOccurrenceId;

	// 종류를 정한 판정은 PRODUCT Pattern에 추가할 수 있다. 이름뿐인 DURATION은 실행할 판정이 없으므로 아래에서 DRAFT로 돌린다.
	const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION* const owner = Find_Logic(candidate, placedLogicId);

	// 판단 2. 네 방향 child로 참조되는 facing Trigger의 기존 34ms 상한을 적용한다. 일반 Pattern의 입력 수명은 여기서 줄이지 않는다.
	if (owner && owner->strLogicType == "TRIGGER" && owner->strTriggerKind == "BOSS_TRACK_TARGET")
	{
		// 알고리즘이 이 호출 안에서만 참조한다. 소환과 Logic은 각자 소유한 후보 ID 목록을 넘긴다.
		const auto summonTargetsChild = [&patternId](const auto& summon)
		{
			return std::find(summon.DirectionPatternIds.begin(), summon.DirectionPatternIds.end(), patternId) !=
				   summon.DirectionPatternIds.end();
		};
		const auto logicTargetsChild = [&patternId](const auto& logic)
		{
			const auto& directions = logic.Clones.DirectionPatternIds;

			return std::find(directions.begin(), directions.end(), patternId) != directions.end();
		};

		if (std::any_of(candidate.Summons.begin(), candidate.Summons.end(), summonTargetsChild) ||
			std::any_of(candidate.Logics.begin(), candidate.Logics.end(), logicTargetsChild))
		{
			box.iDurationMs = (std::min)(box.iDurationMs, 34u);
		}
	}

	if (owner && owner->strTriggerKind == "ROOM_PLAYER_ARRIVAL")
	{
		if (!m_bSequenceWorkspace)
		{
			outStatus = m_strStatus = "Player arrival belongs to the Sequence workspace.";
			return false;
		}

		KOUKU_SAYDON_ROOM_PLAYER_ARRIVAL arrival;

		if (m_Workbench.m_WorldPlacementResolver)
		{
			KOUKU_SAYDON_WORLD_PLACEMENT placement;

			if (!m_Workbench.m_WorldPlacementResolver(placement, outStatus))
			{
				m_strStatus = outStatus;
				return false;
			}

			arrival.Position = placement.Position;
		}

		// 슬롯 번호는 저장된 arrival occurrence에서 모은 뒤 첫 빈 칸을 찾는다. 다 찼으면 후보를 버린다.
		array<bool, 4> occupiedSlots{};

		for (const auto& existing : pattern->LogicOccurrences)
		{
			if (existing.RoomPlayerArrival && existing.RoomPlayerArrival->iPlayerSlot < occupiedSlots.size())
			{
				occupiedSlots[existing.RoomPlayerArrival->iPlayerSlot] = true;
			}
		}

		while (arrival.iPlayerSlot < occupiedSlots.size() && occupiedSlots[arrival.iPlayerSlot])
		{
			++arrival.iPlayerSlot;
		}

		if (arrival.iPlayerSlot >= 4u)
		{
			outStatus = m_strStatus = "This Sequence already has four player arrival slots.";
			return false;
		}

		box.RoomPlayerArrival = arrival;
	}

	const bool_t untypedDuration =
		nullptr != owner && "DURATION" == owner->strLogicType && owner->strJudgementKind.empty();
	const bool_t returnedToDraft =
		(untypedDuration || unlinkedRandomTarget || unlinkedShowtime) && "PRODUCT" == pattern->strAuthoringStatus;

	pattern->LogicOccurrences.push_back(std::move(box));

	if (returnedToDraft)
	{
		Mark_Draft(candidate, *pattern);
	}

	if (!Commit_Candidate(
			std::move(candidate),
			unlinkedRandomTarget
				? "Appended Logic box. Connect its Target-facing Effect in Box Detail before Play Pattern."
			: unlinkedShowtime
				? "Appended Logic box. Connect each arena volley set to this Pattern's Effect/Sound rows in Box Detail before Play Pattern."
			: returnedToDraft ? "Appended Logic box; Pattern is DRAFT."
							  : "Appended Logic box.",
			outStatus))
	{
		return false;
	}

	m_strSelectedPatternId = string(patternId);
	m_TimelinePanel.selectedStageIds.clear();
	m_TimelinePanel.selectedOccurrenceIds.clear();
	m_strSelectedStageId.clear();
	m_SelectedBoxes[BOX_DETAIL_TRACK::ANIMATION].clear();
	m_SelectedBoxes[BOX_DETAIL_TRACK::LOGIC] = occurrenceId;

	if (values || placedOwnDefinition)
	{
		m_strSelectedLogicId = automaticShowtime ? resourceLogicId : placedLogicId;
		m_strLogicValueDraftId.clear();
	}

	m_SelectedBoxes[BOX_DETAIL_TRACK::SUMMON].clear();
	m_SelectedBoxes[BOX_DETAIL_TRACK::WORLD].clear();
	m_SelectedBoxes[BOX_DETAIL_TRACK::SCENE_PROFILE].clear();
	m_SelectedBoxes[BOX_DETAIL_TRACK::PRESENTATION].clear();
	m_SelectedBoxes[BOX_DETAIL_TRACK::PATTERN].clear();
	m_TimelinePanel.selectionPatternId = m_strSelectedPatternId;
	Synchronize_EditorFields();
	outOccurrenceId = occurrenceId;

	return true;
}

// 타임라인 이동·trim과 상세 Apply Window가 공유한다. 64-bit 끝 시각으로 상한을 확인한 뒤 Logic과 연결 Collider를 같은 후보에서 이동한다.
// Bingo board control의 기존 수명 확장 예외를 보존하며 실패하면 현재 문서의 어느 시간창도 교체하지 않는다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_LogicBoxDetails
bool_t CKoukuSaydonActionWorkbench::Set_LogicBoxWindow(
	const string_view patternId,
	const string_view occurrenceId,
	const uint32_t startMs,
	const uint32_t durationMs,
	string& outStatus)
{
	KOUKU_SAYDON_COMPOSITION_DOCUMENT candidate = m_DraftEditor.Read();
	KOUKU_SAYDON_COMPOSITION_PATTERN* const pattern = Find_Pattern(candidate, patternId);
	KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE* const box =
		nullptr == pattern ? nullptr : Find_LogicBox(*pattern, occurrenceId);

	// 판단 1. box의 멤버 iStartMs에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == box)
	{
		outStatus = m_strStatus = "Logic box window target is absent.";
		return false;
	}

	const uint64_t lifetimeMs = Pattern_DurationMs(*pattern);
	const uint64_t endMs = static_cast<uint64_t>(startMs) + durationMs;

	if (0u == durationMs || endMs > MAX_EDITOR_TIME_MS ||
		(endMs > lifetimeMs && !Is_BingoBoardControl(candidate, *pattern)))
	{
		outStatus = m_strStatus =
			"Logic box window must stay inside the Pattern lifetime of " + std::to_string(lifetimeMs) + " ms.";
		return false;
	}

	if (box->iStartMs == startMs && box->iDurationMs == durationMs)
	{
		outStatus = m_strStatus = "Logic box window is unchanged.";
		return true;
	}

	box->iStartMs = startMs;
	box->iDurationMs = durationMs;

	if (endMs > lifetimeMs && !Extend_PatternLifetimeForAuthoredLanes(*pattern, outStatus))
	{
		m_strStatus = outStatus;
		return false;
	}

	// Collider의 접촉 활성 시간과 그 결과를 실행할 Logic 창은 하나의 편집 transaction으로 함께 바뀐다.
	for (auto& collider : pattern->PresentationOccurrences)
	{
		if (collider.Anchor.strLogicOccurrenceId == occurrenceId)
		{
			collider.iStartMs = startMs;
			collider.iDurationMs = durationMs;
		}
	}

	Mark_Draft(candidate, *pattern);

	return Commit_Candidate(std::move(candidate), "Updated Logic window and its linked Collider boxes.", outStatus);
}

// Outcome 상세의 Hold 선택이 ENTER_AREA Trigger를 ATTACHMENT_HOLD occurrence에 연결한다.
// ID만 후보에 기록하고 대상의 의미·시간 관계는 공통 문서 검증에 맡긴다. 실패하면 기존 연결을 보존한다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_LogicOutcomeSlots
bool_t CKoukuSaydonActionWorkbench::Set_LogicBoxHold(
	const string_view patternId, const string_view occurrenceId, const string_view holdOccurrenceId, string& outStatus)
{
	auto candidate = m_DraftEditor.Read();
	auto* pattern = Find_Pattern(candidate, patternId);
	auto* box = pattern ? Find_LogicBox(*pattern, occurrenceId) : nullptr;
	const auto* logic = box ? Find_Logic(candidate, box->strLogicId) : nullptr;

	if (!logic || logic->strTriggerKind != "ENTER_AREA")
	{
		outStatus = m_strStatus = "Select an ENTER_AREA Trigger window to connect its Hold.";
		return false;
	}

	box->strHoldLogicOccurrenceId = holdOccurrenceId;
	Mark_Draft(candidate, *pattern);

	return Commit_Candidate(std::move(candidate), "Updated capture Hold connection. Press Save.", outStatus);
}

// Logic 상세의 Delete를 전체 타임라인 삭제 경계로 보낸다. 같은 소유 관계의 Collider·Hold 등 연결 정리 규칙을 별도로 복제하지 않는다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_LogicBoxDetails
bool_t CKoukuSaydonActionWorkbench::Delete_LogicBox(
	const string_view patternId, const string_view occurrenceId, string& outStatus)
{
	return Delete_TimelineSelection(patternId, {}, {string(occurrenceId)}, outStatus);
}

// Outcome 상세가 편집한 순서 있는 RESULT ID 목록을 적용한다. owner 종류·허용 slot·네 개 상한·각 RESULT 정의 존재를 먼저 확인한다.
// 선택 순서를 그대로 후보에 저장하며, 같은 값은 no-op으로 끝내고 검증 실패는 기존 연결을 남긴다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_LogicOutcomeSlots
bool_t CKoukuSaydonActionWorkbench::Set_LogicBoxOutcomes(
	const string_view patternId,
	const string_view occurrenceId,
	const KOUKU_SAYDON_OUTCOME_SLOT slot,
	const vector<string>& resultLogicIds,
	string& outStatus)
{
	KOUKU_SAYDON_COMPOSITION_DOCUMENT candidate = m_DraftEditor.Read();
	KOUKU_SAYDON_COMPOSITION_PATTERN* const pattern = Find_Pattern(candidate, patternId);
	KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE* const box =
		nullptr == pattern ? nullptr : Find_LogicBox(*pattern, occurrenceId);

	// 판단 1. box의 멤버 strLogicId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == box)
	{
		outStatus = m_strStatus = "Logic box outcome target is absent.";
		return false;
	}

	const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION* const owner = Find_Logic(candidate, box->strLogicId);

	// 판단 2. owner의 멤버 Judgement에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == owner || !Kouku_LogicOwnsOutcomes(*owner))
	{
		outStatus = m_strStatus = "Only a Duration or Collider Trigger window owns result slots.";
		return false;
	}

	if (!Kouku_LogicOutcomeKind(*owner).empty() && !resultLogicIds.empty() &&
		!Kouku_IsOutcomeSlotAllowed(Kouku_LogicOutcomeKind(*owner), slot, owner->Judgement.bGazeDuringWindow))
	{
		outStatus = m_strStatus =
			string(Outcome_SlotLabel(slot)) + " is not an outcome of " + owner->strJudgementKind + ".";
		return false;
	}

	if (resultLogicIds.size() > KOUKU_SAYDON_MAX_OUTCOMES_PER_SLOT)
	{
		outStatus = m_strStatus = "An outcome slot holds at most four RESULT Logics.";
		return false;
	}

	for (const string& resultLogicId : resultLogicIds)
	{
		const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION* const result = Find_Logic(candidate, resultLogicId);

		if (nullptr == result || "RESULT" != result->strLogicType)
		{
			outStatus = m_strStatus = "An outcome must name an existing RESULT Logic.";
			return false;
		}
	}

	vector<string>& current = box->Outcomes(slot);

	// 판단 3. 요청한 식별자와 이미 적용한 식별자가 같으면 대상 교체 작업을 반복할 필요가 없다.
	if (current == resultLogicIds)
	{
		outStatus = m_strStatus = "Logic box outcome is unchanged.";
		return true;
	}

	current = resultLogicIds;
	Mark_Draft(candidate, *pattern);

	return Commit_Candidate(
		std::move(candidate),
		string("Wired the ") + Outcome_SlotLabel(slot) + " outcomes. Press Save to keep them.",
		outStatus);
}

// 값 패널의 Apply가 공유 Logic 정의를 수정한다. 입력 values에서 값만 받으며 stable ID·표시 이름·Logic 타입은 기존 정의 것을 보존한다.
// 이 정의를 직접 또는 Outcome으로 참조하는 Pattern의 전용 연결과 DRAFT 상태를 같은 후보에서 정리한 뒤 검증·commit한다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_LogicDefinitionValues
bool_t CKoukuSaydonActionWorkbench::Set_LogicDefinitionValues(
	const string_view logicId, const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& values, string& outStatus)
{
	KOUKU_SAYDON_COMPOSITION_DOCUMENT candidate = m_DraftEditor.Read();
	const auto found = std::find_if(
		candidate.Logics.begin(),
		candidate.Logics.end(),
		[logicId](const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& logic)
		{
			return logic.strLogicId == logicId;
		});

	// 판단 1. candidate.Logics의 끝 반복자는 실제 항목을 가리키지 않는다. 찾지 못한 이유를 outStatus에 기록한다.
	if (found == candidate.Logics.end())
	{
		outStatus = m_strStatus = "Logic value target is absent.";
		return false;
	}

	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION updated = values;
	updated.strLogicId = found->strLogicId;
	updated.strDisplayName = found->strDisplayName;
	updated.strLogicType = found->strLogicType;
	updated.strSourceLogicId = found->strSourceLogicId;

	if (updated == *found)
	{
		outStatus = m_strStatus = "Logic values are unchanged.";
		return true;
	}

	*found = std::move(updated);

	// 판단 2. 공유 정의의 종류가 바뀌면 이를 사용하는 occurrence 연결이 더 이상 맞지 않을 수 있다.
	// 여기서 기존 종류의 전용 연결을 정리하고 사용 Pattern을 DRAFT로 표시한다. 게시 가능 판정은 저장 후 publisher가 한다.
	for (auto& pattern : candidate.Patterns)
	{
		if (!pattern.strLoadError.empty())
		{
			continue;
		}

		const bool usesDefinition = std::any_of(
			pattern.LogicOccurrences.begin(),
			pattern.LogicOccurrences.end(),
			[&](const auto& box)
			{
				if (box.strLogicId == logicId)
				{
					return true;
				}

				for (const auto slot :
					 {KOUKU_SAYDON_OUTCOME_SLOT::SUCCESS,
					  KOUKU_SAYDON_OUTCOME_SLOT::FAIL,
					  KOUKU_SAYDON_OUTCOME_SLOT::TIMEOUT})
				{
					if (std::find(box.Outcomes(slot).begin(), box.Outcomes(slot).end(), logicId) !=
						box.Outcomes(slot).end())
					{
						return true;
					}
				}

				return false;
			});

		if (usesDefinition)
		{
			// 판단 2-1. 정의 종류가 바뀔 때 occurrence가 소유하던 arrival·Hold·Outcome·Collider 연결을 현재 종류에 맞춘다.
			for (auto& box : pattern.LogicOccurrences)
			{
				if (box.strLogicId == logicId)
				{
					if (found->strTriggerKind != "ROOM_PLAYER_ARRIVAL")
					{
						box.RoomPlayerArrival.reset();
					}
					else if (!box.RoomPlayerArrival)
					{
						box.RoomPlayerArrival = KOUKU_SAYDON_ROOM_PLAYER_ARRIVAL{};
					}
				}

				if (box.strLogicId == logicId && found->strTriggerKind != "ENTER_AREA")
				{
					box.strHoldLogicOccurrenceId.clear();
				}

				if (const auto* hold = Find_LogicBox(pattern, box.strHoldLogicOccurrenceId);
					hold && hold->strLogicId == logicId && found->strJudgementKind != "ATTACHMENT_HOLD")
				{
					box.strHoldLogicOccurrenceId.clear();
				}

				if (box.strLogicId == logicId && found->strJudgementKind == "INVULNERABILITY_ZONE")
				{
					box.OnSuccessLogicIds.clear();
					box.OnFailLogicIds.clear();
					box.OnTimeoutLogicIds.clear();
				}

				if (box.strLogicId == logicId &&
					(found->strJudgementKind == "CARD_DICE_BIND" || found->strJudgementKind == "ATTACHMENT_HOLD" ||
					 found->strJudgementKind == "SHOWTIME_PLAYER_TARGETS" ||
					 found->strJudgementKind == "BOSS_TRACK_TARGET" ||
					 found->strJudgementKind == "CROSS_DIRECTION_CLONES" ||
					 found->strJudgementKind == "PURSUIT_PROJECTILES" || found->strJudgementKind == "BINGO_BOARD"))
				{
					box.OnSuccessLogicIds.clear();
					box.OnFailLogicIds.clear();
					box.OnTimeoutLogicIds.clear();

					for (auto& collider : pattern.PresentationOccurrences)
					{
						if (collider.Anchor.strLogicOccurrenceId == box.strOccurrenceId)
						{
							collider.Anchor.strLogicOccurrenceId.clear();
						}
					}
				}
			}

			Mark_Draft(candidate, pattern);
		}
	}

	return Commit_Candidate(
		std::move(candidate),
		m_bSequenceWorkspace ? "Applied the Logic values. Save stores them in the Sequence workspace."
							 : "Applied the Logic values. Save stores them; Publish All Patterns updates the F1 tree.",
		outStatus);
}

// Duration와 Trigger가 공통으로 호출하는 추적 카드 입력이다. 카드 Effect와 문양의 같은 index를 함께 추가·제거해 대응을 유지한다.
// 호출자가 소유한 미적용 draft만 바꾸며, 공격 정의의 최종 검증과 문서 교체는 Apply Values에 남긴다.
void CKoukuSaydonActionWorkbench::Render_LogicPursuitValues(KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft)
{
	const auto choose = [&](const char* label, string& id)
	{
		const auto* selected = Find_PresentationResource(m_DraftEditor.Read(), id);

		if (ImGui::BeginCombo(label, selected ? selected->strDisplayName.c_str() : "(choose Effect)"))
		{
			for (const auto& resource : m_DraftEditor.Read().PresentationResources)
			{
				if (resource.eKind == KOUKU_SAYDON_PRESENTATION_KIND::EFFECT &&
					resource.strResourceKind == "V1_EFFECT" &&
					ImGui::Selectable(
						(resource.strDisplayName + "##" + resource.strResourceId).c_str(),
						resource.strResourceId == id))
				{
					id = resource.strResourceId;
				}
			}

			ImGui::EndCombo();
		}
	};
	const bool_t dice = draft.strLogicType == "DURATION" && draft.strJudgementKind == "CARD_DICE_BIND";
	bool matchSymbol = dice || !draft.Pursuit.PursuitCardSymbols.empty();

	if (!dice && ImGui::Checkbox("Matching card symbol takes no damage", &matchSymbol))
	{
		if (matchSymbol)
		{
			draft.Pursuit.PursuitCardSymbols.assign(draft.Pursuit.PursuitVisualIds.size(), "HEART");
		}
		else
		{
			draft.Pursuit.PursuitCardSymbols.clear();
		}
	}

	if (matchSymbol)
	{
		draft.Pursuit.PursuitCardSymbols.resize(draft.Pursuit.PursuitVisualIds.size(), "HEART");
	}

	for (size_t i = 0; i < draft.Pursuit.PursuitVisualIds.size();)
	{
		ImGui::PushID(static_cast<int>(i));
		choose("Card Effect", draft.Pursuit.PursuitVisualIds[i]);

		// 판단 1. ‘Card symbol’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
		if (matchSymbol && ImGui::BeginCombo("Card symbol", draft.Pursuit.PursuitCardSymbols[i].c_str()))
		{
			for (const char* symbol : {"HEART", "SPADE", "CLUB", "DIAMOND"})
			{
				if (ImGui::Selectable(symbol, draft.Pursuit.PursuitCardSymbols[i] == symbol))
				{
					draft.Pursuit.PursuitCardSymbols[i] = symbol;
				}
			}

			ImGui::EndCombo();
		}

		ImGui::SameLine();

		const bool remove = ImGui::SmallButton("Remove");
		ImGui::PopID();

		if (remove)
		{
			draft.Pursuit.PursuitVisualIds.erase(draft.Pursuit.PursuitVisualIds.begin() + i);

			if (matchSymbol)
			{
				draft.Pursuit.PursuitCardSymbols.erase(draft.Pursuit.PursuitCardSymbols.begin() + i);
			}
		}
		else
		{
			++i;
		}
	}

	if (draft.Pursuit.PursuitVisualIds.size() < 4u && ImGui::Button("Add card Effect"))
	{
		draft.Pursuit.PursuitVisualIds.emplace_back();

		if (matchSymbol)
		{
			draft.Pursuit.PursuitCardSymbols.emplace_back("HEART");
		}
	}

	choose("Contact explosion", draft.Pursuit.strContactVisualId);

	if (!dice)
	{
		ImGui::Checkbox("Follow selected player", &draft.Pursuit.bPursuitHoming);
	}

	const auto number = [](const char* label, double& value, float low, float high)
	{
		float edit = static_cast<float>(value);

		if (ImGui::InputFloat(label, &edit, .1f, 1.f))
		{
			value = std::clamp(edit, low, high);
		}
	};

	number("Travel speed (m/s)", draft.Pursuit.fPursuitSpeedMps, .01f, 100.f);
	number("Travel limit (m, 0 = none)", draft.Pursuit.fPursuitMaxDistanceM, 0.f, 1000.f);
	number("Contact radius (m)", draft.Pursuit.fContactRadiusM, .01f, 10.f);
	number("Spawn radius (m)", draft.Pursuit.fSpawnRadiusM, 0.f, 100.f);

	const auto integer = [](const char* label, uint32_t& value, int maximum)
	{
		int edit = static_cast<int>(value);

		if (ImGui::InputInt(label, &edit))
		{
			value = static_cast<uint32_t>(std::clamp(edit, 0, maximum));
		}
	};

	integer("Lifetime (ms, 0 = until contact)", draft.Pursuit.iPursuitLifetimeMs, 600000);

	if (draft.strLogicType == "DURATION")
	{
		integer("Spawn interval (ms, 0 = once)", draft.Tracking.iSpawnIntervalMs, 600000);
	}

	integer("Cards per wave (0 = all types)", draft.Pursuit.iCountPerWave, 16);
	Render_AttackHitTemplates("Projectile attack hits", draft.Tracking.ProjectileHits);
}

// 룰렛 판정에 연결할 Collider region ID를 현재 Pattern에서 찾는다. 중복 region은 한 번 표시하고 사라진 참조는 경고만 한다.
// draft의 선택 목록만 편집하므로 미완성 매핑도 Apply 전까지 유지된다.
void CKoukuSaydonActionWorkbench::Render_LogicRouletteRegionValues(
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft)
{
	ImGui::TextWrapped(
		"Select eight authored Roulette Card Regions. Each region has a symbol and a RED/BLACK color in its Collider Box Detail.");

	const auto* pattern = Find_Pattern(m_DraftEditor.Read(), m_strSelectedPatternId);
	unordered_set<string> shown;

	// 판단 1. pattern의 참조를 얻은 경우에만 멤버 PresentationOccurrences에 접근한다.
	if (nullptr != pattern)
	{
		// 판단 1-1. draft.Region.RegionIds에 넣을 값은 pattern->PresentationOccurrences의 각 항목에서 가져온다.
		for (const auto& region : pattern->PresentationOccurrences)
		{
			const auto* resource = Find_PresentationResource(m_DraftEditor.Read(), region.strResourceId);

			// 판단 1-1-1. shown의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
			if (nullptr == resource || resource->Collider.strColliderKind != "ROULETTE_CARD_REGION" ||
				region.Card.strRegionId.empty() || !shown.insert(region.Card.strRegionId).second)
			{
				continue;
			}

			bool selected =
				std::find(draft.Region.RegionIds.begin(), draft.Region.RegionIds.end(), region.Card.strRegionId) !=
				draft.Region.RegionIds.end();
			const string label =
				region.Card.strRegionId + " | " + region.Card.strCardSymbol + " / " + region.Card.strCardColor;

			if (ImGui::Checkbox(label.c_str(), &selected))
			{
				if (selected && draft.Region.RegionIds.size() < 8u)
				{
					draft.Region.RegionIds.push_back(region.Card.strRegionId);
				}
				else if (!selected)
				{
					std::erase(draft.Region.RegionIds, region.Card.strRegionId);
				}
			}
		}
	}

	for (const auto& id : draft.Region.RegionIds)
	{
		if (!shown.contains(id))
		{
			ImGui::TextColored(ImVec4(1.f, 0.5f, 0.3f, 1.f), "Unavailable region: %s", id.c_str());
		}
	}

	ImGui::Text("Mapped regions: %zu / 8", draft.Region.RegionIds.size());

	// 판단 2. ‘Clear region references’에 선택 입력이 들어온 프레임에만 draft.Region.RegionIds의 내용을 비운다.
	if (ImGui::Button("Clear region references"))
	{
		draft.Region.RegionIds.clear();
	}

	if (draft.Region.iSectorCount != 0u || !draft.Region.SectorSymbols.empty())
	{
		ImGui::TextDisabled(
			"Legacy sector data is retained for disabled/DRAFT editing only; it does not define the new eight regions.");
	}

	ImGui::TextWrapped(
		"Only the position at the window end is judged: matching card = Success, another card = Fail, outside all regions = Timeout.");
}

// 쇼타임의 순서 있는 volley set과 각 set의 공격 정의를 편집한다. set 삭제·순서 변경 시 병렬 Hits 목록도 기존 조건대로 따라간다.
// pattern은 상위 쇼타임 패널이 현재 m_Draft에서 잠시 차용하며 이 함수는 문서를 commit하거나 참조를 보관하지 않는다.
void CKoukuSaydonActionWorkbench::Render_LogicShowtimeVolleyValues(
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft, const KOUKU_SAYDON_COMPOSITION_PATTERN* pattern)
{
	ImGui::SeparatorText("Arena volley sequence");
	ImGui::TextWrapped(
		"Cycles one complete set per interval at a Server-selected walkable arena position. MAP effects move with that position; following BOSS effects retain the boss anchor.");

	for (size_t set = 0; set < draft.RandomVolley.RandomVolleyOccurrenceSets.size();)
	{
		ImGui::PushID(static_cast<int>(set));
		auto& ids = draft.RandomVolley.RandomVolleyOccurrenceSets[set];
		const auto label = "Set " + std::to_string(set + 1u) + " (" + std::to_string(ids.size()) + " rows)";

		// 판단 1. ‘Effect / Sound occurrences’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
		if (ImGui::BeginCombo("Effect / Sound occurrences", label.c_str()))
		{
			if (pattern)
			{
				// 판단 1-1. ids에 넣을 값은 pattern->PresentationOccurrences의 각 항목에서 가져온다.
				for (const auto& row : pattern->PresentationOccurrences)
				{
					const auto* resource = Find_PresentationResource(m_DraftEditor.Read(), row.strResourceId);

					// 판단 1-1-1. resource의 멤버 strDisplayName에 접근하기 전에 참조할 대상이 있는지 확인한다.
					if (!resource ||
						(resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT &&
						 !(resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::SOUND &&
						   row.Anchor.strAnchorKind == "MAP" && !row.Anchor.bFollowBoss)) ||
						!row.Anchor.strBone.empty() || row.Anchor.strBoneTarget != "BODY" ||
						!row.Anchor.strWorldId.empty() || !row.Anchor.strWorldOccurrenceId.empty() ||
						row.Anchor.iWorldEmissionIndex || !row.Anchor.strLogicOccurrenceId.empty() ||
						!((row.Anchor.strAnchorKind == "MAP" && !row.Anchor.bFollowBoss) ||
						  (row.Anchor.strAnchorKind == "BOSS" && row.Anchor.bFollowBoss)))
					{
						continue;
					}

					const auto selected = std::find(ids.begin(), ids.end(), row.strOccurrenceId);
					const bool wasSelected = selected != ids.end();
					const auto choice = resource->strDisplayName + " | " + std::to_string(row.iStartMs) + " ms | " +
										row.Anchor.strAnchorKind + "##" + row.strOccurrenceId;

					if (ImGui::Selectable(choice.c_str(), wasSelected, ImGuiSelectableFlags_DontClosePopups))
					{
						if (wasSelected)
						{
							ids.erase(selected);
						}
						else if (ids.size() < 64u)
						{
							ids.push_back(row.strOccurrenceId);
						}
					}
				}
			}

			ImGui::EndCombo();
		}

		vector<LostArk::Shared::ATTACK_HIT_TEMPLATE> setHits = set < draft.RandomVolley.RandomVolleyHits.size()
																   ? draft.RandomVolley.RandomVolleyHits[set]
																   : vector<LostArk::Shared::ATTACK_HIT_TEMPLATE>{};
		const auto beforeHits = setHits;

		Render_AttackHitTemplates("Volley attack hits", setHits);

		if (setHits != beforeHits)
		{
			draft.RandomVolley.RandomVolleyHits.resize(draft.RandomVolley.RandomVolleyOccurrenceSets.size());
			draft.RandomVolley.RandomVolleyHits[set] = std::move(setHits);
		}

		bool removed = false;

		if (ImGui::SmallButton("Remove set"))
		{
			draft.RandomVolley.RandomVolleyOccurrenceSets.erase(
				draft.RandomVolley.RandomVolleyOccurrenceSets.begin() + set);

			if (set < draft.RandomVolley.RandomVolleyHits.size())
			{
				draft.RandomVolley.RandomVolleyHits.erase(draft.RandomVolley.RandomVolleyHits.begin() + set);
			}

			removed = true;
		}

		if (!removed && set > 0u)
		{
			ImGui::SameLine();

			if (ImGui::SmallButton("Earlier"))
			{
				std::swap(
					draft.RandomVolley.RandomVolleyOccurrenceSets[set],
					draft.RandomVolley.RandomVolleyOccurrenceSets[set - 1u]);

				if (draft.RandomVolley.RandomVolleyHits.size() == draft.RandomVolley.RandomVolleyOccurrenceSets.size())
				{
					std::swap(draft.RandomVolley.RandomVolleyHits[set], draft.RandomVolley.RandomVolleyHits[set - 1u]);
				}
			}
		}

		if (!removed && set + 1u < draft.RandomVolley.RandomVolleyOccurrenceSets.size())
		{
			ImGui::SameLine();

			if (ImGui::SmallButton("Later"))
			{
				std::swap(
					draft.RandomVolley.RandomVolleyOccurrenceSets[set],
					draft.RandomVolley.RandomVolleyOccurrenceSets[set + 1u]);

				if (draft.RandomVolley.RandomVolleyHits.size() == draft.RandomVolley.RandomVolleyOccurrenceSets.size())
				{
					std::swap(draft.RandomVolley.RandomVolleyHits[set], draft.RandomVolley.RandomVolleyHits[set + 1u]);
				}
			}
		}

		ImGui::PopID();

		if (!removed)
		{
			++set;
		}
	}

	if (draft.RandomVolley.RandomVolleyOccurrenceSets.size() < 32u && ImGui::Button("Add arena volley set"))
	{
		draft.RandomVolley.RandomVolleyOccurrenceSets.emplace_back();

		if (!draft.RandomVolley.RandomVolleyHits.empty())
		{
			draft.RandomVolley.RandomVolleyHits.emplace_back();
		}

		if (!draft.RandomVolley.iRandomSpawnIntervalMs)
		{
			draft.RandomVolley.iRandomSpawnIntervalMs = 500u;
		}
	}

	if (!draft.RandomVolley.RandomVolleyOccurrenceSets.empty())
	{
		int randomInterval = static_cast<int>(draft.RandomVolley.iRandomSpawnIntervalMs);

		if (ImGui::InputInt("Arena spawn interval (ms)", &randomInterval, 100, 1000))
		{
			draft.RandomVolley.iRandomSpawnIntervalMs = static_cast<uint32_t>(std::clamp(randomInterval, 1, 600000));
		}

		ImGui::InputDouble("Arena search radius (m)", &draft.RandomVolley.fRandomArenaRadiusM, 1, 10, "%.3f");
		ImGui::InputDouble(
			"Arena height tolerance (m)",
			&draft.RandomVolley.fRandomArenaHeightToleranceM,
			.1,
			1,
			"%.3f");
		bool aroundBoss = draft.RandomVolley.strRandomAnchorKind == "BOSS";

		if (ImGui::Checkbox("Follow current boss position", &aroundBoss))
		{
			draft.RandomVolley.strRandomAnchorKind = aroundBoss ? "BOSS" : "BOSS_SPAWN";
		}

		ImGui::InputDouble("Random scale minimum", &draft.RandomVolley.fRandomScaleMin, .1, 1, "%.3f");
		ImGui::InputDouble("Random scale maximum", &draft.RandomVolley.fRandomScaleMax, .1, 1, "%.3f");
		ImGui::TextDisabled("Each set needs a MAP row; radius (0,1000] m and height tolerance (0,10] m are required.");
	}
	else
	{
		draft.RandomVolley.iRandomSpawnIntervalMs = 0u;
		draft.RandomVolley.fRandomArenaRadiusM = 0.0;
		draft.RandomVolley.fRandomArenaHeightToleranceM = 0.0;
		draft.RandomVolley.strRandomAnchorKind = "BOSS_SPAWN";
		draft.RandomVolley.fRandomScaleMin = draft.RandomVolley.fRandomScaleMax = 1.0;
	}
}

// 쇼타임 Duration의 고정 공격 그룹·추적 Effect와 반복 간격을 설정한다. Collider 상세에서는 그 Collider의 Pattern을 선택한다.
// 선택지는 현재 문서에서 읽고 변경은 패널 draft에만 남겨, 세 종류 공격 목록을 한 번의 Apply로 검증하게 한다.
void CKoukuSaydonActionWorkbench::Render_LogicShowtimeValues(
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft, const string_view colliderPatternId)
{
	const auto* pattern =
		Find_Pattern(m_DraftEditor.Read(), colliderPatternId.empty() ? m_strSelectedPatternId : colliderPatternId);

	// 판단 1. ‘Fixed drop group’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::BeginCombo(
			"Fixed drop group",
			draft.Tracking.strFixedSelectionGroupId.empty() ? "(none)"
															: draft.Tracking.strFixedSelectionGroupId.c_str()))
	{
		// 판단 1-1. ‘(none)’에 선택 입력이 들어온 프레임에만 draft.Tracking.strFixedSelectionGroupId의 내용을 비운다.
		if (ImGui::Selectable("(none)", draft.Tracking.strFixedSelectionGroupId.empty()))
		{
			draft.Tracking.strFixedSelectionGroupId.clear();
		}

		unordered_set<string> shown;

		if (pattern)
		{
			for (const auto& box : pattern->PresentationOccurrences)
			{
				const auto* resource = Find_PresentationResource(m_DraftEditor.Read(), box.strResourceId);

				// 판단 1-2. shown의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
				if (!resource || resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT ||
					box.strSelectionGroupId.empty() || !shown.insert(box.strSelectionGroupId).second)
				{
					continue;
				}

				const auto count = std::count_if(
					pattern->PresentationOccurrences.begin(),
					pattern->PresentationOccurrences.end(),
					[&](const auto& member)
					{
						return member.strSelectionGroupId == box.strSelectionGroupId;
					});
				const string label =
					resource->strDisplayName + " | " + std::to_string(count) + " effects##" + box.strSelectionGroupId;

				if (ImGui::Selectable(
						label.c_str(),
						draft.Tracking.strFixedSelectionGroupId == box.strSelectionGroupId))
				{
					draft.Tracking.strFixedSelectionGroupId = box.strSelectionGroupId;
				}
			}
		}

		ImGui::EndCombo();
	}

	if (ImGui::BeginCombo(
			"Tracking target",
			draft.Tracking.strTrackingPresentationOccurrenceId.empty()
				? "(none)"
				: draft.Tracking.strTrackingPresentationOccurrenceId.c_str()))
	{
		if (ImGui::Selectable("(none)", draft.Tracking.strTrackingPresentationOccurrenceId.empty()))
		{
			draft.Tracking.strTrackingPresentationOccurrenceId.clear();
		}

		if (pattern)
		{
			for (const auto& box : pattern->PresentationOccurrences)
			{
				const auto* resource = Find_PresentationResource(m_DraftEditor.Read(), box.strResourceId);

				// 판단 2. resource의 멤버 strDisplayName에 접근하기 전에 참조할 대상이 있는지 확인한다.
				if (!resource || resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT)
				{
					continue;
				}

				const string label =
					resource->strDisplayName + " | " + std::to_string(box.iStartMs) + " ms##" + box.strOccurrenceId;

				if (ImGui::Selectable(
						label.c_str(),
						draft.Tracking.strTrackingPresentationOccurrenceId == box.strOccurrenceId))
				{
					draft.Tracking.strTrackingPresentationOccurrenceId = box.strOccurrenceId;
				}
			}
		}

		ImGui::EndCombo();
	}

	int interval = static_cast<int>(draft.Tracking.iSpawnIntervalMs);

	if (ImGui::InputInt("Spawn interval (ms)", &interval, 100, 1000))
	{
		draft.Tracking.iSpawnIntervalMs = static_cast<uint32_t>(std::clamp(interval, 1, 600000));
	}

	float speed = static_cast<float>(draft.Tracking.fFollowSpeedScale);

	if (ImGui::InputFloat("Player move speed multiplier", &speed, .05f, .1f, "%.2f"))
	{
		draft.Tracking.fFollowSpeedScale = std::clamp(static_cast<double>(speed), .01, 10.0);
	}

	ImGui::TextWrapped(
		"Creates one fixed group per alive player at each interval. One tracking target follows each player until Duration ends. The selected Effect rows become templates for Server playback; their relative timing and transforms are preserved.");
	Render_AttackHitTemplates("Fixed attack hits", draft.Tracking.FixedHits);
	Render_AttackHitTemplates("Tracking attack hits", draft.Tracking.TrackingHits);
	Render_LogicShowtimeVolleyValues(draft, pattern);
}

// 네 방향 분신에 허용된 child Pattern과 Summon 배치, 복제 종료 Stage를 선택한다. 방향 배열은 앞·뒤·왼쪽·오른쪽 네 칸을 유지한다.
// 기존 child 검증을 통과한 후보만 보여 주고 실제 actor 생성이나 Server 판정은 실행하지 않는다.
void CKoukuSaydonActionWorkbench::Render_LogicCrossDirectionValues(
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft)
{
	draft.Clones.DirectionPatternIds.resize(4u);
	constexpr array<const char*, 4u> labels{"Front Pattern", "Back Pattern", "Left Pattern", "Right Pattern"};
	const auto* parent = Find_Pattern(m_DraftEditor.Read(), m_strSelectedPatternId);

	for (size_t direction = 0; direction < labels.size(); ++direction)
	{
		auto& id = draft.Clones.DirectionPatternIds[direction];
		const auto* selected = Find_Pattern(m_DraftEditor.Read(), id);
		const char* name = selected ? selected->strDisplayName.c_str() : (id.empty() ? "(select Pattern)" : id.c_str());

		if (ImGui::BeginCombo(labels[direction], name))
		{
			for (const auto& candidate : m_DraftEditor.Read().Patterns)
			{
				// 판단 1. 이번 순회의 ID 기준은 "MECHANIC"이다. candidate.strCategory 값이 다르면 이 항목을 건너뛴다.
				if (!candidate.strLoadError.empty() || candidate.strCategory != "MECHANIC" ||
					!candidate.PatternOccurrences.empty() || !candidate.SummonOccurrences.empty() ||
					!candidate.WorldOccurrences.empty() || !candidate.SceneProfileOccurrences.empty() ||
					candidate.BossMotion || candidate.bResetBossToSpawn || candidate.ResetBossYawDegrees ||
					candidate.bEnterCombatOnFinish || Find_TimelineParent(m_DraftEditor.Read(), candidate.strPatternId))
				{
					continue;
				}

				if (parent &&
					(candidate.strPatternId == parent->strPatternId || candidate.strGateId != parent->strGateId ||
					 candidate.strActorProfileId != parent->strActorProfileId ||
					 candidate.strTargetBossPlacementId != parent->strTargetBossPlacementId))
				{
					continue;
				}

				string logicStatus;

				if (!CKoukuSaydonCompositionDocument::Validate_CrossDirectionChildLogic(
						m_DraftEditor.Read(),
						candidate,
						logicStatus))
				{
					continue;
				}

				if (ImGui::Selectable(
						(candidate.strDisplayName + "##" + candidate.strPatternId).c_str(),
						id == candidate.strPatternId))
				{
					id = candidate.strPatternId;
				}
			}

			ImGui::EndCombo();
		}
	}

	const auto* summon = parent ? Find_SummonBox(*parent, draft.PatternCompletion.strSummonOccurrenceId) : nullptr;

	// 판단 2. ‘Summon placement’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::BeginCombo("Summon placement", summon ? summon->strOccurrenceId.c_str() : "(select Summon box)"))
	{
		if (parent)
		{
			for (const auto& box : parent->SummonOccurrences)
			{
				if (!box.PatternSpawns.empty())
				{
					continue;
				}

				const auto* definition = Find_Summon(m_DraftEditor.Read(), box.strSummonId);
				const string label =
					(definition ? definition->strDisplayName : box.strSummonId) + "##" + box.strOccurrenceId;

				if (ImGui::Selectable(
						label.c_str(),
						box.strOccurrenceId == draft.PatternCompletion.strSummonOccurrenceId))
				{
					draft.PatternCompletion.strSummonOccurrenceId = box.strOccurrenceId;
				}
			}
		}

		ImGui::EndCombo();
	}

	if (ImGui::BeginCombo(
			"Clones play through",
			draft.Clones.strCloneEndStageId.empty() ? "(select Stage)" : draft.Clones.strCloneEndStageId.c_str()))
	{
		if (const auto* first = Find_Pattern(m_DraftEditor.Read(), draft.Clones.DirectionPatternIds.front()))
		{
			for (const auto& stage : first->Stages)
			{
				if (ImGui::Selectable(stage.strStageId.c_str(), stage.strStageId == draft.Clones.strCloneEndStageId))
				{
					draft.Clones.strCloneEndStageId = stage.strStageId;
				}
			}
		}

		ImGui::EndCombo();
	}

	ImGui::TextWrapped(
		"The Server compares each direction's movement endpoint with the arena center. One real body plays its full Pattern; three Summon clones stop after the selected Stage. Duration must cover all four complete Patterns.");
}

// 추적 Duration의 이동 배율과 종료 시 폭탄 부채꼴 판정 입력을 편집한다. 폭탄 모드 전환 시 관련 Effect 참조와 기본값을 함께 정리한다.
// Effect 선택은 현재 Pattern을 차용하며 반경은 m, 각도는 degree로 기존 draft 필드에 저장한다.
void CKoukuSaydonActionWorkbench::Render_LogicTrackTargetValues(
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft, const string_view colliderPatternId)
{
	float followSpeed = static_cast<float>(draft.Tracking.fFollowSpeedScale);

	if (ImGui::InputFloat("Follow speed x player##KoukuLogicValue", &followSpeed, .05f, .25f, "%.2f"))
	{
		draft.Tracking.fFollowSpeedScale = followSpeed <= 0.f ? 0.0 : double(std::clamp(followSpeed, .01f, 10.f));
	}

	ImGui::TextWrapped(
		"Rotate toward the Server-selected target during this Duration. Rotate-only response is 10x the previous remaining-arc rate; movement-enabled tracking turns at 180 degrees/second. Uses the shortest arc.");
	ImGui::TextWrapped(
		"Follow speed 0 only rotates. Above 0 the Server also walks the body along its current facing at that multiple of the tracked player's own move speed, so BOSS-anchored Effects travel and turn with it.");
	bool bomb = !draft.Bomb.strBombPresentationOccurrenceId.empty() || draft.Bomb.fBombSectorRadiusM > 0.0;

	// 판단 1. ‘Bomb sector test at Duration end’의 값이 실제로 바뀐 경우에만
	// draft.Bomb.strBombPresentationOccurrenceId의 내용을 비운다.
	if (ImGui::Checkbox("Bomb sector test at Duration end", &bomb))
	{
		draft.Bomb.strBombPresentationOccurrenceId.clear();
		draft.Bomb.strBombExplosionPresentationOccurrenceId.clear();
		draft.Bomb.strBombSectorPresentationOccurrenceId.clear();
		draft.Bomb.fBombSectorRadiusM = bomb ? 11.0 : 0.0;
		draft.Bomb.fBombSectorHalfAngleDegrees = bomb ? 22.5 : 0.0;

		if (bomb)
		{
			draft.Tracking.fFollowSpeedScale = 0.0;
		}
	}

	if (bomb)
	{
		const auto* pattern =
			Find_Pattern(m_DraftEditor.Read(), colliderPatternId.empty() ? m_strSelectedPatternId : colliderPatternId);

		Render_BombEffectSelection(pattern, "Bomb body and fuse", draft.Bomb.strBombPresentationOccurrenceId, false);
		Render_BombEffectSelection(
			pattern,
			"Bomb failure explosion",
			draft.Bomb.strBombExplosionPresentationOccurrenceId,
			false);
		Render_BombEffectSelection(pattern, "Facing sector", draft.Bomb.strBombSectorPresentationOccurrenceId, true);
		float radius = float(draft.Bomb.fBombSectorRadiusM), half = float(draft.Bomb.fBombSectorHalfAngleDegrees);

		if (ImGui::InputFloat("Sector local radius (m)", &radius, .1f, 1.f, "%.2f"))
		{
			draft.Bomb.fBombSectorRadiusM = double(std::clamp(radius, .001f, 1000.f));
		}

		if (ImGui::InputFloat("Sector half angle (deg)", &half, .5f, 5.f, "%.2f"))
		{
			draft.Bomb.fBombSectorHalfAngleDegrees = double(std::clamp(half, .001f, 179.999f));
		}

		ImGui::TextWrapped(
			"At Duration end the Server removes the bomb inside the sector; outside it explodes and wipes the raid. Preview shows authored timing; Server Play performs the test.");
	}
}

// 피해 Result에 붙는 밀어내기 반응을 편집한다. 비활성화·탄도 전환은 서로 맞지 않는 높이·시간·방향 값을 기존 규칙대로 정리한다.
// 이곳은 m·ms·degree 입력만 보관하며 이동·항법·피격 반응의 실행 주체는 Server다.
void CKoukuSaydonActionWorkbench::Render_LogicKnockbackValues(KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft)
{
	bool knockback = draft.Push.fPushRangeM > 0.0 || draft.Push.fPushHeightM > 0.0;

	// 판단 1. ‘Knockback’의 값이 실제로 바뀐 경우에만 draft.Push.fPushRangeM에 knockback ? 2.0 : 0.0 값을 저장한다.
	if (ImGui::Checkbox("Knockback##KoukuLogicValue", &knockback))
	{
		draft.Push.fPushRangeM = knockback ? 2.0 : 0.0;
		draft.Push.iPushMs = knockback ? 242u : 0u;

		if (!knockback)
		{
			draft.Push.strPushDirection = "AWAY_FROM_BOSS";
			draft.Push.bForcePush = false;
			draft.Push.bPushCanLeaveArena = false;
			draft.Push.bPushBallistic = false;
			draft.Push.fPushYawOffsetDegrees = draft.Push.fPushHeightM = 0.0;
		}
	}

	if (knockback)
	{
		if (ImGui::Checkbox("Ballistic push##Logic", &draft.Push.bPushBallistic))
		{
			draft.Push.fPushHeightM = draft.Push.bPushBallistic ? 2.0 : 0.0;
			draft.Push.fPushRangeM = std::clamp(
				draft.Push.fPushRangeM,
				draft.Push.bPushBallistic ? 0.0 : .01,
				draft.Push.bPushBallistic ? 100.0 : 20.0);
			draft.Push.iPushMs = std::clamp(
				draft.Push.iPushMs,
				draft.Push.bPushBallistic ? 100u : 1u,
				draft.Push.bPushBallistic ? 5000u : MAX_EDITOR_TIME_MS);
		}

		const float maxDistance = draft.Push.bPushBallistic ? 100.f : 20.f;
		const int minTime = draft.Push.bPushBallistic ? 100 : 1;
		const int maxTime = draft.Push.bPushBallistic ? 5000 : static_cast<int>(MAX_EDITOR_TIME_MS);
		float distance = static_cast<float>(draft.Push.fPushRangeM);
		int timeMs = static_cast<int>(draft.Push.iPushMs);

		if (ImGui::InputFloat("Knockback distance (m)", &distance, .1f, 1.f, "%.2f"))
		{
			draft.Push.fPushRangeM = std::clamp(distance, draft.Push.bPushBallistic ? 0.f : .01f, maxDistance);
		}

		if (ImGui::InputInt("Knockback time (ms)", &timeMs, 10, 100))
		{
			draft.Push.iPushMs = static_cast<uint32_t>(std::clamp(timeMs, minTime, maxTime));
		}

		int direction = draft.Push.strPushDirection == "BOSS_FORWARD"        ? 1
						: draft.Push.strPushDirection == "AWAY_FROM_CONTACT" ? 2
																			 : 0;

		if (ImGui::Combo(
				"Push direction##Logic",
				&direction,
				"Away from boss\0Boss current forward\0Away from contact\0"))
		{
			draft.Push.strPushDirection = direction == 1   ? "BOSS_FORWARD"
										  : direction == 2 ? "AWAY_FROM_CONTACT"
														   : "AWAY_FROM_BOSS";

			if (direction != 1)
			{
				draft.Push.fPushYawOffsetDegrees = 0.0;
			}
		}

		if (direction == 1)
		{
			float yaw = static_cast<float>(draft.Push.fPushYawOffsetDegrees);

			if (ImGui::InputFloat("Push yaw offset (deg)", &yaw, 1.f, 15.f, "%.1f"))
			{
				draft.Push.fPushYawOffsetDegrees = std::clamp(yaw, -360.f, 360.f);
			}
		}

		ImGui::Checkbox("Force knockback reaction", &draft.Push.bForcePush);

		if (draft.Push.bPushBallistic)
		{
			float height = float(draft.Push.fPushHeightM);

			if (ImGui::DragFloat("Rise height (m)##Logic", &height, .05f, .01f, 100.f))
			{
				draft.Push.fPushHeightM = height;
			}
		}

		ImGui::Checkbox("Allow arena-edge fall", &draft.Push.bPushCanLeaveArena);
		ImGui::TextWrapped("Uses the Server hit reaction, navigation and collision rules.");
	}
}

// 공포 Result가 참조할 Scene Profile·Light·Effect·Sound와 지연을 한곳에서 설정한다. 선택 목록은 현재 문서의 stable ID를 사용한다.
// Effect를 해제하면 지연도 비우며, 지연 상한은 공포 지속시간에서 계산한다. 미완성 입력의 거부는 Apply 경계가 담당한다.
void CKoukuSaydonActionWorkbench::Render_LogicFearValues(KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft)
{
	int durationMs = static_cast<int>(draft.Outcome.iDurationMs);

	if (ImGui::InputInt("Fear duration ms", &durationMs, 100, 1000))
	{
		draft.Outcome.iDurationMs =
			static_cast<uint32_t>(std::clamp(durationMs, 1, static_cast<int>(MAX_EDITOR_TIME_MS)));
	}

	const auto* profile = Find_SceneProfile(m_DraftEditor.Read(), draft.Outcome.strSceneProfileId);

	// 판단 1. ‘Fear Scene Profile’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::BeginCombo(
			"Fear Scene Profile",
			profile ? profile->strDisplayName.c_str()
					: (draft.Outcome.strSceneProfileId.empty() ? "(none)" : "(missing saved profile)")))
	{
		// 판단 1-1. ‘(none)’에 선택 입력이 들어온 프레임에만 draft.Outcome.strSceneProfileId의 내용을 비운다.
		if (ImGui::Selectable("(none)", draft.Outcome.strSceneProfileId.empty()))
		{
			draft.Outcome.strSceneProfileId.clear();
		}

		for (const auto& item : m_DraftEditor.Read().SceneProfiles)
		{
			if (ImGui::Selectable(
					(item.strDisplayName + "##" + item.strSceneProfileId).c_str(),
					draft.Outcome.strSceneProfileId == item.strSceneProfileId))
			{
				draft.Outcome.strSceneProfileId = item.strSceneProfileId;
			}
		}

		ImGui::EndCombo();
	}

	const auto* effect = Find_PresentationResource(m_DraftEditor.Read(), draft.Outcome.strEffectResourceId);
	const auto* light = Find_PresentationResource(m_DraftEditor.Read(), draft.Outcome.strLightResourceId);

	if (ImGui::BeginCombo(
			"Fear Character Light",
			light ? light->strDisplayName.c_str()
				  : (draft.Outcome.strLightResourceId.empty() ? "(none)" : "(missing saved Light)")))
	{
		if (ImGui::Selectable("(none)", draft.Outcome.strLightResourceId.empty()))
		{
			draft.Outcome.strLightResourceId.clear();
		}

		for (const auto& item : m_DraftEditor.Read().PresentationResources)
		{
			if (item.eKind == KOUKU_SAYDON_PRESENTATION_KIND::LIGHT && item.strDefaultAnchorKind == "PLAYER" &&
				ImGui::Selectable(
					(item.strDisplayName + "##" + item.strResourceId).c_str(),
					draft.Outcome.strLightResourceId == item.strResourceId))
			{
				draft.Outcome.strLightResourceId = item.strResourceId;
			}
		}

		ImGui::EndCombo();
	}

	if (ImGui::BeginCombo(
			"Fear Effect",
			effect ? effect->strDisplayName.c_str()
				   : (draft.Outcome.strEffectResourceId.empty() ? "(none)" : "(missing saved Effect)")))
	{
		if (ImGui::Selectable("(none)", draft.Outcome.strEffectResourceId.empty()))
		{
			draft.Outcome.strEffectResourceId.clear();
			draft.Outcome.iEffectDelayMs = 0u;
		}

		for (const auto& item : m_DraftEditor.Read().PresentationResources)
		{
			if (item.eKind == KOUKU_SAYDON_PRESENTATION_KIND::EFFECT &&
				ImGui::Selectable(
					(item.strDisplayName + "##" + item.strResourceId).c_str(),
					draft.Outcome.strEffectResourceId == item.strResourceId))
			{
				draft.Outcome.strEffectResourceId = item.strResourceId;
			}
		}

		ImGui::EndCombo();
	}

	const auto* sound = Find_PresentationResource(m_DraftEditor.Read(), draft.Outcome.strSoundResourceId);

	if (ImGui::BeginCombo(
			"Fear Sound",
			sound ? sound->strDisplayName.c_str()
				  : (draft.Outcome.strSoundResourceId.empty() ? "(none)" : "(missing saved Sound)")))
	{
		if (ImGui::Selectable("(none)", draft.Outcome.strSoundResourceId.empty()))
		{
			draft.Outcome.strSoundResourceId.clear();
		}

		for (const auto& item : m_DraftEditor.Read().PresentationResources)
		{
			if (item.eKind == KOUKU_SAYDON_PRESENTATION_KIND::SOUND &&
				ImGui::Selectable(
					(item.strDisplayName + "##" + item.strResourceId).c_str(),
					draft.Outcome.strSoundResourceId == item.strResourceId))
			{
				draft.Outcome.strSoundResourceId = item.strResourceId;
			}
		}

		ImGui::EndCombo();
	}

	ImGui::BeginDisabled(draft.Outcome.strEffectResourceId.empty());
	int delayMs = static_cast<int>(draft.Outcome.iEffectDelayMs);

	if (ImGui::InputInt("Effect delay from Fear start ms", &delayMs, 100, 1000))
	{
		draft.Outcome.iEffectDelayMs = static_cast<uint32_t>(
			std::clamp(delayMs, 0, (std::max)(0, static_cast<int>(draft.Outcome.iDurationMs) - 1)));
	}

	ImGui::EndDisabled();
	ImGui::TextWrapped(
		"Server Fear locks movement and skills and plays the character's fear animation. The affected local player sees this Scene Profile and optional delayed Effect for the same duration. The optional Sound plays once when the delayed Effect starts. A full-screen face belongs to a Screen Effect resource.");
}

// World inventory의 대상 instance와 같은 Object 자원에 속한 저장 Motion을 짝지어 선택한다.
// 이 목록은 현재 Pattern의 배치 여부까지 거르지는 않는다. 대상 변경 시 맞지 않는 기존 Motion 선택을 비운다.
// World inventory의 포인터는 이 호출 안에서만 차용하고 실제 외부 World 문서나 재생 상태는 변경하지 않는다.
void CKoukuSaydonActionWorkbench::Render_LogicWorldMotionValues(
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft)
{
	const auto findWorld = [this](const string& id) -> const KOUKU_WORLD_SEQUENCE_RESOURCE*
	{
		const auto found = std::find_if(
			m_Workbench.m_WorldSequenceResources.begin(),
			m_Workbench.m_WorldSequenceResources.end(),
			[&id](const auto& row)
			{
				return !id.empty() && row.bEnabled && row.strInstanceId == id;
			});

		return found == m_Workbench.m_WorldSequenceResources.end() ? nullptr : &*found;
	};
	const auto* target = findWorld(draft.Attachment.strTargetWorldInstanceId);
	const char* targetLabel = target ? target->strDisplayName.c_str() : "(pick spawned World Object)";

	// 판단 1. ‘Target World Object’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::BeginCombo("Target World Object##KoukuMotionResult", targetLabel))
	{
		for (const auto& candidate : m_Workbench.m_WorldSequenceResources)
		{
			if (!candidate.bEnabled || candidate.strInstanceId.empty() || candidate.strObjectResourceId.empty())
			{
				continue;
			}

			const string label = candidate.strDisplayName + "##" + candidate.strInstanceId;

			if (ImGui::Selectable(label.c_str(), draft.Attachment.strTargetWorldInstanceId == candidate.strInstanceId))
			{
				draft.Attachment.strTargetWorldInstanceId = candidate.strInstanceId;
				target = &candidate;

				const auto* motion = findWorld(draft.Attachment.strMotionInstanceId);

				if (!motion || motion->strObjectResourceId != candidate.strObjectResourceId)
				{
					draft.Attachment.strMotionInstanceId.clear();
				}
			}
		}

		ImGui::EndCombo();
	}

	const auto* motion = findWorld(draft.Attachment.strMotionInstanceId);

	if (ImGui::BeginCombo(
			"Saved Motion##KoukuMotionResult",
			motion ? motion->strDisplayName.c_str() : "(pick same-object Motion)"))
	{
		if (target && !target->strObjectResourceId.empty())
		{
			for (const auto& candidate : m_Workbench.m_WorldSequenceResources)
			{
				if (candidate.bEnabled && !candidate.strInstanceId.empty() &&
					candidate.strObjectResourceId == target->strObjectResourceId &&
					ImGui::Selectable(
						(candidate.strDisplayName + "##" + candidate.strInstanceId).c_str(),
						draft.Attachment.strMotionInstanceId == candidate.strInstanceId))
				{
					draft.Attachment.strMotionInstanceId = candidate.strInstanceId;
				}
			}
		}

		ImGui::EndCombo();
	}

	ImGui::TextWrapped(
		"Server applies this saved Motion once per window to the existing target instance. Start that target in the WORLD lane first.");

	if (!target || !motion || target->strObjectResourceId.empty() ||
		target->strObjectResourceId != motion->strObjectResourceId)
	{
		ImGui::TextDisabled("Choose a target and Motion bound to the same World Object in this Area.");
	}
}

// OBJECT_CONTACT Trigger의 대상 배치를 Result의 반응 Motion 목록으로 옮긴다. 같은 대상에 이미 정한 Motion은 보존한다.
// 각 mapping은 World occurrence ID를 소유하며 선택 가능한 Motion은 해당 Object 자원이 같은 항목으로 제한한다.
void CKoukuSaydonActionWorkbench::Render_LogicContactMotionValues(
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft)
{
	const auto* pattern = Find_Pattern(m_DraftEditor.Read(), m_strSelectedPatternId);

	// 판단 1. ‘Copy targets from Trigger’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::BeginCombo("Copy targets from Trigger", "Choose OBJECT_CONTACT"))
	{
		if (pattern)
		{
			// 판단 1-1. mappings에 넣을 값은 pattern->LogicOccurrences의 각 항목에서 가져온다.
			for (const auto& window : pattern->LogicOccurrences)
			{
				const auto* trigger = Find_Logic(m_DraftEditor.Read(), window.strLogicId);

				// 판단 1-1-1. trigger의 멤버 strDisplayName에 접근하기 전에 참조할 대상이 있는지 확인한다.
				if (!trigger || trigger->strTriggerKind != "OBJECT_CONTACT")
				{
					continue;
				}

				if (ImGui::Selectable((trigger->strDisplayName + "##" + window.strOccurrenceId).c_str()))
				{
					vector<KOUKU_SAYDON_CONTACT_MOTION> mappings;

					for (const auto& target : trigger->BossMovement.TargetWorldOccurrenceIds)
					{
						const auto existing = std::find_if(
							draft.Contact.ContactMotions.begin(),
							draft.Contact.ContactMotions.end(),
							[&](const auto& row)
							{
								return row.strTargetWorldOccurrenceId == target;
							});

						mappings.push_back(
							existing == draft.Contact.ContactMotions.end() ? KOUKU_SAYDON_CONTACT_MOTION{target, {}}
																		   : *existing);
					}

					draft.Contact.ContactMotions = std::move(mappings);
				}
			}
		}

		ImGui::EndCombo();
	}

	for (auto& mapping : draft.Contact.ContactMotions)
	{
		const KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE* targetBox = nullptr;

		if (pattern)
		{
			for (const auto& row : pattern->WorldOccurrences)
			{
				if (row.strOccurrenceId == mapping.strTargetWorldOccurrenceId)
				{
					targetBox = &row;
					break;
				}
			}
		}

		const auto* world = targetBox ? Find_World(m_DraftEditor.Read(), targetBox->strWorldId) : nullptr;
		const auto targetResource = std::find_if(
			m_Workbench.m_WorldSequenceResources.begin(),
			m_Workbench.m_WorldSequenceResources.end(),
			[&](const auto& row)
			{
				return world && row.strInstanceId == world->strSequenceInstanceId;
			});
		const auto motionResource = std::find_if(
			m_Workbench.m_WorldSequenceResources.begin(),
			m_Workbench.m_WorldSequenceResources.end(),
			[&](const auto& row)
			{
				return row.strInstanceId == mapping.strMotionInstanceId;
			});

		ImGui::PushID(mapping.strTargetWorldOccurrenceId.c_str());
		ImGui::TextWrapped(
			"%s | %s",
			world ? world->strDisplayName.c_str() : "Missing WORLD placement",
			mapping.strTargetWorldOccurrenceId.c_str());

		if (ImGui::BeginCombo(
				"Reaction Motion",
				motionResource == m_Workbench.m_WorldSequenceResources.end() ? "Choose saved Motion"
																			 : motionResource->strDisplayName.c_str()))
		{
			for (const auto& candidate : m_Workbench.m_WorldSequenceResources)
			{
				if (targetResource != m_Workbench.m_WorldSequenceResources.end() && candidate.bEnabled &&
					!candidate.strInstanceId.empty() && !candidate.strObjectResourceId.empty() &&
					candidate.strObjectResourceId == targetResource->strObjectResourceId &&
					ImGui::Selectable(
						(candidate.strDisplayName + "##" + candidate.strInstanceId).c_str(),
						candidate.strInstanceId == mapping.strMotionInstanceId))
				{
					mapping.strMotionInstanceId = candidate.strInstanceId;
				}
			}

			ImGui::EndCombo();
		}

		ImGui::PopID();
	}

	ImGui::TextWrapped(
		"Choose a saved reaction Motion for every selected card placement. On contact, only the hit card receives its Motion. Use Flip for the center Trigger and Hop for the edge Trigger.");
}

// 접촉 Trigger의 판정 반경·타격 그룹·우선순위와 대상 World occurrence 목록을 편집한다. 동일한 저장 인스턴스의 개별 배치를 ID로 구별한다.
// 이 패널은 대상 선택만 기록하며 실제 접촉 여부와 한 타격 안의 우선순위 판정은 Server가 소비한다.
void CKoukuSaydonActionWorkbench::Render_LogicObjectContactValues(
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft)
{
	float radius = static_cast<float>(draft.Attachment.fTargetRadiusM);

	if (ImGui::InputFloat("Card target radius (m)", &radius, .1f, 1.f, "%.2f"))
	{
		draft.Attachment.fTargetRadiusM = std::clamp(radius, .01f, 1000.f);
	}

	char group[256]{};

	Copy_Text(group, std::size(group), draft.Contact.strContactGroupId);

	// 판단 1. ‘Strike group (optional)’의 값이 실제로 바뀐 경우에만 draft.Contact.strContactGroupId에 group 값을 저장한다.
	if (ImGui::InputText("Strike group (optional)", group, std::size(group)))
	{
		draft.Contact.strContactGroupId = group;
	}

	int priority = static_cast<int>(draft.Contact.iContactPriority);

	if (ImGui::InputInt("Contact priority", &priority))
	{
		draft.Contact.iContactPriority = static_cast<uint32_t>(std::clamp(priority, 0, 1000));
	}

	ImGui::SeparatorText("Target card placements");

	const auto* pattern = Find_Pattern(m_DraftEditor.Read(), m_strSelectedPatternId);

	if (pattern)
	{
		for (const auto& worldBox : pattern->WorldOccurrences)
		{
			const auto* world = Find_World(m_DraftEditor.Read(), worldBox.strWorldId);
			const auto resource = std::find_if(
				m_Workbench.m_WorldSequenceResources.begin(),
				m_Workbench.m_WorldSequenceResources.end(),
				[&](const auto& row)
				{
					return world && row.strInstanceId == world->strSequenceInstanceId && row.bEnabled &&
						   !row.strObjectResourceId.empty();
				});

			// 판단 2. m_Workbench.m_WorldSequenceResources의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
			if (resource == m_Workbench.m_WorldSequenceResources.end())
			{
				continue;
			}

			bool selected = std::find(
								draft.BossMovement.TargetWorldOccurrenceIds.begin(),
								draft.BossMovement.TargetWorldOccurrenceIds.end(),
								worldBox.strOccurrenceId) != draft.BossMovement.TargetWorldOccurrenceIds.end();

			if (ImGui::Checkbox((world->strDisplayName + " | " + worldBox.strOccurrenceId).c_str(), &selected))
			{
				Set_ObjectContactTargetSelection(*pattern, draft, worldBox.strOccurrenceId, selected);
			}
		}
	}
}

// Albion 원형 공격의 플레이어별 배치와 아레나 무작위 배치 입력을 편집한다. 개수가 0 또는 1로 바뀔 때 불필요해지는 반경을 함께 정리한다.
// 반경·높이 허용차·간격은 m, 수명은 ms이며 이곳에서는 배치 위치를 계산하거나 객체를 생성하지 않는다.
void CKoukuSaydonActionWorkbench::Render_LogicAlbionCircleValues(
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft)
{
	Render_AttackHitTemplates("Circle impact hits", draft.Tracking.FixedHits);
	int playerSelection = draft.PlayerEffects.bRandomPlayerOnly ? 1 : 0;

	// 판단 1. ‘Player selection’의 값이 실제로 바뀐 경우에만 draft.PlayerEffects.bRandomPlayerOnly에 playerSelection
	// == 1 값을 저장한다.
	if (ImGui::Combo("Player selection", &playerSelection, "Every living player\0One random living player\0"))
	{
		draft.PlayerEffects.bRandomPlayerOnly = playerSelection == 1;

		if (draft.PlayerEffects.bRandomPlayerOnly)
		{
			draft.PlayerEffects.iCountPerPlayer = 1u;
			draft.PlayerEffects.fPlayerEffectRadiusM = 0.0;
		}
	}

	ImGui::BeginDisabled(draft.PlayerEffects.bRandomPlayerOnly);
	int count = static_cast<int>(draft.PlayerEffects.iCountPerPlayer);

	if (ImGui::InputInt("Circles per living player", &count))
	{
		draft.PlayerEffects.iCountPerPlayer = static_cast<uint32_t>(std::clamp(count, 1, 8));

		if (draft.PlayerEffects.iCountPerPlayer == 1u)
		{
			draft.PlayerEffects.fPlayerEffectRadiusM = 0.0;
		}
		else if (draft.PlayerEffects.fPlayerEffectRadiusM <= 0.0)
		{
			draft.PlayerEffects.fPlayerEffectRadiusM = 2.0;
		}
	}

	float radius = static_cast<float>(draft.PlayerEffects.fPlayerEffectRadiusM);

	if (draft.PlayerEffects.iCountPerPlayer > 1u && ImGui::InputFloat("Ring radius (m)", &radius, .25f, 1.f))
	{
		draft.PlayerEffects.fPlayerEffectRadiusM = std::clamp(radius, .01f, 20.f);
	}

	ImGui::EndDisabled();
	int arenaCount = static_cast<int>(draft.PlayerEffects.iArenaRandomCount);

	if (ImGui::InputInt("Random arena circles", &arenaCount))
	{
		draft.PlayerEffects.iArenaRandomCount = static_cast<uint32_t>(std::clamp(arenaCount, 0, 32));

		if (draft.PlayerEffects.iArenaRandomCount == 0u)
		{
			draft.PlayerEffects.fArenaRandomRadiusM = 0.0;
			draft.PlayerEffects.fArenaHeightToleranceM = 0.0;
			draft.PlayerEffects.fArenaMinimumSpacingM = 0.0;
		}
		else
		{
			if (draft.PlayerEffects.fArenaRandomRadiusM <= 0.0)
			{
				draft.PlayerEffects.fArenaRandomRadiusM = 14.0;
			}

			if (draft.PlayerEffects.fArenaHeightToleranceM <= 0.0)
			{
				draft.PlayerEffects.fArenaHeightToleranceM = 1.0;
			}

			if (draft.PlayerEffects.fArenaMinimumSpacingM <= 0.0)
			{
				draft.PlayerEffects.fArenaMinimumSpacingM = 3.2;
			}
		}
	}

	if (draft.PlayerEffects.iArenaRandomCount > 0u)
	{
		float arenaRadius = static_cast<float>(draft.PlayerEffects.fArenaRandomRadiusM);

		if (ImGui::InputFloat("Arena radius (m)", &arenaRadius, .5f, 1.f))
		{
			draft.PlayerEffects.fArenaRandomRadiusM = std::clamp(arenaRadius, .01f, 100.f);
		}

		float heightTolerance = static_cast<float>(draft.PlayerEffects.fArenaHeightToleranceM);

		if (ImGui::InputFloat("Ground height tolerance (m)", &heightTolerance, .1f, 1.f))
		{
			draft.PlayerEffects.fArenaHeightToleranceM = std::clamp(heightTolerance, .01f, 10.f);
		}

		float minimumSpacing = static_cast<float>(draft.PlayerEffects.fArenaMinimumSpacingM);

		if (ImGui::InputFloat("Arena circle spacing (m)", &minimumSpacing, .1f, 1.f))
		{
			draft.PlayerEffects.fArenaMinimumSpacingM = std::clamp(minimumSpacing, .01f, 20.f);
		}
	}

	int lifetime = static_cast<int>(draft.PlayerEffects.iEffectLifetimeMs);

	if (ImGui::InputInt("Effect lifetime (ms)", &lifetime))
	{
		draft.PlayerEffects.iEffectLifetimeMs = static_cast<uint32_t>(std::clamp(lifetime, 1, 600000));
	}
}

// 미로 진입 Effect를 플레이어 슬롯 순서대로 편집한다. 같은 Logic 정의를 쓰는 가장 늦은 Trigger 이후에 시작하는 고정 MAP Effect만 허용한다.
// 삭제 뒤 같은 index를 다시 처리하고 ImGui ID를 먼저 닫아 다음 행과 UI 스택을 함께 보존한다.
void CKoukuSaydonActionWorkbench::Render_LogicMazeEntryValues(
	const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& logic, KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft)
{
	const auto* pattern = Find_Pattern(m_DraftEditor.Read(), m_strSelectedPatternId);
	uint32_t latestTriggerStartMs = 0u;

	if (pattern)
	{
		for (const auto& box : pattern->LogicOccurrences)
		{
			if (box.strLogicId == logic.strLogicId)
			{
				latestTriggerStartMs = (std::max)(latestTriggerStartMs, box.iStartMs);
			}
		}
	}

	for (size_t i = 0u; i < draft.PlayerEffects.PlayerEntryEffectOccurrenceIds.size();)
	{
		ImGui::PushID(static_cast<int>(i));
		ImGui::Text("Player %zu: %s", i + 1u, draft.PlayerEffects.PlayerEntryEffectOccurrenceIds[i].c_str());
		ImGui::SameLine();

		// 판단 1. ‘Remove’에 선택 입력이 들어온 프레임에만 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (ImGui::SmallButton("Remove"))
		{
			draft.PlayerEffects.PlayerEntryEffectOccurrenceIds.erase(
				draft.PlayerEffects.PlayerEntryEffectOccurrenceIds.begin() + i);
			ImGui::PopID();
			continue;
		}

		ImGui::SameLine();
		ImGui::BeginDisabled(i == 0u);

		if (ImGui::SmallButton("Up"))
		{
			std::swap(
				draft.PlayerEffects.PlayerEntryEffectOccurrenceIds[i],
				draft.PlayerEffects.PlayerEntryEffectOccurrenceIds[i - 1u]);
		}

		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::BeginDisabled(i + 1u == draft.PlayerEffects.PlayerEntryEffectOccurrenceIds.size());

		if (ImGui::SmallButton("Down"))
		{
			std::swap(
				draft.PlayerEffects.PlayerEntryEffectOccurrenceIds[i],
				draft.PlayerEffects.PlayerEntryEffectOccurrenceIds[i + 1u]);
		}

		ImGui::EndDisabled();
		ImGui::PopID();
		++i;
	}

	ImGui::BeginDisabled(!pattern || draft.PlayerEffects.PlayerEntryEffectOccurrenceIds.size() >= 4u);

	if (ImGui::BeginCombo("Add entry Effect", "Choose a fixed MAP Effect"))
	{
		if (pattern)
		{
			for (const auto& box : pattern->PresentationOccurrences)
			{
				const auto* resource = Find_PresentationResource(m_DraftEditor.Read(), box.strResourceId);

				// 판단 2. resource의 멤버 strDisplayName에 접근하기 전에 참조할 대상이 있는지 확인한다.
				if (!resource || resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT ||
					box.Anchor.strAnchorKind != "MAP" || box.Anchor.bFollowBoss || !box.Anchor.strBone.empty() ||
					box.Anchor.strBoneTarget != "BODY" || !box.Anchor.strWorldId.empty() ||
					!box.Anchor.strWorldOccurrenceId.empty() || box.Anchor.iWorldEmissionIndex != 0u ||
					!box.Anchor.strLogicOccurrenceId.empty() || box.iStartMs < latestTriggerStartMs ||
					std::find(
						draft.PlayerEffects.PlayerEntryEffectOccurrenceIds.begin(),
						draft.PlayerEffects.PlayerEntryEffectOccurrenceIds.end(),
						box.strOccurrenceId) != draft.PlayerEffects.PlayerEntryEffectOccurrenceIds.end())
				{
					continue;
				}

				const string label =
					resource->strDisplayName + " | " + std::to_string(box.iStartMs) + " ms | " + box.strOccurrenceId;

				if (ImGui::Selectable(label.c_str()))
				{
					draft.PlayerEffects.PlayerEntryEffectOccurrenceIds.push_back(box.strOccurrenceId);
				}
			}
		}

		ImGui::EndCombo();
	}

	ImGui::EndDisabled();
}

// Albion 공중 동작의 phase와 그 phase가 사용하는 높이·상승시간·대상 위치 정책을 편집한다. phase 변경은 이전 phase의 전용 값을 함께 초기화한다.
// 선택 시 고정되는 지면 Effect 그룹과 나중에 플레이어를 다시 읽는 정책을 구별하며 실제 위치 선택은 재생 owner가 맡는다.
void CKoukuSaydonActionWorkbench::Render_LogicAirborneValues(
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft, const string_view colliderPatternId)
{
	// 판단 1. ‘Airborne phase’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::BeginCombo("Airborne phase", draft.Airborne.strAirbornePhase.c_str()))
	{
		for (const char* phase : {"SELECT_PLAYER", "JUMP", "APPEAR_PLAYER", "DISAPPEAR", "CENTER", "SLAM"})
		{
			if (ImGui::Selectable(phase, draft.Airborne.strAirbornePhase == phase) &&
				draft.Airborne.strAirbornePhase != phase)
			{
				draft.Airborne.strAirbornePhase = phase;
				draft.Airborne.fAirborneHeightM = 0.0;
				draft.Airborne.iAirborneDurationMs = 0u;
				draft.BossMovement.TeleportPosition = {};
				draft.Airborne.strAirborneTargetPositionPolicy = "APPEAR";
				draft.SelectedFlight.strSelectedEffectGroupId.clear();
			}
		}

		ImGui::EndCombo();
	}

	if (draft.Airborne.strAirbornePhase == "SELECT_PLAYER")
	{
		if (ImGui::BeginCombo(
				"Capture target position",
				draft.Airborne.strAirborneTargetPositionPolicy == "SELECT" ? "On selection" : "On appearance"))
		{
			if (ImGui::Selectable("On appearance", draft.Airborne.strAirborneTargetPositionPolicy == "APPEAR"))
			{
				draft.Airborne.strAirborneTargetPositionPolicy = "APPEAR";
				draft.SelectedFlight.strSelectedEffectGroupId.clear();
			}

			if (ImGui::Selectable("On selection", draft.Airborne.strAirborneTargetPositionPolicy == "SELECT"))
			{
				draft.Airborne.strAirborneTargetPositionPolicy = "SELECT";
			}

			ImGui::EndCombo();
		}

		if (draft.Airborne.strAirborneTargetPositionPolicy == "SELECT")
		{
			const auto* pattern = Find_Pattern(
				m_DraftEditor.Read(),
				colliderPatternId.empty() ? m_strSelectedPatternId : colliderPatternId);

			if (ImGui::BeginCombo(
					"Effect group at selected point",
					draft.SelectedFlight.strSelectedEffectGroupId.empty()
						? "(none)"
						: draft.SelectedFlight.strSelectedEffectGroupId.c_str()))
			{
				if (ImGui::Selectable("(none)", draft.SelectedFlight.strSelectedEffectGroupId.empty()))
				{
					draft.SelectedFlight.strSelectedEffectGroupId.clear();
				}

				unordered_set<string> shown;

				if (pattern)
				{
					for (const auto& box : pattern->PresentationOccurrences)
					{
						const auto* resource = Find_PresentationResource(m_DraftEditor.Read(), box.strResourceId);

						// 판단 2. shown의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
						if (!resource || resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT ||
							box.Anchor.strAnchorKind != "MAP" || box.Anchor.bFollowBoss ||
							box.strSelectionGroupId.empty() || !shown.insert(box.strSelectionGroupId).second)
						{
							continue;
						}

						const string label = resource->strDisplayName + "##selected-ground:" + box.strSelectionGroupId;

						if (ImGui::Selectable(
								label.c_str(),
								draft.SelectedFlight.strSelectedEffectGroupId == box.strSelectionGroupId))
						{
							draft.SelectedFlight.strSelectedEffectGroupId = box.strSelectionGroupId;
						}
					}
				}

				ImGui::EndCombo();
			}
		}
	}

	if (draft.Airborne.strAirbornePhase == "JUMP" || draft.Airborne.strAirbornePhase == "APPEAR_PLAYER")
	{
		ImGui::InputDouble("Airborne height (m)", &draft.Airborne.fAirborneHeightM, .1, 1.0, "%.6f");
	}

	if (draft.Airborne.strAirbornePhase == "JUMP")
	{
		int duration = int(draft.Airborne.iAirborneDurationMs);

		if (ImGui::InputInt("Rise time (ms, 0 = start high)", &duration))
		{
			draft.Airborne.iAirborneDurationMs = uint32_t(std::clamp(duration, 0, 600000));
		}
	}

	if (draft.Airborne.strAirbornePhase == "CENTER")
	{
		ImGui::InputScalarN(
			"Center destination XYZ (m)",
			ImGuiDataType_Double,
			draft.BossMovement.TeleportPosition.data(),
			3,
			nullptr,
			nullptr,
			"%.3f");
	}
}

// DURATION 패널의 종류 선택과 종류별 입력 호출을 조정한다. 종류가 바뀌면 원래 Logic의 ID·이름·타입만 남기고 해당 종류 기본값을 넣는다.
// 하위 입력 함수는 같은 draft를 차용하므로 ImGui ID 범위와 위젯 호출 순서를 여기서 바꾸지 않는다.
void CKoukuSaydonActionWorkbench::Render_LogicJudgementValues(
	const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& logic,
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft,
	const string_view colliderPatternId)
{
	// 판단 1. ‘Judgement kind’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::BeginCombo(
			"Judgement kind##KoukuLogicValue",
			draft.strJudgementKind.empty() ? "(name only)" : draft.strJudgementKind.c_str()))
	{
		if (ImGui::Selectable("(name only)", draft.strJudgementKind.empty()))
		{
			draft =
				KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION{logic.strLogicId, logic.strDisplayName, logic.strLogicType};
		}

		for (const char_t* const kind : KOUKU_SAYDON_JUDGEMENT_KINDS)
		{
			if (ImGui::Selectable(kind, draft.strJudgementKind == kind) && draft.strJudgementKind != kind)
			{
				draft = KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION{
					logic.strLogicId,
					logic.strDisplayName,
					logic.strLogicType};
				draft.strJudgementKind = kind;

				if ("GAZE_REAL_BOSS" == draft.strJudgementKind)
				{
					draft.Region.fHalfAngleDegrees = 45.0;
					draft.Region.fMaxDistanceM = 30.0;
				}
				else if ("EXTERNAL_SIGNAL" == draft.strJudgementKind || "COUNTER_WINDOW" == draft.strJudgementKind)
				{
					draft.Judgement.bEndsPatternOnSuccess = true;
				}
				else if ("SHOWTIME_PLAYER_TARGETS" == draft.strJudgementKind)
				{
					draft.Tracking.iSpawnIntervalMs = 2000u;
					draft.Tracking.fFollowSpeedScale = .5;
				}
				else if ("PURSUIT_PROJECTILES" == draft.strJudgementKind)
				{
					draft.Pursuit.fPursuitSpeedMps = 3.0;
					draft.Pursuit.fContactRadiusM = .4;
					draft.Pursuit.fSpawnRadiusM = 2.0;
					draft.Pursuit.bPursuitHoming = true;
				}
				else if ("CROSS_DIRECTION_CLONES" == draft.strJudgementKind)
				{
					draft.Clones.DirectionPatternIds.resize(4u);
					draft.Clones.strCloneEndStageId = "STAGE_1";
				}
				else if ("PATTERN_COMPLETION_COUNT" == draft.strJudgementKind)
				{
					draft.PatternCompletion.iCompletionCount = 1u;
				}
				else if ("BINGO_COMPLETED_LINES" == draft.strJudgementKind)
				{
					draft.Judgement.iThreshold = 3u;
				}
				else if ("STAGGER_WINDOW" == draft.strJudgementKind)
				{
					draft.Judgement.iThreshold = 1000u;
					draft.Judgement.fShieldArcDegrees = 90.0;
					draft.Judgement.bEndsPatternOnSuccess = true;
				}
			}
		}

		ImGui::EndCombo();
	}

	if ("ROULETTE_CARD_MATCH" == draft.strJudgementKind)
	{
		Render_LogicRouletteRegionValues(draft);
	}
	else if ("OBJECT_OVERLAP" == draft.strJudgementKind)
	{
		if (ImGui::BeginCombo(
				"Target World Object##KoukuObjectOverlap",
				draft.Attachment.strTargetWorldInstanceId.empty() ? "(pick saved target)"
																  : draft.Attachment.strTargetWorldInstanceId.c_str()))
		{
			for (const auto& candidate : m_Workbench.m_WorldSequenceResources)
			{
				if (candidate.bEnabled && !candidate.strInstanceId.empty() && !candidate.strObjectResourceId.empty() &&
					ImGui::Selectable(
						(candidate.strDisplayName + "##" + candidate.strInstanceId).c_str(),
						draft.Attachment.strTargetWorldInstanceId == candidate.strInstanceId))
				{
					draft.Attachment.strTargetWorldInstanceId = candidate.strInstanceId;
				}
			}

			ImGui::EndCombo();
		}

		float radius = static_cast<float>(draft.Attachment.fTargetRadiusM);

		if (ImGui::InputFloat("Target radius (m)##KoukuObjectOverlap", &radius, .1f, 1.f, "%.2f"))
		{
			draft.Attachment.fTargetRadiusM = std::clamp(radius, .01f, 1000.f);
		}

		if (ImGui::BeginCombo("Overlap outcome##KoukuObjectOverlap", draft.Judgement.strInsideOutcome.c_str()))
		{
			for (const char* outcome : {"SUCCESS", "FAIL"})
			{
				if (ImGui::Selectable(outcome, draft.Judgement.strInsideOutcome == outcome))
				{
					draft.Judgement.strInsideOutcome = outcome;
				}
			}

			ImGui::EndCombo();
		}

		ImGui::TextWrapped(
			"The Server checks linked Colliders against this authored fixed circle every tick. First overlap runs the selected Result once; no overlap runs Timeout. Keep one static target WORLD box alive for the whole window. Animation pose does not change this circle.");
	}
	else if ("EXTERNAL_SIGNAL" == draft.strJudgementKind)
	{
		ImGui::Checkbox("End Pattern on success", &draft.Judgement.bEndsPatternOnSuccess);
		ImGui::TextWrapped(
			"Waits for COMPLETE_LOGIC_WINDOW from a contact Trigger. Success runs this window's Results and cancels its Timeout. Without a signal, Timeout runs at the deadline.");
	}
	else if ("COUNTER_WINDOW" == draft.strJudgementKind)
	{
		ImGui::Checkbox("End Pattern on counter success", &draft.Judgement.bEndsPatternOnSuccess);
		ImGui::TextWrapped(
			"A Server-approved counter hit during this window runs Success. Connect a FOLLOWUP_PATTERN Result to play groggy; without a counter the window runs Timeout.");
	}
	else if ("CARD_DICE_BIND" == draft.strJudgementKind)
	{
		if (Kouku_LogicHasPursuitPolicy(draft) ||
			(logic.strJudgementKind == "CARD_DICE_BIND" && Kouku_LogicHasPursuitPolicy(logic)))
		{
			Render_LogicPursuitValues(draft);
		}
	}
	else if ("PURSUIT_PROJECTILES" == draft.strJudgementKind)
	{
		Render_LogicPursuitValues(draft);
	}
	else if ("SHOWTIME_PLAYER_TARGETS" == draft.strJudgementKind)
	{
		Render_LogicShowtimeValues(draft, colliderPatternId);
	}
	else if ("CROSS_DIRECTION_CLONES" == draft.strJudgementKind)
	{
		Render_LogicCrossDirectionValues(draft);
	}
	else if ("BOSS_RANDOM_TARGET" == draft.strJudgementKind)
	{
		const auto* pattern =
			Find_Pattern(m_DraftEditor.Read(), colliderPatternId.empty() ? m_strSelectedPatternId : colliderPatternId);

		if (ImGui::BeginCombo(
				"Target-facing Effect",
				draft.Tracking.strTrackingPresentationOccurrenceId.empty()
					? "(select Effect)"
					: draft.Tracking.strTrackingPresentationOccurrenceId.c_str()))
		{
			if (pattern)
			{
				for (const auto& box : pattern->PresentationOccurrences)
				{
					const auto* resource = Find_PresentationResource(m_DraftEditor.Read(), box.strResourceId);

					// 판단 2. resource의 멤버 strDisplayName에 접근하기 전에 참조할 대상이 있는지 확인한다.
					if (!resource || resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT ||
						box.Anchor.strAnchorKind != "BOSS" || !box.Anchor.bFollowBoss || !box.Anchor.strBone.empty() ||
						!box.Anchor.strAnchorPresentationOccurrenceId.empty())
					{
						continue;
					}

					const auto label = resource->strDisplayName + "##" + box.strOccurrenceId;

					if (ImGui::Selectable(
							label.c_str(),
							draft.Tracking.strTrackingPresentationOccurrenceId == box.strOccurrenceId))
					{
						draft.Tracking.strTrackingPresentationOccurrenceId = box.strOccurrenceId;
					}
				}
			}

			ImGui::EndCombo();
		}

		if (draft.Tracking.strTrackingPresentationOccurrenceId.empty())
		{
			ImGui::TextDisabled("Connect a Boss-following Effect before Play Pattern.");
		}

		ImGui::TextWrapped(
			"Selects one living player when this Duration starts. The head marker and selected Effect follow that target until the Duration ends. The boss body keeps its authored direction.");
	}
	else if ("BOSS_TRACK_TARGET" == draft.strJudgementKind)
	{
		Render_LogicTrackTargetValues(draft, colliderPatternId);
	}
	else if ("ATTACHMENT_HOLD" == draft.strJudgementKind)
	{
		ImGui::TextWrapped(
			"Keeps captured players attached until this window ends. It has no Collider or outcome slots. Select this window in the capture Trigger's Hold connection.");
	}
	else if ("INVULNERABILITY_ZONE" == draft.strJudgementKind)
	{
		int exactPlayers = static_cast<int>(draft.Judgement.iThreshold);

		if (ImGui::InputInt("Exact players (0: unrestricted)##KoukuLogicValue", &exactPlayers))
		{
			draft.Judgement.iThreshold = static_cast<uint32_t>(std::clamp(exactPlayers, 0, 4));
		}

		ImGui::TextWrapped(
			"Each linked Collider protects only while exactly this many living, judgeable players occupy it. Zero allows any count. Leaving or a different count removes this Pattern's protection immediately.");
		ImGui::TextWrapped(
			"Linked Colliders block instant death, fear and percentage damage from this Pattern during the window. The Server repeats the blue immunity word every two seconds. This window has no Result slots.");
	}
	else if ("AREA_OVERLAP" == draft.strJudgementKind)
	{
		if (ImGui::BeginCombo("Inside outcome", draft.Judgement.strInsideOutcome.c_str()))
		{
			for (const char* outcome : {"SUCCESS", "FAIL"})
			{
				if (ImGui::Selectable(outcome, draft.Judgement.strInsideOutcome == outcome))
				{
					draft.Judgement.strInsideOutcome = outcome;
				}
			}

			ImGui::EndCombo();
		}

		bool pulse = draft.Contact.iRepeatIntervalMs != 0u;

		if (ImGui::Checkbox("Repeat results while touching", &pulse))
		{
			draft.Contact.iRepeatIntervalMs = pulse ? 100u : 0u;
		}

		if (pulse)
		{
			int interval = static_cast<int>(draft.Contact.iRepeatIntervalMs);

			if (ImGui::InputInt("Result tick interval (ms)", &interval, 10, 100))
			{
				draft.Contact.iRepeatIntervalMs =
					static_cast<uint32_t>(std::clamp(interval, 34, int(MAX_EDITOR_TIME_MS)));
			}

			ImGui::TextWrapped(
				"While this Duration is alive, each touching player receives the selected Result slot at this interval. Tune damage, madness and knockback in the connected Results below.");
		}
		else
		{
			ImGui::TextDisabled("At the window end, inside runs this Result slot; outside runs Timeout.");
		}
	}
	else if ("GAZE_REAL_BOSS" == draft.strJudgementKind)
	{
		float halfAngle = static_cast<float>(draft.Region.fHalfAngleDegrees);

		if (ImGui::InputFloat("Half angle deg##KoukuLogicValue", &halfAngle, 1.f, 5.f, "%.1f"))
		{
			draft.Region.fHalfAngleDegrees = std::clamp(halfAngle, 1.f, 180.f);
		}

		float distance = static_cast<float>(draft.Region.fMaxDistanceM);

		if (ImGui::InputFloat("Max distance m##KoukuLogicValue", &distance, 1.f, 5.f, "%.1f"))
		{
			draft.Region.fMaxDistanceM = std::clamp(distance, 0.f, 1000.f);
		}

		if (ImGui::BeginCombo("Facing boss outcome##KoukuLogicValue", draft.Judgement.strInsideOutcome.c_str()))
		{
			for (const char* outcome : {"SUCCESS", "FAIL"})
			{
				if (ImGui::Selectable(outcome, draft.Judgement.strInsideOutcome == outcome))
				{
					draft.Judgement.strInsideOutcome = outcome;
				}
			}

			ImGui::EndCombo();
		}

		if (ImGui::Checkbox("Judge gaze during window", &draft.Judgement.bGazeDuringWindow) &&
			draft.Judgement.bGazeDuringWindow)
		{
			draft.Judgement.strInsideOutcome = "FAIL";
		}

		if (draft.Judgement.bGazeDuringWindow)
		{
			draft.Judgement.strInsideOutcome = "FAIL";
			ImGui::TextWrapped(
				"During this Duration, looking at the real boss runs Fail once per player. Facing uses the player's view direction. Success and Timeout are unused.");
		}
		else
		{
			ImGui::TextDisabled(
				"At the window end, the real boss inside this cone runs the selected Result slot; outside runs the opposite slot.");
		}
	}
	else if ("POSE_INPUT" == draft.strJudgementKind)
	{
		const size_t poseIndex = (std::min<size_t>)(draft.Judgement.iPoseIndex, DANCE_POSE_LABELS.size() - 1u);

		if (ImGui::BeginCombo("Pose##KoukuLogicValue", DANCE_POSE_LABELS[poseIndex]))
		{
			for (size_t index = 0u; index < DANCE_POSE_LABELS.size(); ++index)
			{
				if (ImGui::Selectable(DANCE_POSE_LABELS[index], poseIndex == index))
				{
					draft.Judgement.iPoseIndex = static_cast<uint32_t>(index);
				}
			}

			ImGui::EndCombo();
		}

		ImGui::TextDisabled("The boss pose the window shows; players answer through their shuffled Q/W/E/R slots.");
	}
	else if ("PATTERN_COMPLETION_COUNT" == draft.strJudgementKind)
	{
		int count = static_cast<int>(draft.PatternCompletion.iCompletionCount);

		if (ImGui::SliderInt(
				"Completed patterns",
				&count,
				1,
				(std::max)(1, static_cast<int>(draft.PatternCompletion.PatternIds.size()))))
		{
			draft.PatternCompletion.iCompletionCount = static_cast<uint32_t>(count);
		}

		// 판단 3. draft.PatternCompletion.PatternIds에 넣을 값은 m_DraftEditor.Read().Patterns의 각 항목에서 가져온다.
		for (const auto& pattern : m_DraftEditor.Read().Patterns)
		{
			auto selected = std::find(
				draft.PatternCompletion.PatternIds.begin(),
				draft.PatternCompletion.PatternIds.end(),
				pattern.strPatternId);
			bool included = selected != draft.PatternCompletion.PatternIds.end();
			ImGui::PushID(pattern.strPatternId.c_str());

			if (ImGui::Checkbox(pattern.strDisplayName.c_str(), &included))
			{
				if (included && draft.PatternCompletion.PatternIds.size() < 16u)
				{
					draft.PatternCompletion.PatternIds.push_back(pattern.strPatternId);
				}
				else if (!included)
				{
					draft.PatternCompletion.PatternIds.erase(selected);
				}

				draft.PatternCompletion.iCompletionCount =
					(std::min)(draft.PatternCompletion.iCompletionCount,
							   static_cast<uint32_t>(draft.PatternCompletion.PatternIds.size()));
			}

			ImGui::PopID();
		}

		ImGui::TextWrapped(
			"Success fires after this many actual Server pattern completions. Duration does not advance the phase.");
	}
	else if ("BINGO_BOARD" == draft.strJudgementKind)
	{
		if (ImGui::BeginCombo("Active mode", draft.Bingo.strBingoActiveMode.c_str()))
		{
			for (const char* mode : {"ENCOUNTER", "WINDOW"})
			{
				if (ImGui::Selectable(mode, draft.Bingo.strBingoActiveMode == mode))
				{
					draft.Bingo.strBingoActiveMode = mode;
				}
			}

			ImGui::EndCombo();
		}

		const auto input = [](const char* label, uint32_t& value, int minimum, int maximum)
		{
			int edit = static_cast<int>(value);

			if (ImGui::InputInt(label, &edit, 100, 1000))
			{
				value = static_cast<uint32_t>(std::clamp(edit, minimum, maximum));
			}
		};

		input("First bomb delay (ms)", draft.Bingo.iBingoFirstBombDelayMs, 0, 600000);
		input("Bomb interval (ms)", draft.Bingo.iBingoBombIntervalMs, 1, 600000);
		input("Head mark duration (ms)", draft.Bingo.iBingoBombMarkMs, 1, 600000);
		input("Drop delay (ms)", draft.Bingo.iBingoBombDropDelayMs, 1, 600000);
		input("Planted bomb fuse (ms)", draft.Bingo.iBingoBombFuseMs, 250, 80000);
		input("Initial black cells", draft.Bingo.iBingoInitialMarkedCells, 0, 25);
		ImGui::TextWrapped(
			"ENCOUNTER schedules bombs until the battle ends. WINDOW uses this Logic box's Start and Lifetime. Existing bombs finish after the window closes.");
		ImGui::TextWrapped(
			"First delay starts when the board window opens. Interval is measured between head marks; every third mark runs the special Parent. Initial cells are chosen when the board starts.");
		ImGui::TextDisabled("Mark + drop + fuse must fit within four bomb intervals.");
	}
	else if ("BINGO_COMPLETED_LINES" == draft.strJudgementKind)
	{
		int lines = static_cast<int>(draft.Judgement.iThreshold);

		if (ImGui::InputInt("Completed red rows / columns", &lines))
		{
			draft.Judgement.iThreshold = static_cast<uint32_t>(std::clamp(lines, 1, 10));
		}

		ImGui::TextWrapped(
			"Judges the board at the special third-bomb checkpoint. Connect Success to a Result. Separately, each newly completed unused row or column grants the Server board reward.");
	}
	else if ("STAGGER_WINDOW" == draft.strJudgementKind)
	{
		int32_t threshold = static_cast<int32_t>((std::min<uint32_t>)(draft.Judgement.iThreshold, 2000000000u));

		if (ImGui::InputInt("Damage threshold##KoukuLogicValue", &threshold, 100, 1000))
		{
			draft.Judgement.iThreshold = static_cast<uint32_t>((std::max)(1, threshold));
		}

		float arc = static_cast<float>(draft.Judgement.fShieldArcDegrees);

		if (ImGui::InputFloat("Shield arc deg##KoukuLogicValue", &arc, 5.f, 15.f, "%.1f"))
		{
			draft.Judgement.fShieldArcDegrees = std::clamp(arc, 0.f, 360.f);
		}

		float normalYaw = static_cast<float>(draft.Judgement.fNormalYawOffsetDegrees);

		if (ImGui::InputFloat("Shield normal yaw offset (degrees)", &normalYaw, 1.f, 15.f))
		{
			draft.Judgement.fNormalYawOffsetDegrees = std::clamp(normalYaw, -360.f, 360.f);
		}

		ImGui::Checkbox("Ends the Pattern on success##KoukuLogicValue", &draft.Judgement.bEndsPatternOnSuccess);
		ImGui::TextDisabled(
			"Hits inside the frontal shield arc reflect to their caster; damage taken elsewhere accumulates toward the threshold.");
	}
}

// RESULT 패널의 종류와 피해·상태·후속 동작 입력을 조정한다. 기존의 독립 if 순서를 유지해 한 Result의 공통 피해 입력도 함께 표시한다.
// 하위 입력 함수가 돌려준 draft를 이곳에서 commit하지 않으며 공통 Apply와 Revert가 마지막에 한 번 처리한다.
void CKoukuSaydonActionWorkbench::Render_LogicOutcomeValues(
	const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& logic, KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft)
{
	// 판단 1. ‘Outcome kind’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::BeginCombo(
			"Outcome kind##KoukuLogicValue",
			draft.strOutcomeKind.empty() ? "(name only)" : draft.strOutcomeKind.c_str()))
	{
		if (ImGui::Selectable("(name only)", draft.strOutcomeKind.empty()))
		{
			draft =
				KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION{logic.strLogicId, logic.strDisplayName, logic.strLogicType};
		}

		for (const char_t* const kind : KOUKU_SAYDON_OUTCOME_KINDS)
		{
			if (ImGui::Selectable(kind, draft.strOutcomeKind == kind) && draft.strOutcomeKind != kind)
			{
				draft = KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION{
					logic.strLogicId,
					logic.strDisplayName,
					logic.strLogicType};
				draft.strOutcomeKind = kind;

				if ("MAX_HP_PERCENT_DAMAGE" == draft.strOutcomeKind ||
					"MADNESS_GAUGE_ADD_PERCENT" == draft.strOutcomeKind)
				{
					draft.Outcome.iPercent = 10u;
				}

				if ("FIXED_DAMAGE" == draft.strOutcomeKind)
				{
					draft.Outcome.iDamageAmount = 500u;
				}

				if ("FEAR" == draft.strOutcomeKind)
				{
					draft.Outcome.iDurationMs = 3000u;
				}

				if ("PLAYER_INVULNERABILITY" == draft.strOutcomeKind)
				{
					draft.Outcome.iDurationMs = 30000u;
				}

				if ("CAPTURE_PLAYER" == draft.strOutcomeKind)
				{
					draft.Attachment.strAttachmentSlot = "BOSS_LEFT_HAND";
				}
			}
		}

		ImGui::EndCombo();
	}

	const bool_t percentKind =
		"MAX_HP_PERCENT_DAMAGE" == draft.strOutcomeKind || "MADNESS_GAUGE_ADD_PERCENT" == draft.strOutcomeKind;

	if (percentKind)
	{
		int32_t percent = static_cast<int32_t>(draft.Outcome.iPercent);

		if (ImGui::InputInt("Percent##KoukuLogicValue", &percent, 1, 10))
		{
			draft.Outcome.iPercent = static_cast<uint32_t>(
				std::clamp(percent, "MADNESS_GAUGE_ADD_PERCENT" == draft.strOutcomeKind ? 0 : 1, 100));
		}
	}

	if ("MAX_HP_PERCENT_DAMAGE" == draft.strOutcomeKind)
	{
		ImGui::TextDisabled(
			"Percent of each judged player's maximum HP (10 = 10%% max HP). Apply Values, then Play Pattern.");
	}

	if ("FIXED_DAMAGE" == draft.strOutcomeKind)
	{
		int amount = static_cast<int>(draft.Outcome.iDamageAmount);

		if (ImGui::InputInt("Damage HP##KoukuLogicValue", &amount, 50, 500))
		{
			draft.Outcome.iDamageAmount = static_cast<uint32_t>(std::clamp(amount, 1, 1000000000));
		}
	}

	if ("MAX_HP_PERCENT_DAMAGE" == draft.strOutcomeKind || "FIXED_DAMAGE" == draft.strOutcomeKind)
	{
		Render_LogicKnockbackValues(draft);
	}

	if ("CLOWN_TRANSFORM" == draft.strOutcomeKind)
	{
		int32_t durationMs = static_cast<int32_t>(draft.Outcome.iDurationMs);

		if (ImGui::InputInt("Hold ms (0 = encounter policy)##KoukuLogicValue", &durationMs, 100, 1000))
		{
			draft.Outcome.iDurationMs =
				static_cast<uint32_t>(std::clamp(durationMs, 0, static_cast<int32_t>(MAX_EDITOR_TIME_MS)));
		}
	}

	if ("MARIO_ENTER" == draft.strOutcomeKind)
	{
		int stage = static_cast<int>(draft.Outcome.iMarioEntryStage);

		if (ImGui::SliderInt("Mario stage (0 = live room counter)##KoukuLogicValue", &stage, 0, 4))
		{
			draft.Outcome.iMarioEntryStage = static_cast<uint32_t>(std::clamp(stage, 0, 4));
		}

		ImGui::TextWrapped(
			"On a Gate 3 Pattern, connect this Result as the only ENTER_AREA Success and add a Collider box. Select Mario stage 1-4 (0 uses the live room counter). Play Pattern runs the current draft on the Server in Debug and Release; an eligible Clown entering the active Collider enters Mario. Play Preview shows visuals only.");
	}

	if ("CAPTURE_PLAYER" == draft.strOutcomeKind)
	{
		ImGui::TextUnformatted("Attachment: BOSS_LEFT_HAND");
		float offset[3] = {
			float(draft.Attachment.GripLocalOffset[0]),
			float(draft.Attachment.GripLocalOffset[1]),
			float(draft.Attachment.GripLocalOffset[2])};

		if (ImGui::InputFloat3("Grip forward / up / right (m)", offset, "%.3f"))
		{
			for (size_t axis = 0u; axis < 3u; ++axis)
			{
				draft.Attachment.GripLocalOffset[axis] = std::clamp(offset[axis], -10.f, 10.f);
			}
		}

		ImGui::TextWrapped(
			"Connect this Result alone to ENTER_AREA Success and select that Trigger's Hold window. Zero offset uses the left-hand socket. Release happens at the Hold end, even for players captured later.");
	}

	if ("PLAYER_INVULNERABILITY" == draft.strOutcomeKind)
	{
		int duration = static_cast<int>(draft.Outcome.iDurationMs);

		if (ImGui::InputInt("Invulnerability duration (ms)", &duration, 1000, 10000))
		{
			draft.Outcome.iDurationMs = static_cast<uint32_t>(std::clamp(duration, 1, 600000));
		}
	}

	if ("FEAR" == draft.strOutcomeKind)
	{
		Render_LogicFearValues(draft);
	}

	if ("FOLLOWUP_PATTERN" == draft.strOutcomeKind)
	{
		if (ImGui::BeginCombo(
				"Follow-up Pattern##KoukuLogicValue",
				draft.Outcome.strFollowupPatternId.empty() ? "(pick a Pattern)"
														   : draft.Outcome.strFollowupPatternId.c_str()))
		{
			for (const KOUKU_SAYDON_COMPOSITION_PATTERN& candidate : m_DraftEditor.Read().Patterns)
			{
				if (!candidate.strLoadError.empty())
				{
					continue;
				}

				const string item = candidate.strDisplayName + "##" + candidate.strPatternId;

				if (ImGui::Selectable(item.c_str(), draft.Outcome.strFollowupPatternId == candidate.strPatternId))
				{
					draft.Outcome.strFollowupPatternId = candidate.strPatternId;
				}
			}

			ImGui::EndCombo();
		}

		if (!m_bSequenceWorkspace)
		{
			ImGui::TextDisabled(
				"Counter, stagger and supported success windows may start a follow-up; Play Pattern validates this draft and its follow-up targets without Publish.");
		}
	}

	if ("PLAY_WORLD_OBJECT_MOTION" == draft.strOutcomeKind)
	{
		Render_LogicWorldMotionValues(draft);
	}

	if (draft.strOutcomeKind == "PLAY_CONTACT_WORLD_OBJECT_MOTION")
	{
		Render_LogicContactMotionValues(draft);
	}
	else if (draft.strOutcomeKind == "COMPLETE_LOGIC_WINDOW")
	{
		const auto* pattern = Find_Pattern(m_DraftEditor.Read(), m_strSelectedPatternId);
		const auto* target = pattern ? Find_LogicBox(*pattern, draft.BossMovement.strTargetLogicOccurrenceId) : nullptr;
		const auto* targetLogic = target ? Find_Logic(m_DraftEditor.Read(), target->strLogicId) : nullptr;

		if (ImGui::BeginCombo(
				"Complete Duration window",
				targetLogic ? targetLogic->strDisplayName.c_str() : "Choose EXTERNAL_SIGNAL window"))
		{
			if (pattern)
			{
				for (const auto& window : pattern->LogicOccurrences)
				{
					const auto* definition = Find_Logic(m_DraftEditor.Read(), window.strLogicId);

					if (window.bEnabled && definition && definition->strLogicType == "DURATION" &&
						definition->strJudgementKind == "EXTERNAL_SIGNAL" &&
						ImGui::Selectable(
							(definition->strDisplayName + "##" + window.strOccurrenceId).c_str(),
							draft.BossMovement.strTargetLogicOccurrenceId == window.strOccurrenceId))
					{
						draft.BossMovement.strTargetLogicOccurrenceId = window.strOccurrenceId;
					}
				}
			}

			ImGui::EndCombo();
		}

		if (ImGui::BeginCombo(
				"Only when this card is hit",
				draft.Contact.strContactTargetWorldOccurrenceId.empty()
					? "Any selected target"
					: draft.Contact.strContactTargetWorldOccurrenceId.c_str()))
		{
			if (ImGui::Selectable("Any selected target", draft.Contact.strContactTargetWorldOccurrenceId.empty()))
			{
				draft.Contact.strContactTargetWorldOccurrenceId.clear();
			}

			if (pattern)
			{
				for (const auto& worldBox : pattern->WorldOccurrences)
				{
					const auto* world = Find_World(m_DraftEditor.Read(), worldBox.strWorldId);

					if (world && ImGui::Selectable(
									 (world->strDisplayName + " | " + worldBox.strOccurrenceId).c_str(),
									 draft.Contact.strContactTargetWorldOccurrenceId == worldBox.strOccurrenceId))
					{
						draft.Contact.strContactTargetWorldOccurrenceId = worldBox.strOccurrenceId;
					}
				}
			}

			ImGui::EndCombo();
		}

		ImGui::TextWrapped(
			"For Joker Search, select the Joker placement here. Add this Result after the card Motion in the center Trigger's Success slot. The receiving Duration runs its own Success Results and cannot later time out.");
	}

	if ("INSTANT_DEATH" == draft.strOutcomeKind)
	{
		ImGui::TextDisabled("Instant death for the judged target(s). A failed player gaze kills only that player.");
	}

	if ("RAID_WIPE" == draft.strOutcomeKind)
	{
		ImGui::TextWrapped(
			"Raid wipe: every living human in this room dies when this Result runs, even if only one player failed. Bypasses invulnerability and shields; Guide excluded. Apply Values, then Play Pattern.");
	}
}

// TRIGGER 패널의 종류 선택과 종류별 입력 호출을 조정한다. Sequencer 전용 종류와 Collider가 공급할 수 있는 접촉 종류의 기존 제한을 유지한다.
// collider는 호출자가 차용한 상세 선택이며 입력 중에는 보관·변경하지 않고 Apply 경계에서 연결 시간창을 함께 검증한다.
void CKoukuSaydonActionWorkbench::Render_LogicTriggerValues(
	const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& logic,
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft,
	const string_view colliderPatternId,
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE* collider)
{
	const array<pair<const char*, const char*>, 21u> triggerKinds = {
		{{"", "(choose what activates this Trigger)"},
		 {"ANIMATION_BLEND", "Animation clip blending (ANIMATION_BLEND)"},
		 {"ROOM_PLAYER_ARRIVAL", "Sequence player arrival (ROOM_PLAYER_ARRIVAL)"},
		 {"ENTER_AREA", "Player contact (ENTER_AREA)"},
		 {"OBJECT_CONTACT", "World object contact (OBJECT_CONTACT)"},
		 {"HUD_ENTER", "Switch player HUD at start (HUD_ENTER)"},
		 {"CARD_RAIN_SOLDIERS", "Spawn card-rain soldiers (CARD_RAIN_SOLDIERS)"},
		 {"BOSS_TRACK_TARGET", "Face nearest living player (BOSS_TRACK_TARGET)"},
		 {"BOSS_RANDOM_TARGET", "Select random living target (BOSS_RANDOM_TARGET)"},
		 {"BINGO_DETONATION", "Detonate Bingo black hole (BINGO_DETONATION)"},
		 {"CARD_MAZE_STAGE_PLAYERS", "Place players at card maze entry Effects (CARD_MAZE_STAGE_PLAYERS)"},
		 {"CARD_MAZE_HIDE_NEXT", "Hide next player from the right (CARD_MAZE_HIDE_NEXT)"},
		 {"CARD_MAZE_ENTER", "Move entry participants into the card maze (CARD_MAZE_ENTER)"},
		 {"ALBION_AIRBORNE", "Albion jump, player appearance and landing (ALBION_AIRBORNE)"},
		 {"BOSS_TELEPORT_XZ", "Teleport boss XZ and preserve animation height (BOSS_TELEPORT_XZ)"},
		 {"BOSS_TELEPORT_GROUNDED", "Teleport boss onto the destination floor"},
		 {"BOSS_TELEPORT_FACE_CENTER", "Teleport boss and face arena center"},
		 {"MARIO_PHASE2_PLAYERS", "Mario: place non-entrants at Iron Maiden"},
		 {"REAL_GAZE_TELEPORT", "Teleport real Saydon and spawn decoys (REAL_GAZE_TELEPORT)"},
		 {"ALBION_BLUE_CIRCLE", "Albion player and arena circles (ALBION_BLUE_CIRCLE)"},
		 {"PURSUIT_PROJECTILES", "Spawn tracking cards once (PURSUIT_PROJECTILES)"}}};
	const auto selectedKind = std::find_if(
		triggerKinds.begin(),
		triggerKinds.end(),
		[&](const auto& entry)
		{
			return draft.strTriggerKind == entry.first;
		});

	// 판단 1. ‘Trigger kind’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::BeginCombo(
			"Trigger kind",
			selectedKind == triggerKinds.end() ? draft.strTriggerKind.c_str() : selectedKind->second))
	{
		for (const auto& [kind, label] : triggerKinds)
		{
			if (!m_bSequenceWorkspace && string_view(kind) == "ROOM_PLAYER_ARRIVAL")
			{
				continue;
			}

			if (collider && *kind != '\0' && string_view(kind) != "ENTER_AREA" && string_view(kind) != "OBJECT_CONTACT")
			{
				continue;
			}

			if (ImGui::Selectable(label, draft.strTriggerKind == kind) && draft.strTriggerKind != kind)
			{
				draft = KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION{
					logic.strLogicId,
					logic.strDisplayName,
					logic.strLogicType};
				draft.strTriggerKind = kind;

				if (draft.strTriggerKind == "PURSUIT_PROJECTILES")
				{
					draft.Pursuit.fPursuitSpeedMps = 3.0;
					draft.Pursuit.fContactRadiusM = .5;
					draft.Pursuit.fSpawnRadiusM = 3.0;
					draft.Pursuit.bPursuitHoming = true;
					draft.Pursuit.iCountPerWave = 1u;
				}

				if (draft.strTriggerKind == "ALBION_AIRBORNE")
				{
					draft.Airborne.strAirbornePhase = "SELECT_PLAYER";
				}

				if (draft.strTriggerKind == "HUD_ENTER")
				{
					draft.BossMovement.strHudMode = "NONE";
				}

				if (draft.strTriggerKind == "ALBION_BLUE_CIRCLE")
				{
					draft.PlayerEffects.iCountPerPlayer = 1u;
					draft.PlayerEffects.iEffectLifetimeMs = 7000u;
				}

				if (draft.strTriggerKind == "CARD_MAZE_ENTER")
				{
					draft.BossMovement.TeleportPosition = {.28, -.01, 1351.65};
				}

				if (draft.strTriggerKind == "OBJECT_CONTACT")
				{
					draft.Attachment.fTargetRadiusM = 1.0;
				}

				if (draft.strTriggerKind == "REAL_GAZE_TELEPORT")
				{
					draft.Clones.ClockHours = {4u, 7u, 10u};
				}
			}
		}

		ImGui::EndCombo();
	}

	if (draft.strTriggerKind == "PURSUIT_PROJECTILES")
	{
		Render_LogicPursuitValues(draft);
	}
	else if (draft.strTriggerKind == "ENTER_AREA")
	{
		int repeat = draft.Contact.iRepeatIntervalMs       ? 3
					 : draft.Contact.bRepeatAfterKnockback ? 2
					 : draft.Contact.bRearmOnExit          ? 1
														   : 0;

		if (ImGui::Combo(
				"Contact repetition",
				&repeat,
				"Once per player\0On exit and re-entry\0After knockback finishes (while inside)\0Every interval while touching\0"))
		{
			draft.Contact.bRearmOnExit = repeat == 1;
			draft.Contact.bRepeatAfterKnockback = repeat == 2;
			draft.Contact.iRepeatIntervalMs = repeat == 3 ? 500u : 0u;
		}

		if (repeat == 3)
		{
			int interval = int(draft.Contact.iRepeatIntervalMs);

			if (ImGui::InputInt("Tick interval ms##Logic", &interval, 10, 100))
			{
				draft.Contact.iRepeatIntervalMs = uint32_t(std::clamp(interval, 34, int(MAX_EDITOR_TIME_MS)));
			}
		}

		float distance = static_cast<float>(draft.BossMovement.fBossChargeDistanceM);

		if (ImGui::InputFloat("Charge distance (m)", &distance, 0.5f, 1.f, "%.2f"))
		{
			draft.BossMovement.fBossChargeDistanceM = std::clamp(distance, 0.f, 1000.f);

			if (draft.BossMovement.fBossChargeDistanceM == 0.0)
			{
				draft.BossMovement.fChargeYawOffsetDegrees = 0.0;
			}
		}

		if (draft.BossMovement.fBossChargeDistanceM > 0.0)
		{
			float yawOffset = static_cast<float>(draft.BossMovement.fChargeYawOffsetDegrees);

			if (ImGui::InputFloat("Charge facing offset (degrees)", &yawOffset, 5.f, 90.f, "%.1f"))
			{
				draft.BossMovement.fChargeYawOffsetDegrees = std::clamp(yawOffset, -360.f, 360.f);
			}
		}
	}
	else if (draft.strTriggerKind == "OBJECT_CONTACT")
	{
		Render_LogicObjectContactValues(draft);
	}
	else if (draft.strTriggerKind == "ALBION_BLUE_CIRCLE")
	{
		Render_LogicAlbionCircleValues(draft);
	}
	else if (draft.strTriggerKind == "CARD_MAZE_STAGE_PLAYERS")
	{
		Render_LogicMazeEntryValues(logic, draft);
	}
	else if (draft.strTriggerKind == "CARD_RAIN_SOLDIERS")
	{
		const char* labels[] = {"Club soldier count", "Heart soldier count", "Diamond soldier count"};

		for (size_t i = 0u; i < draft.Soldiers.SoldierCounts.size(); ++i)
		{
			int count = static_cast<int>(draft.Soldiers.SoldierCounts[i]);

			if (ImGui::InputInt(labels[i], &count))
			{
				draft.Soldiers.SoldierCounts[i] = static_cast<uint32_t>(std::clamp(count, 0, 32));
			}
		}

		int soldierMaxHp = static_cast<int>(draft.Soldiers.iSoldierMaxHp);
		int soldierDamage = static_cast<int>(draft.Soldiers.iSoldierDamage);

		if (ImGui::InputInt("Soldier HP (0 = profile)", &soldierMaxHp))
		{
			draft.Soldiers.iSoldierMaxHp = static_cast<uint32_t>(std::clamp(soldierMaxHp, 0, 2000000000));
		}

		if (ImGui::InputInt("Soldier fixed damage (0 = profile)", &soldierDamage))
		{
			draft.Soldiers.iSoldierDamage = static_cast<uint32_t>(std::clamp(soldierDamage, 0, 2000000000));
		}

		ImGui::InputDouble("Spawn radius minimum (m)", &draft.Soldiers.fSpawnRadiusMinM, .1, 1.0, "%.6f");
		ImGui::InputDouble("Spawn radius maximum (m)", &draft.Soldiers.fSpawnRadiusMaxM, .1, 1.0, "%.6f");
	}
	else if (draft.strTriggerKind == "CARD_MAZE_ENTER")
	{
		float position[3] = {
			float(draft.BossMovement.TeleportPosition[0]),
			float(draft.BossMovement.TeleportPosition[1]),
			float(draft.BossMovement.TeleportPosition[2])};

		if (ImGui::InputFloat3("Maze central position (m)", position))
		{
			for (size_t axis = 0; axis < 3; ++axis)
			{
				draft.BossMovement.TeleportPosition[axis] = position[axis];
			}
		}
	}
	else if (draft.strTriggerKind == "HUD_ENTER")
	{
		if (ImGui::BeginCombo("HUD mode", draft.BossMovement.strHudMode.c_str()))
		{
			for (const char* mode : {"NONE", "POLYMORPH", "MARIO", "DANCE", "MAZE"})
			{
				if (ImGui::Selectable(mode, draft.BossMovement.strHudMode == mode))
				{
					draft.BossMovement.strHudMode = mode;
				}
			}

			ImGui::EndCombo();
		}
	}
	else if (draft.strTriggerKind == "ALBION_AIRBORNE")
	{
		Render_LogicAirborneValues(draft, colliderPatternId);
	}
	else if (draft.strTriggerKind == "MARIO_PHASE2_PLAYERS" || draft.strTriggerKind == "BOSS_TELEPORT_FACE_CENTER")
	{
		ImGui::InputScalarN(
			"Destination XYZ (m)",
			ImGuiDataType_Double,
			draft.BossMovement.TeleportPosition.data(),
			3,
			nullptr,
			nullptr,
			"%.3f");
	}
	else if (draft.strTriggerKind == "BOSS_TELEPORT_GROUNDED")
	{
		ImGui::InputScalarN(
			"Grounded boss destination XYZ (m)",
			ImGuiDataType_Double,
			draft.BossMovement.TeleportPosition.data(),
			3,
			nullptr,
			nullptr,
			"%.3f");
	}
	else if (draft.strTriggerKind == "BOSS_TELEPORT_XZ")
	{
		double position[2] = {draft.BossMovement.TeleportPosition[0], draft.BossMovement.TeleportPosition[2]};

		if (ImGui::InputScalarN("Boss destination XZ (m)", ImGuiDataType_Double, position, 2, nullptr, nullptr, "%.3f"))
		{
			draft.BossMovement.TeleportPosition[0] = position[0];
			draft.BossMovement.TeleportPosition[2] = position[1];
		}
	}
	else if (draft.strTriggerKind == "REAL_GAZE_TELEPORT")
	{
		float position[3] = {
			static_cast<float>(draft.BossMovement.TeleportPosition[0]),
			static_cast<float>(draft.BossMovement.TeleportPosition[1]),
			static_cast<float>(draft.BossMovement.TeleportPosition[2])};

		if (ImGui::InputFloat3("Real boss teleport position (m)", position))
		{
			draft.BossMovement.TeleportPosition = {position[0], position[1], position[2]};
		}

		float yaw = static_cast<float>(draft.Clones.fFaceCenterYawOffsetDegrees);

		if (ImGui::InputFloat("Face center yaw offset (degrees)", &yaw, 1.f, 15.f))
		{
			draft.Clones.fFaceCenterYawOffsetDegrees = std::clamp(yaw, -360.f, 360.f);
		}

		if (ImGui::BeginCombo(
				"Clone Pattern",
				draft.Clones.strClonePatternId.empty() ? "(select Pattern)" : draft.Clones.strClonePatternId.c_str()))
		{
			for (const auto& pattern : m_DraftEditor.Read().Patterns)
			{
				if (pattern.strLoadError.empty() && ImGui::Selectable(
														(pattern.strDisplayName + "##" + pattern.strPatternId).c_str(),
														draft.Clones.strClonePatternId == pattern.strPatternId))
				{
					draft.Clones.strClonePatternId = pattern.strPatternId;
				}
			}

			ImGui::EndCombo();
		}

		if (draft.Clones.ClockHours.size() == 3u)
		{
			int hours[3] = {
				static_cast<int>(draft.Clones.ClockHours[0]),
				static_cast<int>(draft.Clones.ClockHours[1]),
				static_cast<int>(draft.Clones.ClockHours[2])};

			if (ImGui::InputInt3("Clone clock hours", hours))
			{
				for (size_t i = 0u; i < 3u; ++i)
				{
					draft.Clones.ClockHours[i] = static_cast<uint32_t>(std::clamp(hours[i], 1, 12));
				}
			}
		}
	}
}

// Logic Box·Collider·inline Outcome 상세가 공유하는 값 편집 진입점이다.
// 하위 함수는 선택한 패널 draft만 수정한다. 검증·문서 교체는 마지막 Apply가 맡고 실패하면 입력을 남긴다.
// Apply가 문서와 inline draft를 교체할 수 있으므로 그 뒤에는 빌린 logic·draft·collider를 다시 읽지 않는다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_LogicOutcomeSlots
void CKoukuSaydonActionWorkbench::Render_LogicDefinitionValues(
	const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& logic,
	const string_view colliderPatternId,
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE* collider,
	const bool_t inlineDetail)
{
	// 같은 프레임에 여러 inline Result가 열려도 stable Logic ID별로 미적용 입력을 유지한다.
	// 일반·Collider·inline 패널의 draft 수명은 이 진입점이 선택하고 Apply 또는 Revert에서만 정리한다.
	string inlineDraftId = logic.strLogicId;
	auto& draftId = inlineDetail ? inlineDraftId
					: collider   ? m_BoxDetailKouku.m_Collider.logicValueDraftId
								 : m_strLogicValueDraftId;

	// 판단 1. try_emplace는 처음 열린 ID만 원본으로 초기화해 다음 프레임의 미적용 입력을 덮어쓰지 않는다. draft는 선택한 저장소의 값 참조다. Apply 뒤 Revert 구간은 ID만 사용하고 이 draft 값을 다시 읽지 않는다.
	auto& draft = inlineDetail ? m_InlineLogicValueDrafts.try_emplace(logic.strLogicId, logic).first->second
				  : collider   ? m_BoxDetailKouku.m_Collider.logicValueDraft
							   : m_LogicValueDraft;

	if (draftId != logic.strLogicId)
	{
		draft = logic;
		draftId = logic.strLogicId;
	}

	ImGui::SeparatorText(
		"DURATION" == logic.strLogicType  ? "Judgement"
		: "TRIGGER" == logic.strLogicType ? "Trigger"
										  : "Outcome");

	if ("DURATION" == logic.strLogicType)
	{
		Render_LogicJudgementValues(logic, draft, colliderPatternId);
	}
	else if ("RESULT" == logic.strLogicType)
	{
		Render_LogicOutcomeValues(logic, draft);
	}
	else if ("TRIGGER" == logic.strLogicType)
	{
		Render_LogicTriggerValues(logic, draft, colliderPatternId, collider);
	}

	if (ImGui::Button("Apply Values##KoukuLogicValue"))
	{
		string status;

		if (collider)
		{
			(void)Set_ColliderLogicValues(colliderPatternId, *collider, draft, status);
		}
		else
		{
			(void)Set_LogicDefinitionValues(logic.strLogicId, draft, status);
		}
	}

	ImGui::SameLine();

	if (ImGui::Button("Revert##KoukuLogicValue"))
	{
		if (inlineDetail)
		{
			m_InlineLogicValueDrafts.erase(inlineDraftId);
		}
		else
		{
			draftId.clear();
		}
	}
}

// Resources의 Logic 탭은 정의 관리와 Append·Preview만 제공한다. 판정·결과·시간 편집은 Box Detail이 맡는다.
// 문서를 교체할 수 있는 동작 뒤에는 차용 포인터를 다시 찾거나 현재 그리기를 끝내고 다음 프레임에서 새 문서를 읽는다.
void CKoukuSaydonActionWorkbench::Render_LogicResources()
{
	ImGui::SeparatorText("Logic Catalog");

	// 판단 1. 배치별 값은 Box Detail에서 편집하고 Resources는 원본 카탈로그만 표시한다.
	if (const auto* selected = Find_Logic(m_DraftEditor.Read(), m_strSelectedLogicId);
		selected && !selected->strSourceLogicId.empty())
	{
		m_strSelectedLogicId = selected->strSourceLogicId;
	}

	const auto catalogCount = std::count_if(
		m_DraftEditor.Read().Logics.begin(),
		m_DraftEditor.Read().Logics.end(),
		[](const auto& logic)
		{
			return logic.strSourceLogicId.empty();
		});

	ImGui::TextDisabled("%zu logics", static_cast<size_t>(catalogCount));
	ImGui::TextWrapped("%s", m_strStatus.c_str());

	if (ImGui::BeginChild("##KoukuLogicList", ImVec2(0.f, 540.f), ImGuiChildFlags_Borders))
	{
		if (catalogCount == 0u)
		{
			ImGui::TextDisabled("No Logic yet. Choose a type, name it, and press Create Logic.");
		}

		for (const char_t* const type : KOUKU_SAYDON_LOGIC_TYPES)
		{
			if (!ImGui::TreeNodeEx(type, ImGuiTreeNodeFlags_DefaultOpen))
			{
				continue;
			}

			for (const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& logic : m_DraftEditor.Read().Logics)
			{
				if (logic.strLogicType != type || !logic.strSourceLogicId.empty())
				{
					continue;
				}

				const string label = logic.strDisplayName + "##" + logic.strLogicId;

				if (ImGui::Selectable(label.c_str(), m_strSelectedLogicId == logic.strLogicId))
				{
					m_strSelectedLogicId = logic.strLogicId;
				}

				// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip(
						"%s | %s | %zu box(es)",
						logic.strLogicId.c_str(),
						logic.strLogicType.c_str(),
						Count_LogicReferences(m_DraftEditor.Read(), logic.strLogicId));
				}
			}

			ImGui::TreePop();
		}
	}

	ImGui::EndChild();

	ImGui::SeparatorText("Create Logic");
	ImGui::TextUnformatted("Type");

	for (int32_t index = 0; index < static_cast<int32_t>(KOUKU_SAYDON_LOGIC_TYPES.size()); ++index)
	{
		if (0 != index)
		{
			ImGui::SameLine();
		}

		if (ImGui::RadioButton(KOUKU_SAYDON_LOGIC_TYPES[index], m_iNewLogicType == index))
		{
			m_iNewLogicType = index;
		}
	}

	ImGui::InputTextWithHint("##NewKoukuLogicName", "Logic display name", m_NewLogicName, std::size(m_NewLogicName));
	ImGui::SameLine();
	ImGui::BeginDisabled('\0' == m_NewLogicName[0] || !Has_Composition());

	if (ImGui::Button("Create Logic"))
	{
		string logicId;
		string status;

		if (Create_Logic(m_NewLogicName, KOUKU_SAYDON_LOGIC_TYPES[m_iNewLogicType], logicId, status))
		{
			m_NewLogicName[0] = '\0';
		}

		ImGui::EndDisabled();
		return;
	}

	ImGui::EndDisabled();

	const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION* const selectedLogic =
		Find_Logic(m_DraftEditor.Read(), m_strSelectedLogicId);

	// 판단 3. selectedLogic의 멤버 strLogicId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == selectedLogic)
	{
		return;
	}

	// 이름 변경과 삭제에 쓸 identity를 값으로 보관한다. 배치 값은 Box Detail에서만 편집한다.
	const string logicId = selectedLogic->strLogicId;
	const string logicName = selectedLogic->strDisplayName;
	const string logicType = selectedLogic->strLogicType;
	bool_t unresolvedReferences = false;
	const size_t references = Count_LogicReferences(m_DraftEditor.Read(), logicId, &unresolvedReferences);
	ImGui::SeparatorText("Selected Logic");
	ImGui::TextWrapped("%s", logicName.c_str());

	if (Render_RenameControl(RENAME_TARGET::LOGIC, logicId, logicName))
	{
		return;
	}

	ImGui::TextDisabled("%s | %s | %zu box(es)", logicId.c_str(), logicType.c_str(), references);
	ImGui::BeginDisabled(0u != references || unresolvedReferences);

	// 판단 4. ‘Delete Logic’에 선택 입력이 들어온 프레임에만 Delete_Logic을 호출한다.
	if (ImGui::Button("Delete Logic"))
	{
		string status;
		(void)Delete_Logic(logicId, status);
		ImGui::EndDisabled();
		return;
	}

	ImGui::EndDisabled();

	if (unresolvedReferences)
	{
		ImGui::TextDisabled("Repair invalid Pattern Logic references before deleting a Logic.");
	}

	// 카탈로그 관리를 마친 뒤 배치·미리보기만 노출한다. Append는 stable ID를 값으로 넘기고
	// 문서를 교체할 수 있으므로 처리 뒤 현재 프레임을 끝내 차용한 정의·Pattern을 재사용하지 않는다.
	ImGui::Separator();

	const auto* pattern = Find_Pattern(m_DraftEditor.Read(), m_strSelectedPatternId);
	const bool_t patternEditable = Has_Composition() && pattern && pattern->strLoadError.empty();
	ImGui::BeginDisabled(!patternEditable);

	if (ImGui::Button("Append##KoukuLogicResource"))
	{
		string occurrenceId, status;
		(void)Append_LogicBox(
			m_strSelectedPatternId,
			logicId,
			m_TimelinePanel.cursorMs,
			static_cast<uint32_t>(std::clamp(m_iNewLogicBoxDurationMs, 1, static_cast<int32_t>(MAX_EDITOR_TIME_MS))),
			occurrenceId,
			status);
		ImGui::EndDisabled();
		return;
	}

	ImGui::EndDisabled();

	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip(
			patternEditable ? "Append at the cursor; edit timing and values in Box Detail."
							: "Select an editable Pattern to append this Logic.");
	}

	// Logic 정의만으로 판정 문맥을 만들지 않는다. 현재 Pattern의 실제 활성 배치를 찾아
	// 그 시작부터 기존 로컬 Pattern Preview를 요청하며 정본·draft에는 임시 박스를 추가하지 않는다.
	// 이 UI 처리 동안 현재 draft의 배치를 빌린다. Preview 요청에는 아래에서 시작 시간만 복사한다.
	const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE* const previewBox =
		patternEditable ? Find_LogicPreviewOccurrence(
							  m_DraftEditor.Read(),
							  *pattern,
							  logicId,
							  m_SelectedBoxes[BOX_DETAIL_TRACK::LOGIC])
						: nullptr;

	ImGui::SameLine();
	ImGui::BeginDisabled(!previewBox);

	if (ImGui::Button("Preview##KoukuLogicResource"))
	{
		const auto startMs = previewBox->iStartMs;
		string status;
		(void)Request_PatternPreview(m_strSelectedPatternId, startMs, status);
		ImGui::EndDisabled();
		return;
	}

	ImGui::EndDisabled();

	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		if (previewBox)
		{
			ImGui::SetTooltip(
				"Preview this Pattern from the Logic box at %u ms. Use Play Pattern for Server judgement.",
				previewBox->iStartMs);
		}
		else
		{
			ImGui::SetTooltip("Append and enable this Logic in the selected Pattern to preview it.");
		}
	}
}

// Logic Box와 Collider 상세가 공유하는 Hold·Outcome 연결 화면이다. slot의 ID 목록을 값으로 복사해 편집한 뒤 typed setter로 제출한다.
// true는 문서 변경을 시도했거나 inline Apply로 generation이 바뀌어 호출자가 현재 차용 참조의 사용을 멈춰야 한다는 뜻이다.
bool_t CKoukuSaydonActionWorkbench::Render_LogicOutcomeSlots(
	const string& patternId, const string& occurrenceId)
{
	const auto* pattern = Find_Pattern(m_DraftEditor.Read(), patternId);
	const auto* box = nullptr == pattern ? nullptr : Find_LogicBox(*pattern, occurrenceId);

	// 판단 1. box의 멤버 strLogicId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == box)
	{
		return false;
	}

	const auto* logic = Find_Logic(m_DraftEditor.Read(), box->strLogicId);

	if (logic && logic->strJudgementKind == "ATTACHMENT_HOLD")
	{
		ImGui::TextWrapped(
			"Attachment Hold ends at %u ms. It owns the release deadline and has no Collider or outcome slots.",
			box->iStartMs + box->iDurationMs);
	}

	if (logic && logic->strTriggerKind == "ENTER_AREA")
	{
		const auto* hold = Find_LogicBox(*pattern, box->strHoldLogicOccurrenceId);
		const auto* holdLogic = hold ? Find_Logic(m_DraftEditor.Read(), hold->strLogicId) : nullptr;
		string selectedHold = box->strHoldLogicOccurrenceId;
		bool changed = false;

		// 판단 2. ‘Capture Hold window’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
		if (ImGui::BeginCombo("Capture Hold window", holdLogic ? holdLogic->strDisplayName.c_str() : "(none)"))
		{
			// 판단 2-1. ‘(none)’에 선택 입력이 들어온 프레임에만 selectedHold의 내용을 비운다.
			if (ImGui::Selectable("(none)", selectedHold.empty()))
			{
				selectedHold.clear();
				changed = true;
			}

			for (const auto& candidate : pattern->LogicOccurrences)
			{
				const auto* definition = Find_Logic(m_DraftEditor.Read(), candidate.strLogicId);

				if (definition && definition->strLogicType == "DURATION" &&
					definition->strJudgementKind == "ATTACHMENT_HOLD" &&
					ImGui::Selectable(
						(definition->strDisplayName + " | " + std::to_string(candidate.iStartMs) + ".." +
						 std::to_string(candidate.iStartMs + candidate.iDurationMs) + " ms##" +
						 candidate.strOccurrenceId)
							.c_str(),
						selectedHold == candidate.strOccurrenceId))
				{
					selectedHold = candidate.strOccurrenceId;
					changed = true;
				}
			}

			ImGui::EndCombo();
		}

		if (changed)
		{
			string status;
			(void)Set_LogicBoxHold(patternId, occurrenceId, selectedHold, status);
			return true;
		}
	}

	if (nullptr != logic && Kouku_LogicOwnsOutcomes(*logic))
	{
		// 각 slot의 RESULT ID 순서는 Server 적용 순서다. 최대 네 개를 유지하며 현재 판정 종류가 도달할 수 없는 slot은 비활성화한다.
		// gaze의 during-window 여부까지 기존 허용 검사에 넘겨 실제 가능한 결과만 연결하게 한다.
		ImGui::SeparatorText("Outcomes");
		ImGui::TextWrapped(
			"Apply changed Result values, then restart Play Pattern to submit this draft. Play Preview does not judge players or apply damage, death or Mario entry. Save keeps the authoring change; it does not update an already running play.");

		const string& outcomeKind = Kouku_LogicOutcomeKind(*logic);

		if (outcomeKind.empty())
		{
			ImGui::TextColored(
				ImVec4(1.f, 0.72f, 0.24f, 1.f),
				"Give this Logic a judgement kind in Resources > Logic before this Pattern can run on the Server.");
		}
		else
		{
			ImGui::TextDisabled("%s", outcomeKind.c_str());
		}

		const bool_t hasResult =
			m_DraftEditor.Read().Logics.end() != std::find_if(
													 m_DraftEditor.Read().Logics.begin(),
													 m_DraftEditor.Read().Logics.end(),
													 [](const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& candidate)
													 {
														 return "RESULT" == candidate.strLogicType;
													 });

		for (const KOUKU_SAYDON_OUTCOME_SLOT slot :
			 {KOUKU_SAYDON_OUTCOME_SLOT::SUCCESS, KOUKU_SAYDON_OUTCOME_SLOT::FAIL, KOUKU_SAYDON_OUTCOME_SLOT::TIMEOUT})
		{
			const bool_t allowed = outcomeKind.empty() ||
								   Kouku_IsOutcomeSlotAllowed(outcomeKind, slot, logic->Judgement.bGazeDuringWindow);

			// Combo와 삭제는 임시 목록에서 처리한다. 한 행이 바뀌면 순회를 마치고 setter 한 번으로 순서까지 검증한다.
			vector<string> targets = box->Outcomes(slot);
			ImGui::PushID(static_cast<int32_t>(slot));
			ImGui::BeginDisabled(!allowed);
			ImGui::Text("%s%s", Outcome_SlotLabel(slot), allowed ? "" : " (not an outcome of this kind)");
			bool_t changed = false;

			for (size_t index = 0u; index < targets.size(); ++index)
			{
				ImGui::PushID(static_cast<int32_t>(index));

				const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION* const current =
					Find_Logic(m_DraftEditor.Read(), targets[index]);

				ImGui::SetNextItemWidth(220.f);

				if (ImGui::BeginCombo(
						"##KoukuOutcome",
						nullptr == current ? "(missing RESULT)" : current->strDisplayName.c_str()))
				{
					changed = Edit_OutcomeResultPicker(m_DraftEditor.Read().Logics, targets, index);
					ImGui::EndCombo();
				}

				ImGui::SameLine();

				if (ImGui::SmallButton("x##KoukuOutcomeRemove"))
				{
					targets.erase(targets.begin() + static_cast<ptrdiff_t>(index));
					changed = true;
				}

				if (!changed && current && ImGui::TreeNodeEx("Result values", ImGuiTreeNodeFlags_DefaultOpen))
				{
					// inline Apply는 공유 문서를 교체할 수 있다. 정의를 복사하고 복귀 후 세대를 비교한 뒤 모든 열린 UI 범위를 닫는다.
					const auto definition = *current;
					const auto generation = Get_DraftGeneration();
					ImGui::TextWrapped("Shared Result: edits apply to every box connected to this definition.");
					Render_LogicDefinitionValues(definition, patternId, nullptr, true);
					ImGui::TreePop();

					if (generation != Get_DraftGeneration())
					{
						ImGui::PopID();
						ImGui::EndDisabled();
						ImGui::PopID();
						return true;
					}
				}

				ImGui::PopID();

				if (changed)
				{
					break;
				}
			}

			if (!changed && targets.size() < KOUKU_SAYDON_MAX_OUTCOMES_PER_SLOT)
			{
				ImGui::SetNextItemWidth(220.f);
				ImGui::BeginDisabled(!hasResult);

				if (ImGui::BeginCombo("##KoukuOutcomeAdd", "+ add RESULT"))
				{
					changed = Edit_OutcomeResultPicker(m_DraftEditor.Read().Logics, targets, nullopt);
					ImGui::EndCombo();
				}

				ImGui::EndDisabled();
			}

			ImGui::EndDisabled();
			ImGui::PopID();

			if (changed)
			{
				string status;
				(void)Set_LogicBoxOutcomes(patternId, occurrenceId, slot, targets, status);
				return true;
			}
		}

		if (!hasResult)
		{
			ImGui::TextDisabled("Create a RESULT Logic in Resources > Logic to wire an outcome.");
		}
	}
	// 판단 3. logic의 참조를 얻은 경우에만 멤버 strLogicType에 접근한다.
	else if (nullptr != logic)
	{
		ImGui::TextDisabled(
			"%s boxes carry no outcomes; only Duration or Collider Trigger owns result slots.",
			logic->strLogicType.c_str());
	}

	return false;
}

// Details dispatcher가 선택 Pattern을 차용해 부른다. occurrence 활성화·시간창·도착 슬롯·공유 정의·Outcome 연결을 편집한다.
// ID를 먼저 복사하고 commit 시도 또는 generation 변화 뒤에는 즉시 돌아가 m_DraftEditor.Read() 교체 전 포인터를 다시 사용하지 않는다.
// 폭탄 Logic의 세 슬롯에는 같은 Pattern에서 각 슬롯의 부착 조건을 충족하는 이펙트만 나열한다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_LogicTrackTargetValues
void CKoukuSaydonActionWorkbench::Render_BombEffectSelection(
	const KOUKU_SAYDON_COMPOSITION_PATTERN* pattern, const char* label, string& selected, const bool sector)
{
	if (!ImGui::BeginCombo(label, selected.empty() ? "(select Effect)" : selected.c_str()))
	{
		return;
	}

	if (pattern)
	{
		for (const auto& box : pattern->PresentationOccurrences)
		{
			const auto* resource = Find_PresentationResource(m_DraftEditor.Read(), box.strResourceId);

			// 판단 1. resource의 멤버 strDisplayName에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (!resource || resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT ||
				(resource->strResourceKind != "V1_EFFECT" && resource->strResourceKind != "V1_ELEMENT") ||
				box.Anchor.strAnchorKind != (sector ? "BOSS" : "MAP") || box.Anchor.bFollowBoss != sector ||
				!box.Anchor.strBone.empty() || !box.Anchor.strWorldId.empty() ||
				!box.Anchor.strWorldOccurrenceId.empty() || !box.Anchor.strLogicOccurrenceId.empty() ||
				!box.Anchor.strAnchorPresentationOccurrenceId.empty())
			{
				continue;
			}

			const string text =
				resource->strDisplayName + " | " + std::to_string(box.iStartMs) + " ms##" + box.strOccurrenceId;

			if (ImGui::Selectable(text.c_str(), selected == box.strOccurrenceId))
			{
				selected = box.strOccurrenceId;
			}
		}
	}

	ImGui::EndCombo();
}

void CKoukuSaydonActionWorkbench::Render_LogicBoxDetails(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE* const box =
		Find_LogicBox(pattern, m_SelectedBoxes[BOX_DETAIL_TRACK::LOGIC]);

	// 판단 1. box의 멤버 strLogicId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == box)
	{
		return;
	}

	const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION* const logic = Find_Logic(m_DraftEditor.Read(), box->strLogicId);
	const string patternId = pattern.strPatternId;
	const string occurrenceId = box->strOccurrenceId;
	const uint32_t lifetimeMs = Pattern_DurationMs(pattern);
	ImGui::SeparatorText("Logic Box");
	ImGui::Text("%s", occurrenceId.c_str());
	ImGui::Text(
		"%s | %s",
		nullptr == logic ? "(missing Logic)" : logic->strDisplayName.c_str(),
		nullptr == logic ? "?" : logic->strLogicType.c_str());
	ImGui::TextDisabled("%s", box->strLogicId.c_str());
	bool_t enabled = box->bEnabled;

	if (ImGui::Checkbox("Enabled in gameplay##KoukuLogicBox", &enabled))
	{
		auto candidate = m_DraftEditor.Read();
		auto* editablePattern = Find_Pattern(candidate, patternId);
		auto* editableBox = editablePattern ? Find_LogicBox(*editablePattern, occurrenceId) : nullptr;

		if (editableBox)
		{
			editableBox->bEnabled = enabled;
			string status;
			(void)Commit_Candidate(std::move(candidate), "Updated Logic gameplay enable state.", status);
		}

		return;
	}

	ImGui::InputInt("Start ms##KoukuLogicBox", &m_iLogicBoxStartMs, 10, 100);
	ImGui::InputInt("Lifetime ms##KoukuLogicBox", &m_iLogicBoxDurationMs, 10, 100);
	m_iLogicBoxStartMs = std::clamp(m_iLogicBoxStartMs, 0, static_cast<int32_t>(MAX_EDITOR_TIME_MS));
	m_iLogicBoxDurationMs = std::clamp(m_iLogicBoxDurationMs, 1, static_cast<int32_t>(MAX_EDITOR_TIME_MS));

	// 판단 2. ‘Apply Window’에 선택 입력이 들어온 프레임에만 Set_LogicBoxWindow을 호출한다.
	if (ImGui::Button("Apply Window##KoukuLogicBox"))
	{
		string status;
		(void)Set_LogicBoxWindow(
			patternId,
			occurrenceId,
			static_cast<uint32_t>(m_iLogicBoxStartMs),
			static_cast<uint32_t>(m_iLogicBoxDurationMs),
			status);
		return;
	}

	ImGui::TextDisabled("Pattern lifetime %u ms. Drag the box edges on the Logic lane to resize it.", lifetimeMs);

	if (logic && logic->strTriggerKind == "ROOM_PLAYER_ARRIVAL" && box->RoomPlayerArrival)
	{
		auto arrival = *box->RoomPlayerArrival;

		// 화면은 1..4, 저장은 0..3인 슬롯 번호다. 좌표와 함께 후보에 복사한 뒤 공통 검증을 통과해야 반영된다.
		int slot = static_cast<int>(arrival.iPlayerSlot) + 1;
		float position[3] = {float(arrival.Position[0]), float(arrival.Position[1]), float(arrival.Position[2])};
		bool changed = ImGui::InputInt("Player slot (1..4)", &slot);
		changed = ImGui::InputFloat3("Arrival position (m)", position) || changed;

		if (changed)
		{
			arrival.iPlayerSlot = static_cast<uint32_t>(std::clamp(slot, 1, 4) - 1);
			arrival.Position = {position[0], position[1], position[2]};

			auto candidate = m_DraftEditor.Read();
			auto* editablePattern = Find_Pattern(candidate, patternId);
			auto* editableBox = editablePattern ? Find_LogicBox(*editablePattern, occurrenceId) : nullptr;

			if (editableBox)
			{
				editableBox->RoomPlayerArrival = arrival;
				string status;
				(void)Commit_Candidate(
					std::move(candidate),
					"Updated player arrival. Save Sequence to retain it.",
					status);
			}

			return;
		}

		ImGui::TextWrapped(
			"PlayerId order is fixed at this run's first arrival. Missing players are skipped. The Server validates the destination.");
	}
	else
	{
		if (logic && ImGui::TreeNodeEx("Logic values", ImGuiTreeNodeFlags_DefaultOpen))
		{
			const auto definition = *logic;
			const auto generation = Get_DraftGeneration();
			ImGui::TextWrapped(
				"These are the current shared definition values. Apply updates every box using this Logic; Save keeps the change.");
			Render_LogicDefinitionValues(definition, patternId, nullptr, true);
			ImGui::TreePop();

			if (generation != Get_DraftGeneration())
			{
				return;
			}
		}

		if (Render_LogicOutcomeSlots(patternId, occurrenceId))
		{
			return;
		}
	}

	if (ImGui::Button("Delete Logic Box"))
	{
		string status;
		(void)Delete_LogicBox(patternId, occurrenceId, status);
	}
}

NS_END
