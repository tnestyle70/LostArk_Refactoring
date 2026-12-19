// 여러 편집 도메인이 함께 쓰는 stable ID 조회, 시간/배치 검증이다. 반환 포인터는 호출자가 전달한 문서가 교체되기 전까지만 유효하다.
#include "imgui.h"
#include "Client_StdDefines.h"
#include "KoukuSaydonActionWorkbench.h"
#include "KoukuSaydonActionWorkbench_Internal.h"
#include "KoukuSaydonActionWorkbench_CameraLookup.h"
#include "CompositionTimeline.h"

// 이 도메인에서 직접 사용하는 런타임/저작 자료의 선언이다.
#include "Level_KoukuSaydonArena.h"
#include "ProjectDataRoot.h"
#include "WorldGameplayDocument.h"

// 후보 값 복사, stable ID 조회, 시간/좌표 계산에 필요한 표준 타입이다.

#include <cctype>
#include <cstring>
#include "KoukuWorkbenchWorkspaceOperations.h"

using namespace Client::KoukuWorkbenchHelpers;

using namespace Client::KoukuWorkbenchDetail;

NS_BEGIN(Client::KoukuWorkbenchHelpers)
// 현재 패턴에서 완료 시 연결할 후속 경로가 설정되어 있는지 검사한다.
bool Has_CompletionChain(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	if (!pattern.strLoopStartPatternOccurrenceId.empty() || pattern.bPlayChildrenSequentially)
	{
		return true;
	}

	return std::any_of(
		pattern.LogicOccurrences.begin(),
		pattern.LogicOccurrences.end(),
		[&](const auto& box)
		{
			const auto* logic = Find_Logic(document, box.strLogicId);

			return box.bEnabled && logic && logic->strJudgementKind == "PATTERN_COMPLETION_COUNT";
		});
}

// Server의 진입 조건과 같이 활성 ENTER_AREA 박스의 유일한 Success가 MARIO_ENTER Result인지 확인한다.
// 해당 결과는 Server에서 Mario 진입으로 처리하므로 로컬 preview만으로 표현할 수 없다.
bool Owns_ServerMarioEntry(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	return std::any_of(
		pattern.LogicOccurrences.begin(),
		pattern.LogicOccurrences.end(),
		[&](const auto& box)
		{
			const auto* logic = Find_Logic(document, box.strLogicId);

			if (!box.bEnabled || !logic || logic->strTriggerKind != "ENTER_AREA" || box.OnSuccessLogicIds.size() != 1u)
			{
				return false;
			}

			const auto* result = Find_Logic(document, box.OnSuccessLogicIds.front());

			return result && result->strOutcomeKind == "MARIO_ENTER";
		});
}

// 부모의 자식 박스는 occurrence별 Logic ID를 부여한 확장 timeline에 들어 있다.
// 자식의 Mario 진입을 보려면 확장이 필요하며 문서를 복사하므로 클릭 처리에서만 호출한다.
bool Has_ServerMarioEntry(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	if (Owns_ServerMarioEntry(document, pattern))
	{
		return true;
	}

	if (pattern.PatternOccurrences.empty())
	{
		return false;
	}

	KOUKU_SAYDON_COMPOSITION_DOCUMENT expanded;
	string status;

	// 판단 1. Find_Pattern도 expanded를 사용하므로 먼저 Try_ExpandPatternDocument의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CKoukuSaydonCompositionDocument::Try_ExpandPatternDocument(document, pattern.strPatternId, expanded, status))
	{
		return false;
	}

	const auto* row = Find_Pattern(expanded, pattern.strPatternId);

	return row && Owns_ServerMarioEntry(expanded, *row);
}

// Server에서만 결과가 생기는 Pattern은 Server 시계를 따라 표시한다.
bool Follows_ServerClock(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	const auto ownsServerCombat =
		[&](const KOUKU_SAYDON_COMPOSITION_DOCUMENT& source, const KOUKU_SAYDON_COMPOSITION_PATTERN& owner)
	{
		return std::any_of(
			owner.LogicOccurrences.begin(),
			owner.LogicOccurrences.end(),
			[&](const auto& box)
			{
				if (!box.bEnabled)
				{
					return false;
				}

				const auto* logic = Find_Logic(source, box.strLogicId);

				if (logic && Kouku_LogicHasPursuitPolicy(*logic))
				{
					return true;
				}

				const auto hasPush = [&](const auto& ids)
				{
					return std::any_of(
						ids.begin(),
						ids.end(),
						[&](const auto& id)
						{
							const auto* result = Find_Logic(source, id);

							return result && result->strOutcomeKind == "MAX_HP_PERCENT_DAMAGE" &&
								   result->Push.fPushRangeM > 0.0 && result->Push.iPushMs > 0u;
						});
				};

				return hasPush(box.OnSuccessLogicIds) || hasPush(box.OnFailLogicIds) || hasPush(box.OnTimeoutLogicIds);
			});
	};

	if (Has_CompletionChain(document, pattern) || Has_ServerMarioEntry(document, pattern) ||
		ownsServerCombat(document, pattern))
	{
		return true;
	}

	if (pattern.PatternOccurrences.empty())
	{
		return false;
	}

	KOUKU_SAYDON_COMPOSITION_DOCUMENT expanded;
	string status;

	// 판단 1. Find_Pattern도 expanded를 사용하므로 먼저 Try_ExpandPatternDocument의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CKoukuSaydonCompositionDocument::Try_ExpandPatternDocument(document, pattern.strPatternId, expanded, status))
	{
		return false;
	}

	const auto* row = Find_Pattern(expanded, pattern.strPatternId);

	return row && ownsServerCombat(expanded, *row);
}
NS_END

// Internal.h의 공유 선언을 여기 한 번 정의한다. 이름 있는 namespace는 다른 CPP의 같은 이름과 구분하며 문서나 Level을 소유하는 객체는 아니다.
NS_BEGIN(Client::KoukuWorkbenchDetail)

// 활성 Level의 카메라 저작 자료를 준비한 뒤 stable shot ID로 조회한다. 반환 포인터는 Level 소유 목록의 다음 변경 전까지만 차용한다.
// 호출 위치 · KoukuWorkbenchDetail::Camera_DefaultDuration
const CLevel_KoukuSaydonArena::KOUKU_CAMERA_SHOT* Find_AuthoringCamera(const string_view shotId)
{
	auto* level = CLevel_KoukuSaydonArena::Get_Active();
	string status;

	// 판단 1. level의 멤버 Get_CameraShots에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!level || !level->Ensure_CameraShotAuthoring(status))
	{
		return nullptr;
	}

	const auto& shots = level->Get_CameraShots();
	const auto found = std::find_if(
		shots.begin(),
		shots.end(),
		[&](const auto& shot)
		{
			return shot.strShotId == shotId;
		});

	return found != shots.end() ? &*found : nullptr;
}
// 카메라 리소스는 활성 Level의 저작 track 길이 또는 blend-in+hold(ms)를 우선 사용한다.
uint32_t Camera_DefaultDuration(const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& resource)
{
	if (resource.eKind == KOUKU_SAYDON_PRESENTATION_KIND::CAMERA)
	{
		// 판단 1. shot을 조회할 수 없거나 카메라가 아니면 리소스 자체의 길이를 반환한다.
		if (const auto* shot = Find_AuthoringCamera(resource.strAssetId))
		{
			return shot->hasCameraTrack ? shot->CameraTrack.iDurationMs : shot->iBlendInMs + shot->iDefaultHoldMs;
		}
	}

	return resource.iDurationMs;
}

