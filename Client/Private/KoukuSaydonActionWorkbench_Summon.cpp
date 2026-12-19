// Summon 정의와 배치 박스를 편집한다. 행·대형 입력은 로컬 후보에 모으고 검증 후 적용한다.
#include "imgui.h"
#include "Client_StdDefines.h"
#include "KoukuSaydonActionWorkbench.h"
#include "KoukuSaydonActionWorkbench_Internal.h"

// 보존 JSON의 참조를 검사하고, 장면 캐릭터의 현재 위치를 대형 중심 입력으로 차용한다.
#include "DataJson.h"
#include "AnimationTargetService.h"
#include "Character.h"
#include "Transform.h"

// 배치 후보의 값 복사와 XZ 평면의 대형 회전에 필요한 표준 타입·수학 함수다.

#include "KoukuWorkbenchGameplayOperations.h"

using namespace Client::KoukuWorkbenchSummon;

using namespace Client::KoukuWorkbenchDetail;

NS_BEGIN(Client::KoukuWorkbenchSummon)
// Summon 삭제와 리소스 목록이 사용하는 참조 집계다. 정상 Pattern은 typed occurrence를, 격리 Pattern은 보존 원본을 읽는다.
// 원본 형식을 읽을 수 없으면 outUnresolved로 알리며, 참조가 없다는 추정으로 정의를 지우지 않는다.
size_t Count_SummonReferences(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const string_view summonId, bool_t* const outUnresolved)
{
	size_t count = 0u;
	bool_t unresolved = false;

	for (const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern : document.Patterns)
	{
		if (pattern.strLoadError.empty())
		{
			for (const auto& box : pattern.SummonOccurrences)
			{
				if (box.strSummonId == summonId)
				{
					++count;
				}
			}

			continue;
		}

		DATA_JSON_VALUE preserved;
		string error;

		if (!CDataJson::Parse(pattern.strPreservedJson, preserved, error) || !preserved.Is_Object())
		{
			unresolved = true;
			continue;
		}

		const auto* boxes = preserved.Find("summonOccurrences");

		// 판단 1. boxes의 멤버 Is_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == boxes)
		{
			continue;
		}

		// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 boxes의 JSON 형식을 먼저 확인한다.
		if (!boxes->Is_Array())
		{
			unresolved = true;
			continue;
		}

		for (const auto& box : boxes->Get_Array())
		{
			const auto* reference = box.Find("summonId");

			if (nullptr == reference || !reference->Is_String())
			{
				unresolved = true;
			}
			else if (reference->Get_String() == summonId)
			{
				++count;
			}
		}
	}

	if (nullptr != outUnresolved)
	{
		*outUnresolved = unresolved;
	}

	return count;
}

// 이름 전용 Summon의 새 Append에 사용할 저장 배치를 찾는다. 정의에 typed 정책이 있으면 그 정책을
// 우선하며 기존 occurrence는 수정하지 않는다. 같은 child/좌표계/위치/yaw/순서만 한 정책으로 본다.
// spawnId는 각 box의 identity이므로 비교에서 빼고 새 occurrence가 별도로 발급한다.
bool_t Resolve_StoredSummonPatternSpawns(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& owner,
	const KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION& summon,
	vector<KOUKU_SAYDON_COMPOSITION_SUMMON_PATTERN_SPAWN>& outSpawns,
	string& outStatus)
{
	if (!summon.strSummonKind.empty())
	{
		return true;
	}

	const vector<KOUKU_SAYDON_COMPOSITION_SUMMON_PATTERN_SPAWN>* stored = nullptr;
	string rejectedStatus;

	for (const auto& source : document.Patterns)
	{
		// 판단 1. 격리된 원본은 실행 가능한 배치의 정본으로 사용하지 않는다. 복구 전 임의 추정도 하지 않는다.
		if (!source.strLoadError.empty())
		{
			continue;
		}

		for (const auto& box : source.SummonOccurrences)
		{
			// 판단 2. 이번 순회의 ID 기준은 summon이다. box.strSummonId 값이 다르면 이 항목을 건너뛴다.
			if (box.strSummonId != summon.strSummonId || box.PatternSpawns.empty())
			{
				continue;
			}

			bool compatible = true;

			for (const auto& spawn : box.PatternSpawns)
			{
				string status;

				// 판단 3. Gate/actor/boss 및 leaf·표현·Logic 허용 범위는 기존 소비자 validator가 소유한다.
				// 원본 부모의 속성을 따로 제한하지 않아 MAP 배치에도 두 번째 허용 규칙을 만들지 않는다.
				if (!CKoukuSaydonCompositionDocument::Validate_SummonPatternTarget(
						document,
						owner,
						spawn.strPatternId,
						status))
				{
					if (rejectedStatus.empty())
					{
						rejectedStatus = std::move(status);
					}

					compatible = false;
					break;
				}
			}

			if (!compatible)
			{
				continue;
			}

			if (stored && (stored->size() != box.PatternSpawns.size() ||
						   !std::equal(
							   stored->begin(),
							   stored->end(),
							   box.PatternSpawns.begin(),
							   [](const auto& left, const auto& right)
							   {
								   return left.strPatternId == right.strPatternId &&
										  left.strAnchorKind == right.strAnchorKind &&
										  left.PositionOffset == right.PositionOffset &&
										  left.fYawOffsetDegrees == right.fYawOffsetDegrees;
							   })))
			{
				outStatus =
					"This Summon has multiple different stored spawn layouts. Use a separate Summon definition for each layout.";
				return false;
			}

			stored = &box.PatternSpawns;
		}
	}

	if (!stored && !rejectedStatus.empty())
	{
		outStatus = "The stored Summon layout cannot be appended here: " + rejectedStatus;
		return false;
	}

	if (stored)
	{
		outSpawns = *stored;
	}

	return true;
}
NS_END

NS_BEGIN(Client)

// 이 함수는 이름 있는 정의를 추가하며 어느 Pattern에 몇 actor를 놓을지는 별도 occurrence와 재생 정책이 소유한다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_SummonResources
bool_t CKoukuSaydonActionWorkbench::Create_Summon(
	const string_view displayName, string& outSummonId, string& outStatus)
{
	if (!Has_Composition() || m_DraftEditor.Read().iNextSummonOrdinal >= 1000000u)
	{
		outStatus = m_strStatus = "Summon creation requires a loaded draft and an available ordinal.";
		return false;
	}

	KOUKU_SAYDON_COMPOSITION_DOCUMENT candidate = m_DraftEditor.Read();
	KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION summon;
	summon.strSummonId = "koukusaydon.g1.summon." + std::to_string(candidate.iNextSummonOrdinal++);
	summon.strDisplayName = string(displayName);

	const string summonId = summon.strSummonId;
	candidate.Summons.push_back(std::move(summon));

	// 판단 1. Summon 리소스의 Create가 새 재사용 정의를 만든다. 후보 문서에서 ordinal과 stable
	// ID를 배정하고 검증·commit 뒤에만 선택과 출력 ID를 바꾼다.
	if (!Commit_Candidate(
			std::move(candidate),
			"Created Summon " + summonId + ". Select it and press Append Summon at Cursor.",
			outStatus))
	{
		return false;
	}

	m_strSelectedSummonId = summonId;
	outSummonId = summonId;

	return true;
}