// 월드 고정 Effect 배치가 참조할 보스 spawn을 정본 Gameplay.world.json에서 읽는다.
// Gate·placement·actor·archetype과 좌표 범위를 모두 확인한 뒤에만 outPosition을 교체해 실패 시 이전 배치를 보존한다.
bool_t Resolve_PresentationBossSpawnPosition(
	const string& areaId,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	array<double, 3u>& outPosition,
	string& outStatus)
{
	if (areaId.empty() || pattern.strTargetBossPlacementId.empty() || pattern.strActorProfileId.empty() ||
		CKoukuSaydonCompositionDocument::Resolve_DefaultPlacementId(pattern.strGateId, pattern.strActorProfileId) !=
			pattern.strTargetBossPlacementId ||
		CKoukuSaydonCompositionDocument::Resolve_ActorProfileForPlacement(pattern.strTargetBossPlacementId) !=
			pattern.strActorProfileId)
	{
		outStatus = "World Effect requires this Pattern's exact Gate and boss target; previous placement preserved.";
		return false;
	}

	CWorldGameplayDocument world;
	string error;

	if (!world.Load(
			CProjectDataRoot::Resolve(std::filesystem::path("Worlds") / areaId / "Gameplay.world.json"),
			areaId,
			error))
	{
		outStatus = "Cannot resolve World Effect boss spawn: " + error;
		return false;
	}

	const auto* placement = world.Find(pattern.strTargetBossPlacementId);

	// 판단 1. placement의 멤버 position에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!placement || placement->eKind != WORLD_PLACEMENT_KIND::BOSS ||
		placement->archetypeId !=
			CKoukuSaydonCompositionDocument::Resolve_BossArchetypeId(pattern.strTargetBossPlacementId) ||
		CKoukuSaydonCompositionDocument::Resolve_ActorProfileForPlacement(placement->placementId) !=
			pattern.strActorProfileId)
	{
		outStatus = "World Effect boss spawn is unavailable or has a different actor profile: " +
					pattern.strTargetBossPlacementId;
		return false;
	}

	const array<double, 3u> position = {placement->position.x, placement->position.y, placement->position.z};

	if (!std::all_of(
			position.begin(),
			position.end(),
			[](const double value)
			{
				return std::isfinite(value) && value >= -100000.0 && value <= 100000.0;
			}))
	{
		outStatus =
			"World Effect boss spawn is outside the supported map position range; previous placement preserved.";
		return false;
	}

	outPosition = position;
	outStatus.clear();

	return true;
}

bool_t Extend_PatternLifetimeForAuthoredLanes(KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, string& status)
{
	uint64_t stageDurationMs = 0u;

	for (const auto& stage : pattern.Stages)
	{
		stageDurationMs += stage.iDurationMs;
	}

	uint64_t lifetime = (std::max)(stageDurationMs, uint64_t(pattern.iDurationMs));
	const auto includeLane = [&](const auto& rows)
	{
		for (const auto& row : rows)
		{
			lifetime = (std::max)(lifetime, uint64_t(row.iStartMs) + row.iDurationMs);
		}
	};

	includeLane(pattern.LogicOccurrences);
	includeLane(pattern.SummonOccurrences);
	includeLane(pattern.WorldOccurrences);
	includeLane(pattern.PresentationOccurrences);
	includeLane(pattern.PatternOccurrences);
	includeLane(pattern.SceneProfileOccurrences);

	if (pattern.BossMotion)
	{
		lifetime = (std::max)(lifetime, uint64_t(pattern.BossMotion->iEndMs));
	}

	// 판단 1. Stage 누적 길이와 각 lane의 절대 ms 끝을 64비트로 비교한다. 상한을 넘으면 실패하고, 허용된
	// 길이는 Pattern lifetime에 반영한다.
	if (lifetime > MAX_EDITOR_TIME_MS)
	{
		status = "Stage edit would exceed the 600000 ms Pattern lifetime.";
		return false;
	}

	if (pattern.iDurationMs || lifetime > stageDurationMs)
	{
		pattern.iDurationMs = static_cast<uint32_t>(lifetime);
	}

	return true;
}

// 아래 Pattern/Stage/occurrence 조회는 입력 문서가 소유한 vector의 행을 잠시 차용한다.
// 없는 stable ID는 nullptr 또는 빈 MUTABLE_OCCURRENCE로 알리며, vector 변경이나 문서 교체를 넘어 포인터를 보관하지 않는다.
//COMPOSITION_DOCUMENT를 매개변수로 받아서, patternId와 함께 해당 pattern이 정본 패턴에 존재하는지의 유무를 판단한다.
KOUKU_SAYDON_COMPOSITION_PATTERN* Find_Pattern(KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const string_view patternId)
{
	const auto found = std::find_if(
		document.Patterns.begin(),
		document.Patterns.end(),
		[patternId](const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
		{
			return pattern.strPatternId == patternId;
		});

	return found == document.Patterns.end() ? nullptr : &*found;
}

// document.Patterns에서 strPatternId 값이 patternId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const KOUKU_SAYDON_COMPOSITION_PATTERN* Find_Pattern(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const string_view patternId)
{
	const auto found = std::find_if(
		document.Patterns.begin(),
		document.Patterns.end(),
		[patternId](const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
		{
			return pattern.strPatternId == patternId;
		});

	return found == document.Patterns.end() ? nullptr : &*found;
}

// pattern.Stages에서 strStageId 값이 stageId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
KOUKU_SAYDON_COMPOSITION_STAGE* Find_Stage(KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, const string_view stageId)
{
	const auto found = std::find_if(
		pattern.Stages.begin(),
		pattern.Stages.end(),
		[stageId](const KOUKU_SAYDON_COMPOSITION_STAGE& stage)
		{
			return stage.strStageId == stageId;
		});

	return found == pattern.Stages.end() ? nullptr : &*found;
}

// pattern.Stages에서 strStageId 값이 stageId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const KOUKU_SAYDON_COMPOSITION_STAGE* Find_Stage(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, const string_view stageId)
{
	const auto found = std::find_if(
		pattern.Stages.begin(),
		pattern.Stages.end(),
		[stageId](const KOUKU_SAYDON_COMPOSITION_STAGE& stage)
		{
			return stage.strStageId == stageId;
		});

	return found == pattern.Stages.end() ? nullptr : &*found;
}

MUTABLE_OCCURRENCE Find_Occurrence(KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, const string_view occurrenceId)
{
	// 판단 1. pattern.Stages의 항목이 조건을 만족하면 occurrence.strOccurrenceId == occurrenceId을 돌려준다. 끝까지 일치하지 않을
	// 때의 결과는 {}이다.
	for (KOUKU_SAYDON_COMPOSITION_STAGE& stage : pattern.Stages)
	{
		const auto found = std::find_if(
			stage.AnimationOccurrences.begin(),
			stage.AnimationOccurrences.end(),
			[occurrenceId](const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& occurrence)
			{
				return occurrence.strOccurrenceId == occurrenceId;
			});

		if (found != stage.AnimationOccurrences.end())
		{
			return {&stage, &*found};
		}
	}

	return {};
}

// stage.AnimationOccurrences에서 strOccurrenceId 값이 occurrenceId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
// 직접 호출 위치 · KoukuWorkbenchDetail::Prepare_TimelineSelectionMove(KoukuSaydonActionWorkbench_Helpers.cpp).
const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE* Find_Occurrence(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const string_view occurrenceId,
	const KOUKU_SAYDON_COMPOSITION_STAGE** const ppStage)
{
	// 판단 1. pattern.Stages의 항목이 조건을 만족하면 occurrence.strOccurrenceId == occurrenceId을 돌려준다. 끝까지 일치하지 않을
	// 때의 결과는 nullptr이다.
	for (const KOUKU_SAYDON_COMPOSITION_STAGE& stage : pattern.Stages)
	{
		const auto found = std::find_if(
			stage.AnimationOccurrences.begin(),
			stage.AnimationOccurrences.end(),
			[occurrenceId](const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& occurrence)
			{
				return occurrence.strOccurrenceId == occurrenceId;
			});

		if (found != stage.AnimationOccurrences.end())
		{
			if (nullptr != ppStage)
			{
				*ppStage = &stage;
			}

			return &*found;
		}
	}

	return nullptr;
}

// 호출 위치 · KoukuWorkbenchDetail::Has_TimelineOccurrence
// pattern.PatternOccurrences에서 strOccurrenceId 값이 id와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const KOUKU_SAYDON_COMPOSITION_PATTERN_OCCURRENCE* Find_PatternBox(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, const string_view id)
{
	const auto found = std::find_if(
		pattern.PatternOccurrences.begin(),
		pattern.PatternOccurrences.end(),
		[&](const auto& row)
		{
			return row.strOccurrenceId == id;
		});

	return found == pattern.PatternOccurrences.end() ? nullptr : &*found;
}

// Pattern을 자신의 timeline으로 지정한 Folder를 찾는다. PatternOccurrences의 부모 그래프 탐색과는
// 다른 조회이며 반환값은 문서 Folder vector의 차용 포인터다.
// 직접 호출 · CKoukuSaydonActionWorkbench::Render_Details(KoukuSaydonActionWorkbench.cpp)
const KOUKU_SAYDON_COMPOSITION_FOLDER* Find_TimelineParent(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const string_view patternId)
{
	const auto found = std::find_if(
		document.Folders.begin(),
		document.Folders.end(),
		[&](const auto& row)
		{
			return !row.strTimelinePatternId.empty() && row.strTimelinePatternId == patternId;
		});

	return found == document.Folders.end() ? nullptr : &*found;
}

// 여러 lane의 stable occurrence ID를 같은 선택 공간에서 확인한다. Stage ID는 별도 Find_Stage로
// 확인하므로 Stage와 box를 혼동하지 않고, 존재 여부만 돌려 문서 상태를 바꾸지 않는다.
bool Has_TimelineOccurrence(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, const string_view id)
{
	return Find_PatternBox(pattern, id) || Find_Occurrence(pattern, id) ||
		   Has_TimelineBox(pattern.LogicOccurrences, id) || Has_TimelineBox(pattern.SummonOccurrences, id) ||
		   Has_TimelineBox(pattern.WorldOccurrences, id) || Has_TimelineBox(pattern.SceneProfileOccurrences, id) ||
		   Has_TimelineBox(pattern.PresentationOccurrences, id);
}

// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_HierarchyDetails (actorProfileId에 pattern->strActorProfileId 전달)
// 합성 편집기에서 사용하는 배우 종류를 화면에 표시할 이름으로 바꾼다.
const char_t* Actor_Label(const string_view actorProfileId, const string_view gateId)
{
	if ("MN_RPCZ_00" == actorProfileId)
	{
		return "Kouku";
	}

	// 판단 1. 같은 MN_RPCT_05 모델도 3관문에서는 쿠크세이튼, 그 밖에서는 세이튼으로 표시한다. 등록되지 않은
	// 모델은 기존 배우 이름에 억지로 대응하지 않는다.
	if ("MN_RPCT_05" == actorProfileId)
	{
		return gateId == "GATE3" ? "KoukuSaydon" : "Saydon";
	}

	if ("MN_RPCT_06" == actorProfileId)
	{
		return "Large Saydon";
	}

	return "Unknown model";
}

// 리소스 검색의 바이트 단위 부분 문자열 비교다. tolower에는 unsigned char를 넘겨 signed char의
// 잘못된 입력을 피한다. Unicode 정규화나 다국어 대소문자 변환을 수행하는 검색은 아니다.
bool_t ContainsInsensitive(const string_view text, const string_view query)
{
	// 판단 1. query에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (query.empty())
	{
		return true;
	}

	if (query.size() > text.size())
	{
		return false;
	}

	for (size_t offset = 0u; offset + query.size() <= text.size(); ++offset)
	{
		size_t index = 0u;

		for (; index < query.size(); ++index)
		{
			const unsigned char left = static_cast<unsigned char>(text[offset + index]);
			const unsigned char right = static_cast<unsigned char>(query[index]);

			if (std::tolower(left) != std::tolower(right))
			{
				break;
			}
		}

		if (index == query.size())
		{
			return true;
		}
	}

	return false;
}

// 문서의 현재 순서대로 정상 PRODUCT Pattern ID만 Play All 목록에 다시 모은다.
// DRAFT 또는 읽기 실패 행은 제외하므로 Mark_Draft가 배포 상태를 바꾼 뒤 이 목록도 갱신한다.
void Rebuild_PlayAllPatternIds(KOUKU_SAYDON_COMPOSITION_DOCUMENT& document)
{
	document.PlayAllPatternIds.clear();

	// 판단 1. document.PlayAllPatternIds에 넣을 값은 document.Patterns의 각 항목에서 가져온다.
	for (const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern : document.Patterns)
	{
		if (pattern.strLoadError.empty() && "PRODUCT" == pattern.strAuthoringStatus)
		{
			document.PlayAllPatternIds.push_back(pattern.strPatternId);
		}
	}
}

// 수정 Pattern을 포함하는 부모를 반복 탐색하여 DRAFT 표시를 전파한다. 방문 집합으로 이미 포함한 ID의 재추가를 막는다.
void Mark_Draft(KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	pattern.strAuthoringStatus = "DRAFT";

	unordered_set<string> changed{pattern.strPatternId};

	bool added = true;

	// 판단 1. 자식 패턴을 고치면 그 자식을 포함한 부모도 다시 게시해야 한다. 새 부모가 더 나오지 않을 때까지 ID
	// 집합을 확장해 순환 참조로 같은 패턴이 반복되지 않게 한다.
	while (added)
	{
		added = false;

		for (auto& parent : document.Patterns)
		{
			if (parent.strLoadError.empty() && !changed.contains(parent.strPatternId) &&
				std::any_of(
					parent.PatternOccurrences.begin(),
					parent.PatternOccurrences.end(),
					[&](const auto& box)
					{
						return changed.contains(box.strPatternId);
					}))
			{
				parent.strAuthoringStatus = "DRAFT";
				changed.insert(parent.strPatternId);
				added = true;
			}
		}
	}

	//매개변수로 받은 document의 bundles를 순회하면서, bundle의 authoringStatus를 Draft 편집본으로 상태를 교체해준다.
	for (auto& bundle : document.Bundles)
	{
		if (std::any_of(
				bundle.Members.begin(),
				bundle.Members.end(),
				[&](const auto& member)
				{
					return changed.contains(member.strPatternId);
				}))
		{
			bundle.strAuthoringStatus = "DRAFT";
		}
	}

	//문서에 존재하는 모든 패턴의 Id들을 rebuild한다.
	Rebuild_PlayAllPatternIds(document);
}

uint32_t Pattern_DurationMs(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	// 판단 1. 명시 lifetime이 있으면 그것을 사용하고 없으면 Stage 길이를 누적한다. 반환값은 ms이며 표시
	// 가능한 uint32 범위로 제한한다. 저작 상한 검사는
	// Extend_PatternLifetimeForAuthoredLanes가 별도로 맡는다.
	if (pattern.iDurationMs)
	{
		return pattern.iDurationMs;
	}

	uint64_t duration = 0u;

	for (const KOUKU_SAYDON_COMPOSITION_STAGE& stage : pattern.Stages)
	{
		duration += stage.iDurationMs;
	}

	return static_cast<uint32_t>((std::min)(duration, static_cast<uint64_t>((numeric_limits<uint32_t>::max)())));
}

// 이하 정의·lane 조회 함수들은 ID의 종류에 맞는 vector만 검색한다. 정의 ID와 occurrence ID는
// 서로 대체할 수 없으며 반환 포인터는 해당 문서/Pattern 소유 행의 현재 수명 안에서만 사용한다.
// 호출 위치 · KoukuWorkbenchDetail::Is_BingoBoardControl
const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION* Find_Logic(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const string_view logicId)
{
	const auto found = std::find_if(
		document.Logics.begin(),
		document.Logics.end(),
		[logicId](const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& logic)
		{
			return logic.strLogicId == logicId;
		});

	return found == document.Logics.end() ? nullptr : &*found;
}

// 직접 호출 · CKoukuSaydonActionWorkbench::Synchronize_EditorFields(KoukuSaydonActionWorkbench.cpp)
// document.PatternFlows에서 찾은 항목 주소를 빌려준다. 검색이 컨테이너 끝에 도달했으면 nullptr를 반환한다.
const KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW* Find_BingoFlow(const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document)
{
	const auto found = std::find_if(
		document.PatternFlows.begin(),
		document.PatternFlows.end(),
		[](const auto& flow)
		{
			return flow.strGateId == "BINGO";
		});

	return found == document.PatternFlows.end() ? nullptr : &*found;
}

// BINGO의 DURATION/BINGO_BOARD Logic 행이 정확히 하나인 전용 제어 Pattern인지 판정한다.
// 해당 행은 enabled 여부와 무관하게 세고, 다른 활성 Logic이나 다른 lane·보스 이동/복귀 설정이 있으면 제외한다.
bool Is_BingoBoardControl(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	if (pattern.strGateId != "BINGO" || pattern.bEnterCombatOnFinish || pattern.bResetBossToSpawn ||
		pattern.ResetBossYawDegrees || pattern.BossMotion || !pattern.PatternOccurrences.empty())
	{
		return false;
	}

	for (const auto& stage : pattern.Stages)
	{
		if (!stage.AnimationOccurrences.empty())
		{
			return false;
		}
	}

	if (!pattern.SummonOccurrences.empty() || !pattern.WorldOccurrences.empty() ||
		!pattern.SceneProfileOccurrences.empty() || !pattern.PresentationOccurrences.empty())
	{
		return false;
	}

	size_t count = 0;

	// 판단 1. 순회 중 조건을 만족한 항목은 false로 반환한다. 항목을 찾지 못했을 때 호출자가 받는 값은 count == 1이다.
	for (const auto& box : pattern.LogicOccurrences)
	{
		const auto* logic = Find_Logic(document, box.strLogicId);

		if (logic && logic->strLogicType == "DURATION" && logic->strJudgementKind == "BINGO_BOARD")
		{
			++count;
		}
		else if (box.bEnabled)
		{
			return false;
		}
	}

	return count == 1;
}

// pattern.LogicOccurrences에서 strOccurrenceId 값이 occurrenceId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE* Find_LogicBox(
	KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, const string_view occurrenceId)
{
	const auto found = std::find_if(
		pattern.LogicOccurrences.begin(),
		pattern.LogicOccurrences.end(),
		[occurrenceId](const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE& box)
		{
			return box.strOccurrenceId == occurrenceId;
		});

	return found == pattern.LogicOccurrences.end() ? nullptr : &*found;
}

// pattern.LogicOccurrences에서 strOccurrenceId 값이 occurrenceId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE* Find_LogicBox(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, const string_view occurrenceId)
{
	const auto found = std::find_if(
		pattern.LogicOccurrences.begin(),
		pattern.LogicOccurrences.end(),
		[occurrenceId](const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE& box)
		{
			return box.strOccurrenceId == occurrenceId;
		});

	return found == pattern.LogicOccurrences.end() ? nullptr : &*found;
}

// 직접 호출 · CKoukuSaydonActionWorkbench::Normalize_Selection(KoukuSaydonActionWorkbench.cpp)
// document.Summons에서 strSummonId 값이 summonId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION* Find_Summon(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const string_view summonId)
{
	const auto found = std::find_if(
		document.Summons.begin(),
		document.Summons.end(),
		[summonId](const KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION& summon)
		{
			return summon.strSummonId == summonId;
		});

	return found == document.Summons.end() ? nullptr : &*found;
}

// pattern.SummonOccurrences에서 strOccurrenceId 값이 occurrenceId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
KOUKU_SAYDON_COMPOSITION_SUMMON_OCCURRENCE* Find_SummonBox(
	KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, const string_view occurrenceId)
{
	const auto found = std::find_if(
		pattern.SummonOccurrences.begin(),
		pattern.SummonOccurrences.end(),
		[occurrenceId](const KOUKU_SAYDON_COMPOSITION_SUMMON_OCCURRENCE& box)
		{
			return box.strOccurrenceId == occurrenceId;
		});

	return found == pattern.SummonOccurrences.end() ? nullptr : &*found;
}

// pattern.SummonOccurrences에서 strOccurrenceId 값이 occurrenceId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const KOUKU_SAYDON_COMPOSITION_SUMMON_OCCURRENCE* Find_SummonBox(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, const string_view occurrenceId)
{
	const auto found = std::find_if(
		pattern.SummonOccurrences.begin(),
		pattern.SummonOccurrences.end(),
		[occurrenceId](const KOUKU_SAYDON_COMPOSITION_SUMMON_OCCURRENCE& box)
		{
			return box.strOccurrenceId == occurrenceId;
		});

	return found == pattern.SummonOccurrences.end() ? nullptr : &*found;
}

// 직접 호출 · CKoukuSaydonActionWorkbench::Normalize_Selection(KoukuSaydonActionWorkbench.cpp)
// document.Worlds에서 strWorldId 값이 worldId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION* Find_World(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const string_view worldId)
{
	const auto found = std::find_if(
		document.Worlds.begin(),
		document.Worlds.end(),
		[worldId](const KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION& world)
		{
			return world.strWorldId == worldId;
		});

	return found == document.Worlds.end() ? nullptr : &*found;
}

// pattern.WorldOccurrences에서 strOccurrenceId 값이 occurrenceId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE* Find_WorldBox(
	KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, const string_view occurrenceId)
{
	const auto found = std::find_if(
		pattern.WorldOccurrences.begin(),
		pattern.WorldOccurrences.end(),
		[occurrenceId](const KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE& box)
		{
			return box.strOccurrenceId == occurrenceId;
		});

	return found == pattern.WorldOccurrences.end() ? nullptr : &*found;
}