// Summon 리소스의 Delete가 호출한다. 정상 문서와 격리 원본까지 참조를 조사하고 참조가 없다고 확인한 정의만 후보에서 제거한다.
// 참조 미해결이나 commit 실패는 현재 정의와 선택을 보존한다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_SummonResources
bool_t CKoukuSaydonActionWorkbench::Delete_Summon(const string_view summonId, string& outStatus)
{
	KOUKU_SAYDON_COMPOSITION_DOCUMENT candidate = m_DraftEditor.Read();
	const auto found = std::find_if(
		candidate.Summons.begin(),
		candidate.Summons.end(),
		[summonId](const KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION& summon)
		{
			return summon.strSummonId == summonId;
		});

	// 판단 1. candidate.Summons의 끝 반복자는 실제 항목을 가리키지 않는다. 찾지 못한 이유를 outStatus에 기록한다.
	if (found == candidate.Summons.end())
	{
		outStatus = m_strStatus = "Summon delete target is absent.";
		return false;
	}

	bool_t unresolvedReferences = false;
	const size_t references = Count_SummonReferences(candidate, summonId, &unresolvedReferences);

	if (unresolvedReferences)
	{
		outStatus = m_strStatus = "Repair the invalid Pattern Summon references before deleting a Summon.";
		return false;
	}

	if (0u != references)
	{
		outStatus = m_strStatus =
			"Delete its " + std::to_string(references) + " Summon box(es) first; a referenced Summon is preserved.";
		return false;
	}

	candidate.Summons.erase(found);

	if (!Commit_Candidate(std::move(candidate), "Deleted Summon.", outStatus))
	{
		return false;
	}

	if (m_strSelectedSummonId == summonId)
	{
		m_strSelectedSummonId.clear();
	}

	return true;
}

// 리소스 Append가 정의 ID와 새 occurrence를 연결한다. 이름 전용 정의의 유일한 저장 배치는 복사하고,
// child 전체 길이가 필요하면 기존 lane 수명 확장 경로를 사용한다. typed 정책과 미배치 새 정의는 기존 동작을 유지한다.
// 후보 검증·commit 성공 뒤에만 선택을 바꾸며 실패하면 ordinal·문서·선택·출력 ID를 그대로 보존한다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_SummonResources
bool_t CKoukuSaydonActionWorkbench::Append_SummonBox(
	const string_view patternId,
	const string_view summonId,
	const uint32_t startMs,
	const uint32_t durationMs,
	string& outOccurrenceId,
	string& outStatus)
{
	KOUKU_SAYDON_COMPOSITION_DOCUMENT candidate = m_DraftEditor.Read();
	KOUKU_SAYDON_COMPOSITION_PATTERN* const pattern = Find_Pattern(candidate, patternId);

	// 판단 1. pattern의 멤버 iNextSummonOccurrenceOrdinal에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pattern || !pattern->strLoadError.empty())
	{
		outStatus = m_strStatus = "Append Summon requires an editable Pattern selected in Patterns.";
		return false;
	}

	const auto* definition = Find_Summon(candidate, summonId);

	if (nullptr == definition)
	{
		outStatus = m_strStatus = "Append Summon target definition is absent.";
		return false;
	}

	if (pattern->iNextSummonOccurrenceOrdinal >= 1000000u)
	{
		outStatus = m_strStatus = "Summon box stable ID ordinals are exhausted.";
		return false;
	}

	KOUKU_SAYDON_COMPOSITION_SUMMON_OCCURRENCE box;

	if (!Resolve_StoredSummonPatternSpawns(candidate, *pattern, *definition, box.PatternSpawns, outStatus))
	{
		m_strStatus = outStatus;
		return false;
	}

	const bool reusedLayout = !box.PatternSpawns.empty();
	const uint32_t lifetimeMs = Pattern_DurationMs(*pattern);

	if (!reusedLayout && 0u == lifetimeMs)
	{
		outStatus = m_strStatus = "Append Summon requires a Pattern lifetime. Append an animation action first.";
		return false;
	}

	box.strOccurrenceId = pattern->strPatternId + ".summon." + std::to_string(pattern->iNextSummonOccurrenceOrdinal++);
	box.strSummonId = string(summonId);

	if (reusedLayout)
	{
		// 재사용은 요청한 발생 시각을 유지한다. child 수명과 요청 길이 중 큰 값을 확보하고
		// 원본의 spawn ID 대신 새 box 안에서 유일한 ID를 발급하여 이후 배치 편집을 독립시킨다.
		box.iStartMs = startMs;
		box.iDurationMs = (std::max)(durationMs, 1u);

		for (size_t index = 0u; index < box.PatternSpawns.size(); ++index)
		{
			auto& spawn = box.PatternSpawns[index];
			spawn.strSpawnId = box.strOccurrenceId + ".spawn." + std::to_string(index + 1u);

			if (const auto* child = Find_Pattern(candidate, spawn.strPatternId))
			{
				box.iDurationMs = (std::max)(box.iDurationMs, Pattern_DurationMs(*child));
			}
		}
	}
	else
	{
		box.iStartMs = (std::min)(startMs, lifetimeMs - 1u);
		box.iDurationMs = std::clamp(durationMs, 1u, lifetimeMs - box.iStartMs);
	}

	const string occurrenceId = box.strOccurrenceId;
	pattern->SummonOccurrences.push_back(std::move(box));

	if (reusedLayout && !Extend_PatternLifetimeForAuthoredLanes(*pattern, outStatus))
	{
		m_strStatus = outStatus;
		return false;
	}

	if (!Commit_Candidate(
			std::move(candidate),
			reusedLayout ? "Appended Summon with its stored spawn layout." : "Appended Summon box.",
			outStatus))
	{
		return false;
	}

	m_strSelectedPatternId = string(patternId);
	m_TimelinePanel.selectedStageIds.clear();
	m_TimelinePanel.selectedOccurrenceIds.clear();
	m_strSelectedStageId.clear();
	m_SelectedBoxes[BOX_DETAIL_TRACK::ANIMATION].clear();
	m_SelectedBoxes[BOX_DETAIL_TRACK::LOGIC].clear();
	m_SelectedBoxes[BOX_DETAIL_TRACK::SUMMON] = occurrenceId;
	m_SelectedBoxes[BOX_DETAIL_TRACK::WORLD].clear();
	m_SelectedBoxes[BOX_DETAIL_TRACK::SCENE_PROFILE].clear();
	m_SelectedBoxes[BOX_DETAIL_TRACK::PRESENTATION].clear();
	m_SelectedBoxes[BOX_DETAIL_TRACK::PATTERN].clear();
	m_TimelinePanel.selectionPatternId = m_strSelectedPatternId;
	Synchronize_EditorFields();
	outOccurrenceId = occurrenceId;

	return true;
}