// pattern.WorldOccurrences에서 strOccurrenceId 값이 occurrenceId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE* Find_WorldBox(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, const string_view occurrenceId)
{
	const auto found = std::find_if(
		pattern.WorldOccurrences.begin(),
		pattern.WorldOccurrences.end(),
		[occurrenceId](const KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE& box)
		{
			return box.strOccurrenceId == occurrenceId;
		});

	return found == pattern.WorldOccurrences.end() ? nullptr : &*found;
}

// 직접 호출 · CKoukuSaydonActionWorkbench::Normalize_Selection(KoukuSaydonActionWorkbench.cpp)
// document.SceneProfiles에서 strSceneProfileId 값이 sceneProfileId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_DEFINITION* Find_SceneProfile(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const string_view sceneProfileId)
{
	const auto found = std::find_if(
		document.SceneProfiles.begin(),
		document.SceneProfiles.end(),
		[sceneProfileId](const KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_DEFINITION& profile)
		{
			return profile.strSceneProfileId == sceneProfileId;
		});

	return found == document.SceneProfiles.end() ? nullptr : &*found;
}

// pattern.SceneProfileOccurrences에서 strOccurrenceId 값이 occurrenceId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_OCCURRENCE* Find_SceneProfileBox(
	KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, const string_view occurrenceId)
{
	const auto found = std::find_if(
		pattern.SceneProfileOccurrences.begin(),
		pattern.SceneProfileOccurrences.end(),
		[occurrenceId](const KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_OCCURRENCE& box)
		{
			return box.strOccurrenceId == occurrenceId;
		});

	return found == pattern.SceneProfileOccurrences.end() ? nullptr : &*found;
}

// pattern.SceneProfileOccurrences에서 strOccurrenceId 값이 occurrenceId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_OCCURRENCE* Find_SceneProfileBox(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, const string_view occurrenceId)
{
	const auto found = std::find_if(
		pattern.SceneProfileOccurrences.begin(),
		pattern.SceneProfileOccurrences.end(),
		[occurrenceId](const KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_OCCURRENCE& box)
		{
			return box.strOccurrenceId == occurrenceId;
		});

	return found == pattern.SceneProfileOccurrences.end() ? nullptr : &*found;
}

// 직접 호출 · CKoukuSaydonActionWorkbench::Queue_PresentationPreview(KoukuSaydonActionWorkbench_Presentation.cpp)
// kind의 KOUKU_SAYDON_PRESENTATION_KIND::EFFECT 분기는 "Effect"로 대응한다. 별도 분기가 없는 값은 "Unavailable"를 반환한다.
const char* Presentation_Label(const KOUKU_SAYDON_PRESENTATION_KIND kind)
{
	// 판단 1. kind의 각 값에 대응하는 문자열을 여기서 선택한다. KOUKU_SAYDON_PRESENTATION_KIND::EFFECT에는 "Effect"이 대응한다.
	switch (kind)
	{
	case KOUKU_SAYDON_PRESENTATION_KIND::EFFECT:
		return "Effect";
	case KOUKU_SAYDON_PRESENTATION_KIND::SOUND:
		return "Sound";
	case KOUKU_SAYDON_PRESENTATION_KIND::SUBTITLE:
		return "Subtitle";
	case KOUKU_SAYDON_PRESENTATION_KIND::CAMERA:
		return "Camera";
	case KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER:
		return "Collider";
	case KOUKU_SAYDON_PRESENTATION_KIND::LIGHT:
		return "Light";
	case KOUKU_SAYDON_PRESENTATION_KIND::WORLD:
		return "World";
	case KOUKU_SAYDON_PRESENTATION_KIND::SCENE_PROFILE:
		return "Scene Profile";
	default:
		return "Unavailable";
	}
}

// 호출 위치 · KoukuWorkbenchDetail::Prepare_PresentationTimelineMove
// document.PresentationResources에서 strResourceId 값이 id와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE* Find_PresentationResource(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const string_view id)
{
	const auto found = std::find_if(
		document.PresentationResources.begin(),
		document.PresentationResources.end(),
		[id](const auto& row)
		{
			return row.strResourceId == id;
		});

	return found == document.PresentationResources.end() ? nullptr : &*found;
}

// 호출 위치 · KoukuWorkbenchDetail::Prepare_PresentationTimelineMove
// pattern.PresentationOccurrences에서 strOccurrenceId 값이 id와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE* Find_PresentationBox(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, const string_view id)
{
	const auto found = std::find_if(
		pattern.PresentationOccurrences.begin(),
		pattern.PresentationOccurrences.end(),
		[id](const auto& row)
		{
			return row.strOccurrenceId == id;
		});

	return found == pattern.PresentationOccurrences.end() ? nullptr : &*found;
}

// 직접 호출 · CKoukuSaydonActionWorkbench::Render_LogicOutcomeSlots(KoukuSaydonActionWorkbench_Logic.cpp)
// 결과 슬롯을 성공·실패·시간 초과 UI 이름 중 하나로 바꾼다.
const char_t* Outcome_SlotLabel(const KOUKU_SAYDON_OUTCOME_SLOT slot)
{
	return KOUKU_SAYDON_OUTCOME_SLOT::SUCCESS == slot ? "Success"
													  : (KOUKU_SAYDON_OUTCOME_SLOT::FAIL == slot ? "Fail" : "Timeout");
}

// ImGui 고정 입력 버퍼에 들어갈지 먼저 확인한 뒤 문자열과 종료 문자를 복사한다.
// 용량 부족이나 null 출력 버퍼는 false로 알리고 기존 버퍼 내용은 건드리지 않는다.
bool_t Copy_Text(char_t* const destination, const size_t capacity, const string_view source)
{
	if (nullptr == destination || 0u == capacity || source.size() >= capacity)
	{
		return false;
	}

	memcpy(destination, source.data(), source.size());
	destination[source.size()] = '\0';

	return true;
}

// 선택한 presentation이 그룹에 속하면 같은 selection group의 행 ID도 함께 넣는다.
// 기하나 문서를 변경하지 않고 ID 집합만 확장하므로 Copy/Move/선택 UI가 같은 묶음 경계를 사용할 수 있다.
void Expand_PresentationSelection(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, vector<string>& ids)
{
	unordered_set<string> selected(ids.begin(), ids.end()), groups;

	for (const auto& box : pattern.PresentationOccurrences)
	{
		if (selected.contains(box.strOccurrenceId) && !box.strSelectionGroupId.empty())
		{
			groups.insert(box.strSelectionGroupId);
		}
	}

	// 판단 1. ids에 넣을 값은 pattern.PresentationOccurrences의 각 항목에서 가져온다.
	for (const auto& box : pattern.PresentationOccurrences)
	{
		if (groups.contains(box.strSelectionGroupId) && selected.insert(box.strOccurrenceId).second)
		{
			ids.push_back(box.strOccurrenceId);
		}
	}
}

// Effect/Sound/Collider의 혼합 선택도 같은 시간축을 사용한다. 모든 선택 그룹과 연결 Logic의
// 범위를 먼저 검사하고 공통 delta만 반환하여 실패한 멤버 앞쪽만 이동하는 부분 반영을 막는다.
bool Prepare_PresentationTimelineMove(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const vector<string>& selectedIds,
	const int64_t requestedDeltaMs,
	PRESENTATION_TIMELINE_MOVE& outMove,
	string& outStatus)
{
	const auto reject = [&](const char* reason)
	{
		outStatus = reason;
		return false;
	};

	if (!pattern.strLoadError.empty() || selectedIds.empty())
	{
		return reject("Select Effects, Sounds or at least two Colliders before moving their timeline.");
	}

	const unordered_set<string> selected(selectedIds.begin(), selectedIds.end());

	if (selected.size() != selectedIds.size())
	{
		return reject("Selection contains duplicate IDs; previous timing preserved.");
	}

	PRESENTATION_TIMELINE_MOVE staged;
	unordered_set<string> linkedIds, groups;
	int64_t earliest = Pattern_DurationMs(pattern), latest = 0;

	// 판단 1. staged.occurrenceIds에 넣을 값은 selectedIds의 각 항목에서 가져온다.
	for (const auto& id : selectedIds)
	{
		const auto* box = Find_PresentationBox(pattern, id);
		const auto* resource = box ? Find_PresentationResource(document, box->strResourceId) : nullptr;

		if (!box || !resource ||
			(resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER &&
			 resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT &&
			 resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::SOUND))
		{
			return reject("Select only Effect, Sound and Collider boxes; previous timing preserved.");
		}

		// 판단 1-1. Shift로 고른 임시 선택도 이동 단위다. 저장 그룹은 아래에서 완전성만
		// 확인하고 각 Collider가 가진 anchor와 서로 다른 시작 시각은 그대로 둔다.
		if (resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER && selectedIds.size() < 2u)
		{
			return reject("Select at least two Collider boxes before moving their timeline.");
		}

		if (!box->strSelectionGroupId.empty())
		{
			groups.insert(box->strSelectionGroupId);
		}

		const auto end = int64_t(box->iStartMs) + box->iDurationMs;

		if (!box->iDurationMs || end > Pattern_DurationMs(pattern))
		{
			return reject("A selected window is outside the Pattern lifetime; previous timing preserved.");
		}

		earliest = (std::min)(earliest, int64_t(box->iStartMs));
		latest = (std::max)(latest, end);
		staged.occurrenceIds.push_back(id);

		if (resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER && !box->Anchor.strLogicOccurrenceId.empty())
		{
			const auto* logic = Find_LogicBox(pattern, box->Anchor.strLogicOccurrenceId);

			if (!logic || logic->iStartMs != box->iStartMs || logic->iDurationMs != box->iDurationMs)
			{
				return reject(
					"A linked Logic window is unavailable or has different timing; previous timing preserved.");
			}

			if (linkedIds.insert(logic->strOccurrenceId).second)
			{
				staged.logicIds.push_back(logic->strOccurrenceId);
			}
		}
	}

	for (const auto& box : pattern.PresentationOccurrences)
	{
		if (groups.contains(box.strSelectionGroupId) && !selected.contains(box.strOccurrenceId))
		{
			return reject("Group membership changed; select the whole group again before dragging.");
		}

		if (linkedIds.contains(box.Anchor.strLogicOccurrenceId) && !selected.contains(box.strOccurrenceId))
		{
			return reject(
				"This selection's Logic window is shared with a Collider outside the selection. Select those boxes together or unlink that shared window before moving.");
		}
	}

	staged.deltaMs = std::clamp(requestedDeltaMs, -earliest, int64_t(Pattern_DurationMs(pattern)) - latest);
	outMove = std::move(staged);
	outStatus.clear();

	return true;
}