// 타임라인 이동·trim과 상세 시간창 편집이 공유한다. 끝 시각을 64-bit로 계산해 양수 수명과 Pattern 내부 범위를 확인한다.
// 같은 시간은 no-op이고 유효한 후보만 commit한다. 연결된 child 재생 정책의 의미 검증은 공통 문서 validator가 맡는다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_SummonBoxDetails
bool_t CKoukuSaydonActionWorkbench::Set_SummonBoxWindow(
	const string_view patternId,
	const string_view occurrenceId,
	const uint32_t startMs,
	const uint32_t durationMs,
	string& outStatus)
{
	KOUKU_SAYDON_COMPOSITION_DOCUMENT candidate = m_DraftEditor.Read();
	KOUKU_SAYDON_COMPOSITION_PATTERN* const pattern = Find_Pattern(candidate, patternId);
	KOUKU_SAYDON_COMPOSITION_SUMMON_OCCURRENCE* const box =
		nullptr == pattern ? nullptr : Find_SummonBox(*pattern, occurrenceId);

	// 판단 1. box의 멤버 iStartMs에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == box)
	{
		outStatus = m_strStatus = "Summon box window target is absent.";
		return false;
	}

	const uint64_t lifetimeMs = Pattern_DurationMs(*pattern);
	const uint64_t endMs = static_cast<uint64_t>(startMs) + durationMs;

	if (0u == durationMs || endMs > lifetimeMs)
	{
		outStatus = m_strStatus =
			"Summon box window must stay inside the Pattern lifetime of " + std::to_string(lifetimeMs) + " ms.";
		return false;
	}

	if (box->iStartMs == startMs && box->iDurationMs == durationMs)
	{
		outStatus = m_strStatus = "Summon box window is unchanged.";
		return true;
	}

	box->iStartMs = startMs;
	box->iDurationMs = durationMs;

	return Commit_Candidate(std::move(candidate), "Updated Summon box window.", outStatus);
}

// 상세 Delete가 선택 occurrence를 후보에서 제거한다. 나머지 참조를 포함한 문서 검증을 통과해야 교체되며 실패하면 원래 box를 보존한다.
// 성공한 뒤 삭제 대상이 현재 선택일 때만 선택을 비우고 상세 입력을 다시 동기화한다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_SummonBoxDetails
bool_t CKoukuSaydonActionWorkbench::Delete_SummonBox(
	const string_view patternId, const string_view occurrenceId, string& outStatus)
{
	KOUKU_SAYDON_COMPOSITION_DOCUMENT candidate = m_DraftEditor.Read();
	KOUKU_SAYDON_COMPOSITION_PATTERN* const pattern = Find_Pattern(candidate, patternId);

	// 판단 1. pattern의 멤버 SummonOccurrences에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pattern)
	{
		outStatus = m_strStatus = "Summon box delete Pattern is absent.";
		return false;
	}

	const auto found = std::find_if(
		pattern->SummonOccurrences.begin(),
		pattern->SummonOccurrences.end(),
		[occurrenceId](const KOUKU_SAYDON_COMPOSITION_SUMMON_OCCURRENCE& box)
		{
			return box.strOccurrenceId == occurrenceId;
		});

	// 판단 2. pattern->SummonOccurrences의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == pattern->SummonOccurrences.end())
	{
		outStatus = m_strStatus = "Summon box delete target is absent.";
		return false;
	}

	pattern->SummonOccurrences.erase(found);

	if (!Commit_Candidate(std::move(candidate), "Deleted Summon box.", outStatus))
	{
		return false;
	}

	if (m_SelectedBoxes[BOX_DETAIL_TRACK::SUMMON] == occurrenceId)
	{
		m_SelectedBoxes[BOX_DETAIL_TRACK::SUMMON].clear();
		Synchronize_EditorFields();
	}

	return true;
}