// 기존 기하/기믹 그룹과 종류 독립 Timeline 그룹의 선택을 닫힌 합집합으로 확장한다.
// 두 그룹이 일부 멤버를 공유해도 반복은 ID가 늘어날 때만 수행하며 저장값은 바꾸지 않는다.
void Expand_TimelineSelection(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, vector<string>& ids)
{
	for (size_t previousSize = SIZE_MAX; previousSize != ids.size();)
	{
		previousSize = ids.size();
		Expand_PresentationSelection(pattern, ids);
		unordered_set<string> selected(ids.begin(), ids.end());

		// 판단 1. ids에 넣을 값은 pattern.TimelineSelectionGroups의 각 항목에서 가져온다.
		for (const auto& group : pattern.TimelineSelectionGroups)
		{
			if (std::any_of(
					group.OccurrenceIds.begin(),
					group.OccurrenceIds.end(),
					[&](const auto& id)
					{
						return selected.contains(id);
					}))
			{
				// 판단 1-1. ids에 넣을 값은 group.OccurrenceIds의 각 항목에서 가져온다.
				for (const auto& id : group.OccurrenceIds)
				{
					if (selected.insert(id).second)
					{
						ids.push_back(id);
					}
				}
			}
		}
	}
}

// Timeline의 직접 저작 행만 선택한다. Stage는 순차 컨테이너이고 World clip/펼친 자식은
// 다른 문서의 표시 proxy이므로 Ctrl+A가 그 소유 문서를 바꾸는 선택을 만들지 않는다.
vector<string> Collect_TimelineOccurrenceIds(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	vector<string> ids;
	const auto append = [&](const auto& rows)
	{
		// 판단 1. ids에 넣을 값은 rows의 각 항목에서 가져온다.
		for (const auto& row : rows)
		{
			ids.push_back(row.strOccurrenceId);
		}
	};

	for (const auto& stage : pattern.Stages)
	{
		append(stage.AnimationOccurrences);
	}

	append(pattern.LogicOccurrences);
	append(pattern.SummonOccurrences);
	append(pattern.WorldOccurrences);
	append(pattern.SceneProfileOccurrences);
	append(pattern.PresentationOccurrences);
	append(pattern.PatternOccurrences);

	return ids;
}

// 모든 lane의 stable ID를 먼저 해석하고 각 저장 시계의 허용 delta 교집합을 계산한다.
// Animation은 Stage local offset, 나머지는 Pattern ms다. Stage 선택은 포함 Animation을
// 한 번만 확장하며 Stage 순서/길이를 바꾸지 않는다. 실패하면 outMove와 원본을 보존한다.
// 직접 호출 · CKoukuSaydonActionWorkbench::Commit_CompositionDrag(KoukuSaydonActionWorkbench_Timeline.cpp)
bool Prepare_TimelineSelectionMove(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const vector<string>& stageIds,
	const vector<string>& selectedIds,
	const int64_t requestedDeltaMs,
	TIMELINE_SELECTION_MOVE& outMove,
	string& outStatus)
{
	//지역 변수로 매개변수로 실패 이유를 받는 char*를 설정해서, 함수의 string& outStatus에 넣어서 보내준다.
	const auto reject = [&](const char* reason)
	{
		//함수의 매개변수에 char 주소를 넣어줘서, 호출자에게 해당 내용을 알려준다.
		outStatus = reason;
		//함수 종료
		return false;
	};

	unordered_set<string> stages(stageIds.begin(), stageIds.end());
	unordered_set<string> selected(selectedIds.begin(), selectedIds.end());

	// 판단 1. 이 조건문이 의미하는 바가 정확하게 뭘까? 패턴의 strLoadError가 존재하거나(비어있지 않거나, stages, selectedIds의 size가
	//stageIds, selecedIds의 사이즈와 다를 경우) 이해는 되는데 정확히 어떤 상황인지를 모르겠다.
	if (!pattern.strLoadError.empty() || stages.size() != stageIds.size() || selected.size() != selectedIds.size())
	{
		return reject("The selection has invalid or duplicate IDs; previous timing preserved.");
	}

	//이게 지금 시퀀서 타임라인에 존재하는 staged된 박스를 의미하는 거 맞지?
	//아래의 지역변수 staged가 의미하는 게 그래서 정확히 뭘까? 이 함수에서 구체적으로 왜 필요할까?
	TIMELINE_SELECTION_MOVE staged;
	//호출자의 매개변수로 받은 selectedIds를 바로 위에 지역변수로 선언한 staged의 occurenceIds에 대입한다.
	staged.occurrenceIds = selectedIds;

	//매개변수로 받은 string id를 selectd에 삽입을 한다.
	const auto include = [&](const string& id)
	{
		if (selected.insert(id).second)
		{
			staged.occurrenceIds.push_back(id);
		}
	};

	for (const auto& id : stageIds)
	{
		//호출자가 넘긴 패턴의 string 이름과 stageIds의 id를 넘겨 받아서,
		const auto* stage = Find_Stage(pattern, id);

		// 판단 2. stage의 멤버 AnimationOccurrences에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!stage)
		{
			return reject("A selected Stage is unavailable; previous timing preserved.");
		}

		//
		for (const auto& row : stage->AnimationOccurrences)
		{
			include(row.strOccurrenceId);
		}
	}

	// 판단 3. 명시 선택 Logic의 Collider와 World 소유 companion은 단일 행 편집과 같은 동반 범위다.
	// Collider 때문에 자동 추가하는 Logic은 아래에서 별도로 검사하여 외부 공유를 몰래 옮기지 않는다.
	for (size_t previousSize = SIZE_MAX; previousSize != staged.occurrenceIds.size();)
	{
		previousSize = staged.occurrenceIds.size();
		Expand_TimelineSelection(pattern, staged.occurrenceIds);
		selected.insert(staged.occurrenceIds.begin(), staged.occurrenceIds.end());

		for (const auto& row : pattern.PresentationOccurrences)
		{
			if ((!row.Anchor.strWorldOccurrenceId.empty() && selected.contains(row.Anchor.strWorldOccurrenceId)) ||
				(!row.Anchor.strLogicOccurrenceId.empty() && selected.contains(row.Anchor.strLogicOccurrenceId)))
			{
				include(row.strOccurrenceId);
			}
		}
	}

	unordered_set<string> linkedLogic;

	for (const auto& id : staged.occurrenceIds)
	{
		const auto* row = Find_PresentationBox(pattern, id);
		const auto* resource = row ? Find_PresentationResource(document, row->strResourceId) : nullptr;

		if (!row)
		{
			continue;
		}

		if (!resource)
		{
			return reject("A selected Presentation resource is unavailable; previous timing preserved.");
		}

		if (resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER && !row->Anchor.strLogicOccurrenceId.empty())
		{
			const auto* logic = Find_LogicBox(pattern, row->Anchor.strLogicOccurrenceId);

			if (!logic || logic->iStartMs != row->iStartMs || logic->iDurationMs != row->iDurationMs)
			{
				return reject(
					"A linked Logic window is unavailable or has different timing; previous timing preserved.");
			}

			linkedLogic.insert(logic->strOccurrenceId);
		}
	}

	for (const auto& row : pattern.PresentationOccurrences)
	{
		if (linkedLogic.contains(row.Anchor.strLogicOccurrenceId) && !selected.contains(row.strOccurrenceId))
		{
			return reject(
				"A linked Logic window is shared outside the selection. Select its Colliders together before moving.");
		}
	}

	for (const auto& id : linkedLogic)
	{
		include(id);
	}

	// Collider 때문에 추가된 Logic이 별도 저장 그룹에 속하면 그 그룹 일부만 옮기지 않는다.
	// 명시 선택/기존 그룹에서 시작한 경우에는 위 closure가 이미 모든 멤버를 포함한다.
	auto completeGroups = staged.occurrenceIds;

	Expand_TimelineSelection(pattern, completeGroups);

	if (completeGroups.size() != staged.occurrenceIds.size())
	{
		return reject("A linked Logic belongs to another timeline group. Select that whole group before moving.");
	}

	if (staged.occurrenceIds.empty())
	{
		return reject("Select timeline boxes before moving.");
	}

	int64_t minimum = -int64_t(MAX_EDITOR_TIME_MS), maximum = MAX_EDITOR_TIME_MS;
	const auto constrain =
		[&](const uint32_t start, const uint32_t length, const uint32_t limit, const bool startOnly = false)
	{
		const auto end = int64_t(start) + (startOnly ? 0 : length);

		if (!length || end > limit)
		{
			return false;
		}

		minimum = (std::max)(minimum, -int64_t(start));
		maximum = (std::min)(maximum, int64_t(limit) - end);
		return true;
	};
	const auto lifetime = Pattern_DurationMs(pattern);

	// 판단 4. staged.occurrenceIds에서 id에 대응하는 항목을 찾기 위해 id를 하나씩 대조한다.
	for (const auto& id : staged.occurrenceIds)
	{
		const KOUKU_SAYDON_COMPOSITION_STAGE* stage = nullptr;

		if (const auto* row = Find_Occurrence(pattern, id, &stage))
		{
			if (!constrain(row->iStartOffsetMs, row->iPlayMs, stage->iDurationMs))
			{
				return reject("An Animation is outside its Stage; previous timing preserved.");
			}

			continue;
		}

		bool found = false, valid = true;
		const auto visit = [&](const auto& rows, const bool startOnly = false)
		{
			for (const auto& row : rows)
			{
				if (row.strOccurrenceId == id)
				{
					found = true;
					valid = constrain(row.iStartMs, row.iDurationMs, lifetime, startOnly);
				}
			}
		};

		visit(pattern.LogicOccurrences);
		visit(pattern.SummonOccurrences);
		visit(pattern.WorldOccurrences, true);
		visit(pattern.SceneProfileOccurrences);
		visit(pattern.PresentationOccurrences);
		visit(pattern.PatternOccurrences);

		if (!found || !valid)
		{
			return reject("A selected box is missing or outside its lane lifetime; previous timing preserved.");
		}
	}

	staged.deltaMs = std::clamp(requestedDeltaMs, minimum, maximum);
	outMove = std::move(staged);
	outStatus.clear();

	return true;
}