// 리소스와 occurrence 상세가 공유하는 재생 정책 화면이다. stable Summon ID마다 원본과 미적용 draft 한 쌍을 저장한다.
// 원본 정의가 바뀌었을 때만 draft를 다시 맞추며 일반 프레임에는 작성 중 입력을 유지한다. true면 source 선택 또는 commit 시도로 호출자가 그리기를 멈춘다.
bool_t CKoukuSaydonActionWorkbench::Render_SummonPolicy(
	const KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION& summon, const KOUKU_SAYDON_COMPOSITION_PATTERN* parent)
{
	// source는 마지막으로 본 공유 정의, draft는 아직 Apply하지 않은 정책이다. 둘의 수명을 같은 ID에 묶는다.
	auto& [source, draft] = m_SummonPolicyDrafts[summon.strSummonId];

	if (source != summon)
	{
		source = summon;
		draft = summon;
	}

	ImGui::SeparatorText("Summon Playback");
	ImGui::TextDisabled(
		"Shared settings for %zu placed Summon box(es).",
		Count_SummonReferences(m_DraftEditor.Read(), summon.strSummonId));

	const bool cross = draft.strSummonKind == "CROSS_DIRECTION_CLONES";
	const bool gaze = draft.strSummonKind == "REAL_GAZE_CLONES";
	const char_t* behavior = gaze ? "Real Saydon and three decoys"
								  : (cross ? "Four directions: one real body" : "Explicit spawned Patterns");

	// 판단 1. ‘Behavior’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::BeginCombo("Behavior##SummonPolicy", behavior))
	{
		const auto setKind = [&](const string& kind)
		{
			draft.strSummonKind = kind;
			draft.DirectionPatternIds.clear();
			draft.strCloneEndStageId.clear();
			draft.strRealPatternId.clear();
			draft.strSourceLogicId.clear();
			draft.bRandomRealSlot = false;
		};

		// 판단 1-1. ‘Explicit spawned Patterns’에 선택 입력이 들어온 프레임에만 setKind을 호출한다.
		if (ImGui::Selectable("Explicit spawned Patterns", !cross && !gaze) && (cross || gaze))
		{
			setKind("");
		}

		if (ImGui::Selectable("Four directions: one real body", cross) && !cross)
		{
			setKind("CROSS_DIRECTION_CLONES");
			draft.DirectionPatternIds.resize(4u);
		}

		if (ImGui::Selectable("Real Saydon and three decoys", gaze) && !gaze)
		{
			setKind("REAL_GAZE_CLONES");
		}

		ImGui::EndCombo();
	}

	if (draft.strSummonKind == "REAL_GAZE_CLONES")
	{
		const auto* selected = Find_Logic(m_DraftEditor.Read(), draft.strSourceLogicId);

		if (ImGui::BeginCombo(
				"Source Logic##RealSaydonSummon",
				selected ? selected->strDisplayName.c_str() : "(select REAL_GAZE_TELEPORT)"))
		{
			for (const auto& logic : m_DraftEditor.Read().Logics)
			{
				if (logic.strLogicType != "TRIGGER" || logic.strTriggerKind != "REAL_GAZE_TELEPORT")
				{
					continue;
				}

				string status;

				if (parent && !CKoukuSaydonCompositionDocument::Validate_SummonPatternTarget(
								  m_DraftEditor.Read(),
								  *parent,
								  logic.Clones.strClonePatternId,
								  status))
				{
					continue;
				}

				if (ImGui::Selectable(
						(logic.strDisplayName + "##" + logic.strLogicId).c_str(),
						draft.strSourceLogicId == logic.strLogicId))
				{
					draft.strSourceLogicId = logic.strLogicId;
				}
			}

			ImGui::EndCombo();
		}

		ImGui::Checkbox("Random real slot among the four saved positions", &draft.bRandomRealSlot);
		ImGui::TextWrapped(
			"Source Logic owns the saved positions, facing and decoy Pattern. This Summon box owns spawn time and lifetime. The Server chooses one real slot once per play; the remaining three slots are decoys.");
		ImGui::TextWrapped(
			"Disable the old REAL_GAZE_TELEPORT box before placing this Summon over its window. Apply Summon Playback, then Play Pattern to see the actual actors and judgement. Play Preview does not execute this Server summon.");

		if (selected)
		{
			ImGui::TextDisabled(
				"Source: %s | Clone Pattern: %s",
				selected->strLogicId.c_str(),
				selected->Clones.strClonePatternId.c_str());
		}
	}
	else if (draft.strSummonKind == "CROSS_DIRECTION_CLONES")
	{
		draft.DirectionPatternIds.resize(4u);
		constexpr array<const char*, 4u> labels{"Front Pattern", "Back Pattern", "Left Pattern", "Right Pattern"};

		for (size_t direction = 0u; direction < labels.size(); ++direction)
		{
			auto& id = draft.DirectionPatternIds[direction];
			const auto* selected = Find_Pattern(m_DraftEditor.Read(), id);

			if (ImGui::BeginCombo(labels[direction], selected ? selected->strDisplayName.c_str() : "(select Pattern)"))
			{
				for (const auto& candidate : m_DraftEditor.Read().Patterns)
				{
					// 판단 2. 이번 순회의 ID 기준은 "MECHANIC"이다. candidate.strCategory 값이 다르면 이 항목을 건너뛴다.
					if (!candidate.strLoadError.empty() || candidate.strCategory != "MECHANIC" ||
						candidate.Stages.empty() || !candidate.PatternOccurrences.empty() ||
						!candidate.SummonOccurrences.empty() || !candidate.WorldOccurrences.empty() ||
						!candidate.SceneProfileOccurrences.empty() || candidate.BossMotion ||
						candidate.bResetBossToSpawn || candidate.ResetBossYawDegrees ||
						candidate.bEnterCombatOnFinish ||
						Find_TimelineParent(m_DraftEditor.Read(), candidate.strPatternId))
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

			ImGui::SameLine();
			ImGui::PushID(static_cast<int>(direction));
			ImGui::BeginDisabled(!selected || !selected->strLoadError.empty());

			const bool openSource = ImGui::SmallButton("Open Source Pattern");
			ImGui::EndDisabled();
			ImGui::PopID();

			if (openSource)
			{
				const auto childId = id;
				const auto parentId = parent ? parent->strPatternId : string{};
				string status;

				if (Select_PatternById(childId, status))
				{
					m_strParentReturnPatternId = parentId;
				}

				return true;
			}
		}

		const auto* realPattern = Find_Pattern(m_DraftEditor.Read(), draft.strRealPatternId);

		if (ImGui::BeginCombo(
				"Real body##SummonPolicy",
				realPattern ? realPattern->strDisplayName.c_str() : "Automatic: nearest arena center"))
		{
			if (ImGui::Selectable("Automatic: nearest arena center", draft.strRealPatternId.empty()))
			{
				draft.strRealPatternId.clear();
			}

			for (const auto& id : draft.DirectionPatternIds)
			{
				if (const auto* child = Find_Pattern(m_DraftEditor.Read(), id))
				{
					if (ImGui::Selectable(
							(child->strDisplayName + "##real-" + id).c_str(),
							draft.strRealPatternId == id))
					{
						draft.strRealPatternId = id;
					}
				}
			}

			ImGui::EndCombo();
		}

		if (ImGui::BeginCombo(
				"Clones play through##SummonPolicy",
				draft.strCloneEndStageId.empty() ? "(select Stage)" : draft.strCloneEndStageId.c_str()))
		{
			if (const auto* first = Find_Pattern(m_DraftEditor.Read(), draft.DirectionPatternIds.front()))
			{
				for (const auto& stage : first->Stages)
				{
					// 첫 방향의 Stage 이름을 나머지 세 방향도 가져야 한 종료 Stage로 세 clone의 수명을 표현할 수 있다.
					const bool common = std::all_of(
						draft.DirectionPatternIds.begin(),
						draft.DirectionPatternIds.end(),
						[&](const auto& id)
						{
							const auto* child = Find_Pattern(m_DraftEditor.Read(), id);

							return child && std::any_of(
												child->Stages.begin(),
												child->Stages.end(),
												[&](const auto& other)
												{
													return other.strStageId == stage.strStageId;
												});
						});

					if (common &&
						ImGui::Selectable(stage.strStageId.c_str(), stage.strStageId == draft.strCloneEndStageId))
					{
						draft.strCloneEndStageId = stage.strStageId;
					}
				}
			}

			ImGui::EndCombo();
		}

		ImGui::TextWrapped(
			"The selected real body plays its full animation and Effects. Automatic chooses the direction ending nearest the arena center. The other three clones disappear after the selected Stage. The Summon lifetime must cover all four Patterns.");
	}
	else
	{
		ImGui::TextWrapped("Each Summon box configures its own spawned Pattern rows. A name alone creates no actors.");
	}

	ImGui::BeginDisabled(draft == summon || !Has_Composition());

	// 판단 3. 미완성 draft를 바로 공유 문서에 쓰지 않는다. 네 정책 필드만 후보에 복사하고 전체 참조 검증 후 교체한다.
	if (ImGui::Button("Apply Summon Playback"))
	{
		auto candidate = m_DraftEditor.Read();
		const auto found = std::find_if(
			candidate.Summons.begin(),
			candidate.Summons.end(),
			[&](const auto& value)
			{
				return value.strSummonId == summon.strSummonId;
			});

		// 판단 3-1. found가 candidate.Summons의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (found != candidate.Summons.end())
		{
			found->strSummonKind = draft.strSummonKind;
			found->strSourceLogicId = draft.strSourceLogicId;
			found->bRandomRealSlot = draft.bRandomRealSlot;
			found->DirectionPatternIds = draft.DirectionPatternIds;
			found->strCloneEndStageId = draft.strCloneEndStageId;
			found->strRealPatternId = draft.strRealPatternId;
			string status;
			(void)Commit_Candidate(std::move(candidate), "Updated Summon playback. Save to keep the changes.", status);
		}

		ImGui::EndDisabled();
		return true;
	}

	ImGui::EndDisabled();
	ImGui::SameLine();

	if (ImGui::Button("Reset Summon Playback"))
	{
		draft = summon;
	}

	return false;
}

// Resources의 Summon 탭이다. 재사용 정의 선택과 재생 정책 편집, 선택 Pattern의 발생 시각·수명 배치를 이어 준다.
// 선택 Pattern과 정의는 문서에서 차용하므로 Rename·정책 Apply·Append·Delete 뒤에는 현재 그리기를 끝낸다.
void CKoukuSaydonActionWorkbench::Render_SummonResources()
{
	ImGui::SeparatorText("Summon Catalog");
	ImGui::TextDisabled(
		"%zu summons | Create names what a Pattern spawns; Append places its spawn time and lifetime.",
		m_DraftEditor.Read().Summons.size());
	ImGui::TextWrapped("%s", m_strStatus.c_str());

	const KOUKU_SAYDON_COMPOSITION_PATTERN* const selectedPattern =
		Find_Pattern(m_DraftEditor.Read(), m_strSelectedPatternId);
	const bool_t patternEditable = nullptr != selectedPattern && selectedPattern->strLoadError.empty();
	const string targetPatternName = nullptr == selectedPattern ? string("none") : selectedPattern->strDisplayName;
	const uint32_t lifetimeMs = nullptr == selectedPattern ? 0u : Pattern_DurationMs(*selectedPattern);

	if (ImGui::BeginChild("##KoukuSummonList", ImVec2(0.f, 160.f), ImGuiChildFlags_Borders))
	{
		if (m_DraftEditor.Read().Summons.empty())
		{
			ImGui::TextDisabled("No Summon yet. Name it and press Create Summon.");
		}

		for (const KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION& summon : m_DraftEditor.Read().Summons)
		{
			const string label = summon.strDisplayName + "##" + summon.strSummonId;

			if (ImGui::Selectable(label.c_str(), m_strSelectedSummonId == summon.strSummonId))
			{
				m_strSelectedSummonId = summon.strSummonId;
			}

			// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip(
					"%s | %zu box(es)",
					summon.strSummonId.c_str(),
					Count_SummonReferences(m_DraftEditor.Read(), summon.strSummonId));
			}
		}
	}

	ImGui::EndChild();

	ImGui::SeparatorText("Create Summon");
	ImGui::InputTextWithHint(
		"##NewKoukuSummonName",
		"Summon display name",
		m_NewSummonName,
		std::size(m_NewSummonName));
	ImGui::SameLine();
	ImGui::BeginDisabled('\0' == m_NewSummonName[0] || !Has_Composition());

	if (ImGui::Button("Create Summon"))
	{
		string summonId;
		string status;

		if (Create_Summon(m_NewSummonName, summonId, status))
		{
			m_NewSummonName[0] = '\0';
		}

		ImGui::EndDisabled();
		return;
	}

	ImGui::EndDisabled();

	const KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION* const selectedSummon =
		Find_Summon(m_DraftEditor.Read(), m_strSelectedSummonId);

	// 판단 2. selectedSummon의 멤버 strSummonId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == selectedSummon)
	{
		return;
	}

	const string summonId = selectedSummon->strSummonId;
	const string summonName = selectedSummon->strDisplayName;
	bool_t unresolvedReferences = false;
	const size_t references = Count_SummonReferences(m_DraftEditor.Read(), summonId, &unresolvedReferences);
	ImGui::SeparatorText("Selected Summon");
	ImGui::TextWrapped("%s", summonName.c_str());

	if (Render_RenameControl(RENAME_TARGET::SUMMON, summonId, summonName))
	{
		return;
	}

	ImGui::TextDisabled("%s | %zu box(es)", summonId.c_str(), references);

	if (Render_SummonPolicy(*selectedSummon, selectedPattern))
	{
		return;
	}

	ImGui::Checkbox("Until Pattern end##NewKoukuSummonBox", &m_bNewSummonBoxToPatternEnd);

	if (!m_bNewSummonBoxToPatternEnd)
	{
		ImGui::SameLine();
		ImGui::SetNextItemWidth(120.f);
		ImGui::InputInt("Box ms##NewKoukuSummonBox", &m_iNewSummonBoxDurationMs, 100, 1000);
		m_iNewSummonBoxDurationMs = std::clamp(m_iNewSummonBoxDurationMs, 1, static_cast<int32_t>(MAX_EDITOR_TIME_MS));
	}

	ImGui::BeginDisabled(!patternEditable);

	// 판단 3. ‘Append Summon at Cursor’에 선택 입력이 들어온 프레임에만 Append_SummonBox을 호출한다.
	if (ImGui::Button("Append Summon at Cursor"))
	{
		const uint32_t durationMs =
			m_bNewSummonBoxToPatternEnd
				? (lifetimeMs > m_TimelinePanel.cursorMs ? lifetimeMs - m_TimelinePanel.cursorMs : 1u)
				: static_cast<uint32_t>(m_iNewSummonBoxDurationMs);
		string occurrenceId;
		string status;
		(void)Append_SummonBox(
			m_strSelectedPatternId,
			summonId,
			m_TimelinePanel.cursorMs,
			durationMs,
			occurrenceId,
			status);
		ImGui::EndDisabled();
		return;
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(0u != references || unresolvedReferences);

	if (ImGui::Button("Delete Summon"))
	{
		string status;
		(void)Delete_Summon(summonId, status);
		ImGui::EndDisabled();
		return;
	}

	ImGui::EndDisabled();

	if (!patternEditable)
	{
		ImGui::TextDisabled("Select an editable Pattern in Patterns to append this Summon.");
	}

	ImGui::TextDisabled(
		"Append target: %s | cursor %u ms | lifetime %u ms",
		targetPatternName.c_str(),
		m_TimelinePanel.cursorMs,
		lifetimeMs);
}

// Summon 상세가 복사한 spawn 목록의 각 행을 편집한다. choices의 Pattern 포인터는 현재 m_Draft에서 이 호출 동안만 차용한다.
// Pattern 선택·좌표·yaw·추가·삭제는 임시 spawns와 changed에만 기록하고 문서 교체는 상위 상세의 검증 경계에 남긴다.
void CKoukuSaydonActionWorkbench::Render_SummonSpawnRows(
	vector<KOUKU_SAYDON_COMPOSITION_SUMMON_PATTERN_SPAWN>& spawns,
	const vector<const KOUKU_SAYDON_COMPOSITION_PATTERN*>& choices,
	bool& changed)
{
	for (size_t index = 0u; index < spawns.size(); ++index)
	{
		auto& spawn = spawns[index];
		ImGui::PushID(spawn.strSpawnId.c_str());

		const auto* selected = Find_Pattern(m_DraftEditor.Read(), spawn.strPatternId);

		// 판단 1. ‘Pattern’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
		if (ImGui::BeginCombo("Pattern", selected ? selected->strDisplayName.c_str() : spawn.strPatternId.c_str()))
		{
			for (const auto* choice : choices)
			{
				if (ImGui::Selectable(
						(choice->strDisplayName + "##" + choice->strPatternId).c_str(),
						choice->strPatternId == spawn.strPatternId))
				{
					spawn.strPatternId = choice->strPatternId;
					changed = true;
				}
			}

			ImGui::EndCombo();
		}

		ImGui::TextDisabled("%s", spawn.strSpawnId.c_str());
		float offset[3] = {
			static_cast<float>(spawn.PositionOffset[0]),
			static_cast<float>(spawn.PositionOffset[1]),
			static_cast<float>(spawn.PositionOffset[2])};

		if (ImGui::BeginCombo("Spawn space", spawn.strAnchorKind == "MAP" ? "Map fixed" : "Boss relative"))
		{
			if (ImGui::Selectable("Boss relative", spawn.strAnchorKind == "BOSS"))
			{
				spawn.strAnchorKind = "BOSS";
				changed = true;
			}

			if (ImGui::Selectable("Map fixed", spawn.strAnchorKind == "MAP"))
			{
				spawn.strAnchorKind = "MAP";
				changed = true;
			}

			ImGui::EndCombo();
		}

		// MAP 값은 world XYZ, BOSS 값은 owner의 시작 pose 기준 offset이다. 같은 배열의 의미를 anchor가 결정한다.
		const bool fixed = spawn.strAnchorKind == "MAP";
		const float positionLimit = fixed ? 100000.f : 1000.f;

		if (ImGui::DragFloat3(
				fixed ? "World position (m)" : "Position offset (m)",
				offset,
				0.05f,
				-positionLimit,
				positionLimit,
				"%.2f",
				ImGuiSliderFlags_AlwaysClamp))
		{
			for (size_t axis = 0u; axis < 3u; ++axis)
			{
				spawn.PositionOffset[axis] = offset[axis];
			}

			changed = true;
		}

		const auto character = CAnimationTargetService::Resolve_SceneCharacter();
		const auto transform = character ? character->Get_Transform() : nullptr;

		if (fixed)
		{
			ImGui::BeginDisabled(!transform);

			if (ImGui::SmallButton("Use Player Position") && transform)
			{
				float3_t position;

				XMStoreFloat3(&position, transform->Get_State(STATE::POSITION));
				spawn.PositionOffset = {position.x, position.y, position.z};
				changed = true;
			}

			ImGui::EndDisabled();
		}

		float yaw = static_cast<float>(spawn.fYawOffsetDegrees);

		if (ImGui::DragFloat(
				fixed ? "World yaw (degrees)" : "Yaw offset (degrees)",
				&yaw,
				0.5f,
				-360.f,
				360.f,
				"%.1f",
				ImGuiSliderFlags_AlwaysClamp))
		{
			spawn.fYawOffsetDegrees = yaw;
			changed = true;
		}

		if (ImGui::SmallButton("Remove spawned Pattern"))
		{
			// erase는 뒤 원소를 당겨 spawn 참조를 무효화할 수 있다. 이번 반복을 바로 끝내고 다음 프레임에 vector와 ID를 다시 읽는다.
			spawns.erase(spawns.begin() + index);
			changed = true;
			ImGui::PopID();
			break;
		}

		ImGui::PopID();
	}

	ImGui::BeginDisabled(spawns.size() >= 16u || choices.empty());

	if (ImGui::Button("Add spawned Pattern") && !choices.empty())
	{
		KOUKU_SAYDON_COMPOSITION_SUMMON_PATTERN_SPAWN spawn;

		// vector 위치가 아닌 stable spawn ID를 만든다. 삭제 뒤에도 살아 있는 ID와 충돌하지 않는 첫 ordinal을 찾는다.
		uint32_t ordinal = 1u;

		do
		{
			spawn.strSpawnId = "spawn." + std::to_string(ordinal++);
		} while (std::any_of(
			spawns.begin(),
			spawns.end(),
			[&](const auto& row)
			{
				return row.strSpawnId == spawn.strSpawnId;
			}));

		spawn.strPatternId = choices.front()->strPatternId;
		spawns.push_back(std::move(spawn));
		changed = true;
	}

	ImGui::EndDisabled();

	if (spawns.empty())
	{
		ImGui::TextDisabled(
			"No Pattern spawns: configure Four directions above or add spawned Patterns to create actors.");
	}

	if (choices.empty())
	{
		ImGui::TextDisabled(
			"Choose a leaf MECHANIC for this Gate and actor: Animation, BOSS Effect/Sound and airborne JUMP/SLAM are supported.");
	}
}

// 명시적 spawn이 비어 있을 때 양쪽 다섯 명씩의 MAP 배치를 만드는 상세 입력이다. 중심·간격·회전 편집값은 Workbench 세션에 둔다.
// 버튼을 누르면 임시 목록에 위치와 안쪽을 향하는 yaw를 생성한다. 보스 spawn 조회 실패는 이전 중심값을 보존한다.
void CKoukuSaydonActionWorkbench::Render_SummonFormation(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const string& occurrenceId,
	vector<KOUKU_SAYDON_COMPOSITION_SUMMON_PATTERN_SPAWN>& spawns,
	const vector<const KOUKU_SAYDON_COMPOSITION_PATTERN*>& choices,
	bool& changed)
{
	// 판단 1. ‘Create two rows: 5 left + 5 right’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (spawns.empty() && !choices.empty() && ImGui::TreeNode("Create two rows: 5 left + 5 right"))
	{
		if (m_strSummonFormationOwnerId != occurrenceId)
		{
			m_strSummonFormationOwnerId = occurrenceId;
			array<double, 3u> center;
			string status;

			if (Resolve_PresentationBossSpawnPosition(m_DraftEditor.Read().strAreaId, pattern, center, status))
			{
				for (size_t axis = 0u; axis < 3u; ++axis)
				{
					m_SummonFormationCenter[axis] = float(center[axis]);
				}
			}
		}

		const auto selected = std::find_if(
			choices.begin(),
			choices.end(),
			[&](const auto* choice)
			{
				return choice->strPatternId == m_strSummonFormationPatternId;
			});

		// 판단 1-1. choices의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 m_strSummonFormationPatternId에
		// choices.front()->strPatternId 값을 저장한다.
		if (selected == choices.end())
		{
			m_strSummonFormationPatternId = choices.front()->strPatternId;
		}

		const auto* child = Find_Pattern(m_DraftEditor.Read(), m_strSummonFormationPatternId);

		// 판단 1-2. ‘Formation Pattern’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
		if (ImGui::BeginCombo("Formation Pattern", child ? child->strDisplayName.c_str() : "(choose Pattern)"))
		{
			for (const auto* choice : choices)
			{
				if (ImGui::Selectable(
						(choice->strDisplayName + "##formation" + choice->strPatternId).c_str(),
						choice->strPatternId == m_strSummonFormationPatternId))
				{
					m_strSummonFormationPatternId = choice->strPatternId;
				}
			}

			ImGui::EndCombo();
		}

		ImGui::DragFloat3(
			"Formation center XYZ (m)",
			m_SummonFormationCenter,
			0.05f,
			-100000.f,
			100000.f,
			"%.2f",
			ImGuiSliderFlags_AlwaysClamp);

		if (ImGui::SmallButton("Use Boss Spawn Center"))
		{
			array<double, 3u> center;

			if (Resolve_PresentationBossSpawnPosition(m_DraftEditor.Read().strAreaId, pattern, center, m_strStatus))
			{
				for (size_t axis = 0u; axis < 3u; ++axis)
				{
					m_SummonFormationCenter[axis] = float(center[axis]);
				}
			}
		}

		const auto character = CAnimationTargetService::Resolve_SceneCharacter();
		const auto transform = character ? character->Get_Transform() : nullptr;
		ImGui::SameLine();
		ImGui::BeginDisabled(!transform);

		if (ImGui::SmallButton("Use Player Center") && transform)
		{
			float3_t center;

			XMStoreFloat3(&center, transform->Get_State(STATE::POSITION));
			m_SummonFormationCenter[0] = center.x;
			m_SummonFormationCenter[1] = center.y;
			m_SummonFormationCenter[2] = center.z;
		}

		ImGui::EndDisabled();
		ImGui::DragFloat(
			"Center to each side (m)",
			&m_fSummonFormationHalfWidth,
			0.05f,
			0.1f,
			1000.f,
			"%.2f",
			ImGuiSliderFlags_AlwaysClamp);
		ImGui::DragFloat(
			"Spacing along each row (m)",
			&m_fSummonFormationSpacing,
			0.05f,
			0.1f,
			1000.f,
			"%.2f",
			ImGuiSliderFlags_AlwaysClamp);
		ImGui::DragFloat(
			"Layout yaw (degrees)",
			&m_fSummonFormationYaw,
			0.5f,
			-360.f,
			360.f,
			"%.1f",
			ImGuiSliderFlags_AlwaysClamp);
		ImGui::TextWrapped(
			"Layout yaw rotates both rows around the center. All ten actors face inward. Each position and yaw can be edited after creation. Creating rows extends the box and Pattern when the child needs more time.");

		if (ImGui::Button("Create 10 spawned Patterns"))
		{
			// yaw 입력은 degree다. XZ 평면에서 local (x,z)를 회전하고 m 단위 중심을 더해 world 위치를 만든다.
			// 각 행은 중심에서 좌우 half width만큼 떨어지고 index-2는 다섯 점을 가운데 기준으로 대칭 배치한다.
			const double radians = XMConvertToRadians(m_fSummonFormationYaw);
			const double cosine = std::cos(radians), sine = std::sin(radians);

			// 판단 1-3. spawns에 넣을 값은 {-1, 1}의 각 항목에서 가져온다.
			for (const int side : {-1, 1})
			{
				for (int index = 0; index < 5; ++index)
				{
					KOUKU_SAYDON_COMPOSITION_SUMMON_PATTERN_SPAWN spawn;
					spawn.strSpawnId = string(side < 0 ? "left." : "right.") + std::to_string(index + 1);
					spawn.strPatternId = m_strSummonFormationPatternId;
					spawn.strAnchorKind = "MAP";

					const double x = side * m_fSummonFormationHalfWidth, z = (index - 2) * m_fSummonFormationSpacing;
					spawn.PositionOffset = {
						m_SummonFormationCenter[0] + x * cosine + z * sine,
						m_SummonFormationCenter[1],
						m_SummonFormationCenter[2] - x * sine + z * cosine};
					// 두 행이 서로 안쪽을 보도록 좌우 side에 반대 90도 yaw를 더하고 한 회전 안의 값으로 줄인다.
					spawn.fYawOffsetDegrees = std::remainder(double(m_fSummonFormationYaw) - side * 90.0, 360.0);
					spawns.push_back(std::move(spawn));
				}
			}

			changed = true;
		}

		ImGui::TreePop();
	}
}

// Details dispatcher가 선택 Pattern을 차용해 부른다. 시간창·공유 재생 정책과 이 box만의 spawn 목록을 구별해 편집한다.
// spawn 목록은 복사본으로 편집하고 child 수명까지 맞춘 후보를 한 번 검증·commit한다. 실패하면 기존 box와 preview를 유지한다.
void CKoukuSaydonActionWorkbench::Render_SummonBoxDetails(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	const KOUKU_SAYDON_COMPOSITION_SUMMON_OCCURRENCE* const box =
		Find_SummonBox(pattern, m_SelectedBoxes[BOX_DETAIL_TRACK::SUMMON]);

	// 판단 1. box의 멤버 strSummonId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == box)
	{
		return;
	}

	const KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION* const summon =
		Find_Summon(m_DraftEditor.Read(), box->strSummonId);
	const string patternId = pattern.strPatternId;
	const string occurrenceId = box->strOccurrenceId;
	const uint32_t lifetimeMs = Pattern_DurationMs(pattern);
	ImGui::SeparatorText("Summon Box");
	ImGui::Text("%s", occurrenceId.c_str());
	ImGui::Text("%s", nullptr == summon ? "(missing Summon)" : summon->strDisplayName.c_str());
	ImGui::TextDisabled("%s", box->strSummonId.c_str());
	ImGui::InputInt("Spawn ms##KoukuSummonBox", &m_iSummonBoxStartMs, 10, 100);
	ImGui::InputInt("Lifetime ms##KoukuSummonBox", &m_iSummonBoxDurationMs, 10, 100);
	m_iSummonBoxStartMs = std::clamp(m_iSummonBoxStartMs, 0, static_cast<int32_t>(MAX_EDITOR_TIME_MS));
	m_iSummonBoxDurationMs = std::clamp(m_iSummonBoxDurationMs, 1, static_cast<int32_t>(MAX_EDITOR_TIME_MS));

	// 판단 2. ‘Apply Window’에 선택 입력이 들어온 프레임에만 Set_SummonBoxWindow을 호출한다.
	if (ImGui::Button("Apply Window##KoukuSummonBox"))
	{
		string status;
		(void)Set_SummonBoxWindow(
			patternId,
			occurrenceId,
			static_cast<uint32_t>(m_iSummonBoxStartMs),
			static_cast<uint32_t>(m_iSummonBoxDurationMs),
			status);
		return;
	}

	ImGui::SameLine();

	if (ImGui::Button("To Pattern End##KoukuSummonBox"))
	{
		string status;
		(void)Set_SummonBoxWindow(
			patternId,
			occurrenceId,
			box->iStartMs,
			lifetimeMs > box->iStartMs ? lifetimeMs - box->iStartMs : 1u,
			status);
		return;
	}

	ImGui::TextDisabled(
		"The spawn appears at Spawn ms and despawns when Lifetime ends. Pattern lifetime %u ms.",
		lifetimeMs);

	if (summon && Render_SummonPolicy(*summon, &pattern))
	{
		return;
	}

	if (summon && !summon->strSummonKind.empty())
	{
		ImGui::TextWrapped(
			"This box owns all four actors through its Summon playback settings. Separate spawned Pattern rows are unnecessary.");

		if (ImGui::Button("Delete Summon Box"))
		{
			string status;
			(void)Delete_SummonBox(patternId, occurrenceId, status);
		}

		return;
	}

	ImGui::SeparatorText("Spawned Patterns");
	ImGui::TextWrapped(
		"Each row creates an independent actor at Spawn ms. Boss relative follows the owner's starting pose; Map fixed uses world XYZ and yaw. Animation, actor Effects and jump/landing Logic play on each actor.");
	ImGui::BeginDisabled(box->PatternSpawns.empty());

	if (ImGui::Button("World Preview##SummonPlacement"))
	{
		Queue_SummonBoxPreview(patternId, occurrenceId, true);
		// 버튼 클릭 시 아래 공통 EndDisabled에 도달하지 않으므로 열었던 UI 범위를 여기서 닫는다.
		ImGui::EndDisabled();
		return;
	}

	ImGui::EndDisabled();
	ImGui::TextWrapped(
		"Position and yaw edits update the existing preview actors at the paused cursor. World Preview starts at this Summon's spawn when the cursor is outside its lifetime.");

	// 아래 UI는 복사본만 편집한다. choices의 차용 포인터가 필요한 모든 그리기를 끝낸 후 candidate를 commit한다.
	auto spawns = box->PatternSpawns;
	bool changed = false;
	vector<const KOUKU_SAYDON_COMPOSITION_PATTERN*> choices;

	// 판단 3. choices에 넣을 값은 m_DraftEditor.Read().Patterns의 각 항목에서 가져온다.
	for (const auto& row : m_DraftEditor.Read().Patterns)
	{
		string status;

		if (CKoukuSaydonCompositionDocument::Validate_SummonPatternTarget(
				m_DraftEditor.Read(),
				pattern,
				row.strPatternId,
				status))
		{
			choices.push_back(&row);
		}
	}

	Render_SummonSpawnRows(spawns, choices, changed);
	Render_SummonFormation(pattern, occurrenceId, spawns, choices, changed);

	if (changed)
	{
		auto candidate = m_DraftEditor.Read();
		auto* editedPattern = Find_Pattern(candidate, patternId);
		auto* editedBox = editedPattern ? Find_SummonBox(*editedPattern, occurrenceId) : nullptr;

		if (editedBox)
		{
			// 개수 또는 spawn/Pattern ID가 바뀌면 actor 구성을 다시 만든다. 위치·yaw만 바뀌면 기존 preview actor를 갱신한다.
			const bool rebuildPreview =
				editedBox->PatternSpawns.size() != spawns.size() ||
				!std::equal(
					editedBox->PatternSpawns.begin(),
					editedBox->PatternSpawns.end(),
					spawns.begin(),
					spawns.end(),
					[](const auto& before, const auto& after)
					{
						return before.strSpawnId == after.strSpawnId && before.strPatternId == after.strPatternId;
					});

			editedBox->PatternSpawns = std::move(spawns);

			// 판단 4. 새 child의 전체 재생 길이가 box에 들어가도록 수명을 늘린 뒤 상위 Pattern의 모든 lane 끝도 검증한다.
			for (const auto& spawn : editedBox->PatternSpawns)
			{
				if (const auto* child = Find_Pattern(candidate, spawn.strPatternId))
				{
					editedBox->iDurationMs = (std::max)(editedBox->iDurationMs, Pattern_DurationMs(*child));
				}
			}

			string status;

			if (!Extend_PatternLifetimeForAuthoredLanes(*editedPattern, status))
			{
				m_strStatus = status;
				return;
			}

			if (Commit_Candidate(
					std::move(candidate),
					"Updated this Summon box's spawned Patterns and preserved their complete lifetime. Save to keep the changes.",
					status))
			{
				Synchronize_EditorFields();
				Queue_SummonBoxPreview(patternId, occurrenceId, rebuildPreview);
			}
		}

		return;
	}

	if (ImGui::Button("Delete Summon Box"))
	{
		string status;
		(void)Delete_SummonBox(patternId, occurrenceId, status);
	}
}

NS_END