// 준비 함수가 해석한 ID만 편집 후보에 적용한다. 호출자는 candidate 전체를 검증한 뒤
// 한 번 commit하므로 owner/Pattern 확장 검증 실패가 원본의 일부 시간만 바꾸지 않는다.
void Apply_TimelineSelectionMove(KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, const TIMELINE_SELECTION_MOVE& move)
{
	// 판단 1. 다중 선택을 옮길 때 각 발생의 시작에 같은 부호 있는 ms 차이를 더해 서로의 간격을 보존한다. 후보
	// 패턴에 남아 있는 발생만 이동한다.
	for (const auto& id : move.occurrenceIds)
	{
		if (auto* start = Find_TimelineStart(pattern, id))
		{
			*start = static_cast<uint32_t>(int64_t(*start) + move.deltaMs);
		}
	}
}

// Collider를 같은 기하 편집 그룹으로 다룰 수 있는지 anchor·bone·world·부착 Effect 기준을 대조한다.
// owner를 따라가지 않는 경우에는 시작 시각도 같아야 같은 고정 frame으로 취급한다.
bool Same_ColliderGroupFrame(
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& a,
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& b)
{
	return a.Anchor.strAnchorKind == b.Anchor.strAnchorKind && a.Anchor.bFollowBoss == b.Anchor.bFollowBoss &&
		   a.Anchor.strBone == b.Anchor.strBone && a.Anchor.strBoneTarget == b.Anchor.strBoneTarget &&
		   a.Anchor.strBoneRotation == b.Anchor.strBoneRotation && a.Anchor.strWorldId == b.Anchor.strWorldId &&
		   a.Anchor.strWorldOccurrenceId == b.Anchor.strWorldOccurrenceId &&
		   a.Anchor.iWorldEmissionIndex == b.Anchor.iWorldEmissionIndex &&
		   a.Anchor.strWorldEffectTrackId == b.Anchor.strWorldEffectTrackId &&
		   a.Anchor.strAnchorPresentationOccurrenceId == b.Anchor.strAnchorPresentationOccurrenceId &&
		   (a.Anchor.bFollowBoss || a.iStartMs == b.iStartMs);
}
// 편집 값의 위치·회전·scale 및 선형 이동 끝이 유한한 허용 범위 안인지 검사한다.
// 입력은 값 배열이며 검사만 수행한다. anchor 정책의 의미 검증은 Valid_PresentationPlacement가 이어서 담당한다.
bool Valid_PresentationGeometry(const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& value)
{
	const auto finite = [](const auto& values, const double minimum, const double maximum)
	{
		return std::all_of(
			values.begin(),
			values.end(),
			[=](const double v)
			{
				return std::isfinite(v) && v >= minimum && v <= maximum;
			});
	};

	return finite(value.Transform.PositionOffset, -100000.0, 100000.0) &&
		   finite(value.Transform.RotationDegrees, -36000.0, 36000.0) &&
		   finite(value.Transform.Scale, 0.001, 10000.0) &&
		   (value.ColliderMotion.strColliderMotion == "STATIC" ||
			(value.ColliderMotion.strColliderMotion == "LINEAR" &&
			 finite(value.ColliderMotion.ColliderEndPositionOffset, -100000.0, 100000.0) &&
			 finite(value.ColliderMotion.ColliderEndScale, .001, 10000.0)));
}

bool Valid_GameplayColliderScale(
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& resource,
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& value)
{
	return resource.eKind != KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER || Valid_PresentationGeometry(value);
}

// pending geometry를 candidate/preview 값에 합칠 때 배치·anchor·motion 필드만 복사한다.
// 시간 창과 stable ID는 유지한다. Effect와 Collider는 includeAnchor로 follow/bone까지 전달해 화면 선택과 preview·저장 상태를 일치시킨다.
void Copy_PresentationPlacement(
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& source,
	KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& target,
	const bool includeAnchor)
{
	target.Transform.PositionOffset = source.Transform.PositionOffset;
	target.Transform.RotationDegrees = source.Transform.RotationDegrees;
	target.Transform.Scale = source.Transform.Scale;
	target.ColliderMotion.strColliderMotion = source.ColliderMotion.strColliderMotion;
	target.Anchor.strAnchorPresentationOccurrenceId = source.Anchor.strAnchorPresentationOccurrenceId;
	target.Anchor.strWorldEffectTrackId = source.Anchor.strWorldEffectTrackId;
	target.ColliderMotion.ColliderEndPositionOffset = source.ColliderMotion.ColliderEndPositionOffset;
	target.ColliderMotion.ColliderEndScale = source.ColliderMotion.ColliderEndScale;

	if (!includeAnchor)
	{
		return;
	}

	target.Anchor.strAnchorKind = source.Anchor.strAnchorKind;
	target.Anchor.bFollowBoss = source.Anchor.bFollowBoss;
	target.Anchor.strBone = source.Anchor.strBone;
	target.Anchor.strBoneTarget = source.Anchor.strBoneTarget;
	target.Anchor.strBoneRotation = source.Anchor.strBoneRotation;
	target.Anchor.strWorldId = source.Anchor.strWorldId;
	target.Anchor.strWorldOccurrenceId = source.Anchor.strWorldOccurrenceId;
	target.Anchor.iWorldEmissionIndex = source.Anchor.iWorldEmissionIndex;
}

// 저장된 배치와 pending 배치가 같은지 복사 대상과 대응되는 필드로 비교한다.
// Effect와 Collider는 anchor까지 비교하고, Subtitle 등은 기하 변경만 비교한다.
bool Same_PresentationPlacement(
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& left,
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& right,
	const bool includeAnchor)
{
	return left.Transform.PositionOffset == right.Transform.PositionOffset &&
		   left.Transform.RotationDegrees == right.Transform.RotationDegrees &&
		   left.Transform.Scale == right.Transform.Scale &&
		   left.ColliderMotion.strColliderMotion == right.ColliderMotion.strColliderMotion &&
		   left.Anchor.strAnchorPresentationOccurrenceId == right.Anchor.strAnchorPresentationOccurrenceId &&
		   left.Anchor.strWorldEffectTrackId == right.Anchor.strWorldEffectTrackId &&
		   left.ColliderMotion.ColliderEndPositionOffset == right.ColliderMotion.ColliderEndPositionOffset &&
		   left.ColliderMotion.ColliderEndScale == right.ColliderMotion.ColliderEndScale &&
		   (!includeAnchor ||
			(left.Anchor.strAnchorKind == right.Anchor.strAnchorKind &&
			 left.Anchor.bFollowBoss == right.Anchor.bFollowBoss && left.Anchor.strBone == right.Anchor.strBone &&
			 left.Anchor.strBoneTarget == right.Anchor.strBoneTarget &&
			 left.Anchor.strBoneRotation == right.Anchor.strBoneRotation &&
			 left.Anchor.strWorldId == right.Anchor.strWorldId &&
			 left.Anchor.strWorldOccurrenceId == right.Anchor.strWorldOccurrenceId &&
			 left.Anchor.iWorldEmissionIndex == right.Anchor.iWorldEmissionIndex));
}

// 수치 기하 검증에 더해 WORLD/BOSS/MAP anchor, bone, follow 정책의 조합을 검사한다.
bool Valid_PresentationPlacement(
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& resource,
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& value)
{
	// 판단 1. 호출자가 리소스 종류에 맞지 않는 기하 요청을 거절할 수 있게 값을 변경하지 않고 bool 결과만 반환한다.
	if (!Valid_PresentationGeometry(value))
	{
		return false;
	}

	const bool collider = resource.eKind == KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER;
	const bool worldBone = collider && value.Anchor.strAnchorKind == "WORLD" && value.Anchor.bFollowBoss &&
						   value.Anchor.strBoneTarget == "BODY";

	if (!value.Anchor.strWorldEffectTrackId.empty() &&
		(!worldBone || value.Anchor.strBone.empty() || value.Anchor.strBoneRotation != "BONE" ||
		 value.Anchor.strWorldOccurrenceId.empty()))
	{
		return false;
	}

	if (value.Anchor.strBoneRotation != "TARGET_YAW" &&
		(value.Anchor.strBoneRotation != "BONE" ||
		 (resource.eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT && !collider) ||
		 (value.Anchor.strAnchorKind != "BOSS" && !worldBone) || value.Anchor.strBone.empty() ||
		 (collider && !value.Anchor.bFollowBoss)))
	{
		return false;
	}

	if (resource.eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT)
	{
		return true;
	}

	if (value.Anchor.strAnchorKind == "BOSS" || value.Anchor.strAnchorKind == "WORLD")
	{
		return true;
	}

	return value.Anchor.strAnchorKind == "MAP" && !value.Anchor.bFollowBoss && value.Anchor.strBone.empty() &&
		   value.Anchor.strBoneTarget == "BODY" && value.Anchor.strWorldId.empty() &&
		   value.Anchor.strWorldOccurrenceId.empty() && value.Anchor.iWorldEmissionIndex == 0u;
}

// 저장/preview 후보의 stable occurrence ID에 overlay를 합친다. 시간 필드는 유지하고 없는 행이나 유효하지 않은 배치는 실패로 전달한다.
bool Apply_PresentationPreviewPlacements(
	KOUKU_SAYDON_COMPOSITION_DOCUMENT& candidate,
	const vector<KOUKU_PRESENTATION_GEOMETRY_PREVIEW_REQUEST>& edits,
	const vector<string>& patternIds,
	string& outStatus)
{
	unordered_set<string> owners;
	auto pendingOwners = patternIds;

	// 판단 1. pendingOwners에 남은 항목을 하나씩 꺼낸다. 빈 상태가 되면 더 읽을 항목이 없다.
	while (!pendingOwners.empty())
	{
		const auto id = std::move(pendingOwners.back());
		pendingOwners.pop_back();

		// 판단 1-1. owners의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (!owners.insert(id).second)
		{
			continue;
		}

		if (const auto* pattern = Find_Pattern(candidate, id))
		{
			// 판단 1-2. pendingOwners에 넣을 값은 pattern->PatternOccurrences의 각 항목에서 가져온다.
			for (const auto& child : pattern->PatternOccurrences)
			{
				pendingOwners.push_back(child.strPatternId);
			}
		}
	}

	for (const auto& edit : edits)
	{
		if (!owners.contains(edit.strPatternId))
		{
			continue;
		}

		auto* pattern = Find_Pattern(candidate, edit.strPatternId);
		const auto* source = pattern ? Find_PresentationBox(*pattern, edit.Occurrence.strOccurrenceId) : nullptr;
		const auto* resource = source ? Find_PresentationResource(candidate, source->strResourceId) : nullptr;

		if (!source || source->strResourceId != edit.Occurrence.strResourceId || !resource ||
			!Valid_PresentationPlacement(*resource, edit.Occurrence))
		{
			outStatus =
				"Preview rejected: correct or revert the pending presentation placement. Applied draft and source are unchanged.";
			return false;
		}

		for (auto& box : pattern->PresentationOccurrences)
		{
			if (box.strOccurrenceId == edit.Occurrence.strOccurrenceId)
			{
				Copy_PresentationPlacement(
					edit.Occurrence,
					box,
					resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::EFFECT ||
						resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER);
				break;
			}
		}
	}

	return true;
}
// 직접 호출 · CKoukuSaydonActionWorkbench::Render_PatternProperties(KoukuSaydonActionWorkbench.cpp)
// 현재 관문 식별자를 편집 화면의 관문 이름으로 변환한다.
const char* Gate_Label(const string_view gate)
{
	// 판단 1. 일반 관문 1~3과 빙고는 서로 다른 저작 대상이다. 알 수 없는 값을 정상 관문으로 표시하지 않아 선택한
	// 데이터의 이상을 확인할 수 있다.
	if (gate == "GATE1")
	{
		return "\x31\xEA\xB4\x80\xEB\xAC\xB8";
	}

	if (gate == "GATE2")
	{
		return "\x32\xEA\xB4\x80\xEB\xAC\xB8";
	}

	if (gate == "GATE3")
	{
		return "\x33\xEA\xB4\x80\xEB\xAC\xB8";
	}

	if (gate == "BINGO")
	{
		return "\xEB\xB9\x99\xEA\xB3\xA0";
	}

	return "Unknown Gate";
}
// 없는 Pattern은 멤버 계산에서 건너뛰며 반환값은 편집 상한으로 제한한다. 참조 유효성 검증을 대신하지 않는다.
uint32_t Bundle_DurationMs(const KOUKU_SAYDON_COMPOSITION_DOCUMENT& doc, const KOUKU_SAYDON_COMPOSITION_BUNDLE& bundle)
{
	uint64_t end = 0;

	for (const auto& member : bundle.Members)
	{
		if (const auto* pattern = Find_Pattern(doc, member.strPatternId))
		{
			end = (std::max)(end, uint64_t(member.iStartOffsetMs) + Pattern_DurationMs(*pattern));
		}
	}

	// 판단 1. Bundle 멤버의 offset+Pattern 길이와 scene/presentation lane의 끝을
	// 비교해 가장 늦은 ms를 반환한다.
	for (const auto& row : bundle.SceneProfileOccurrences)
	{
		end = (std::max)(end, uint64_t(row.iStartMs) + row.iDurationMs);
	}

	for (const auto& row : bundle.PresentationOccurrences)
	{
		end = (std::max)(end, uint64_t(row.iStartMs) + row.iDurationMs);
	}

	return static_cast<uint32_t>((std::min)(end, uint64_t(MAX_EDITOR_TIME_MS)));
}
NS_END // 공용 저작 보조 함수 범위 끝: Client::KoukuWorkbenchDetail
