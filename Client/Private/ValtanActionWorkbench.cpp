#include "ValtanPatternTree.h"
#include "Client_StdDefines.h"
#include "Loading_BossValtanAnimationBinding.h"
// Workbench 본체는 도메인 도구의 수명 연결, 읽기 모델 결합, frame 경계와 편집 명령을 조정한다.
// Details와 Preview는 같은 클래스의 다른 CPP이며 별도 draft 소유자를 만들지 않는다.
#include "CompositionEditing.h"
#include "imgui.h"
#include "ValtanActionWorkbench.h"
#include "CompositionTimeline.h"
#include "GameInstance.h"
#include "Profiler.h"
#include <cstdio>
#include "Animation_Tool.h"
#include "AnimationPreviewAssets.h"
#include "AnimationTargetService.h"
#include "Model.h"
#include "Valtan.h"
#include "BalanceTool.h"
#include "ValtanBossTool.h"
#include "ValtanPatternTestService.h"
#include "ValtanPatternFlowService.h"
#include "CameraTool.h"
#include "Loading_EffectCatalog.h"
#include "Loading_EffectDocumentCodec.h"
#include "Effect_Playback.h"
#include "Effect_Presentation.h"
#include "EffectAuthoringResourceTree.h"
#include "Effect_Tool.h"
#include "EffectV2_Catalog.h"
#include "ClientDeveloperTools.h"
#include "Level_ValtanArena.h"
#include "ProjectDataRoot.h"
#include "ActionPresentationTimeline.h"
#include "RuntimeAssetRoot.h"
#include "SoundCueCatalog.h"
#include <cctype>
#include <numeric>

// Details·Preview에서도 쓰는 보조 함수의 선언을 가져온다. 정의는 아래 이름 있는 private 구현 이름 공간에 한 번만 둔다.
#include "ValtanActionWorkbench_EditSupport.h"
#include "ValtanActionWorkbench_HistoryScope.h"

// 이 CPP 안에서 공유 보조 이름을 짧게 참조한다. using은 객체 생성이나 상태 공유를 수행하지 않는다.

using namespace Client::ValtanWorkbenchDetail;

// 복사본·ID·layout을 만드는 함수는 일반 패널 코드와 분리하고 Workbench 구현 헤더에서 확인한다.

NS_BEGIN(Client::ValtanWorkbenchDetail)
// 이펙트 자원의 편집 필드를 전송용 사본에 담아 드래그·복사 후에도 참조를 유지한다.
Client::COMPOSITION_TRANSFER CaptureEffectResource(const string& id, const char* kind)
{
	auto value = std::make_shared<Client::COMPOSITION_EFFECT_TRANSFER>();
	Client::COMPOSITION_EFFECT_ITEM item;
	item.resourceKind = kind;
	item.resourceId = id;
	value->label = id;
	value->items.push_back(std::move(item));

	return value;
}

// 직접 호출 · CValtanActionWorkbench::Open_LaneResources
const Client::VALTAN_CLIP_OCCURRENCE_VIEW* ResolveEffectAppendClip(
	const Client::VALTAN_STAGE_VIEW& stage,
	const string_view requestedId,
	const string_view selectedId,
	const string_view cursorClipId = {})
{
	const auto findClip = [&stage](const string_view id) -> const Client::VALTAN_CLIP_OCCURRENCE_VIEW*
	{
		// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 찾지 못한 경우에는 nullptr를 돌려준다.
		if (id.empty())
		{
			return nullptr;
		}

		// 판단 2. stage.ClipOccurrences에서 id에 대응하는 항목을 찾기 위해 clip를 하나씩 대조한다.
		for (const auto& clip : stage.ClipOccurrences)
		{
			if (clip.strClipOccurrenceId == id)
			{
				return &clip;
			}
		}

		return nullptr;
	};

	if (const auto clip = findClip(requestedId))
	{
		return clip;
	}

	if (const auto clip = findClip(selectedId))
	{
		return clip;
	}

	for (const auto& cue : stage.ProductCues)
	{
		if (cue.strOccurrenceId == selectedId || cue.strBindingId == selectedId)
		{
			if (const auto clip = findClip(cue.strClipOccurrenceId))
			{
				return clip;
			}
		}
	}

	if (const auto clip = findClip(cursorClipId))
	{
		return clip;
	}

	// 화면의 combo는 이후에도 수정할 수 있다. clip이 여러 개라는 이유만으로
	// Effect resource lane을 연 뒤 Append 대상이 계속 미지정 상태가 되지 않게 한다.
	return stage.ClipOccurrences.empty() ? nullptr : &stage.ClipOccurrences.front();
}

// 타임라인 항목에서 커서를 붙일 애니메이션 클립의 안정 ID를 찾는다. 대응하는 항목이 없으면 빈 ID다.
// 직접 호출 위치 · CValtanActionWorkbench::Open_LaneResources(ValtanActionWorkbench.cpp), CValtanActionWorkbench::Render_EffectResourceTab(ValtanActionWorkbench.cpp), CValtanActionWorkbench::Render_ResourcesPane(ValtanActionWorkbench.cpp).
template <class Items>
string_view ResolveAppendCursorClipId(
	const Items& items, const string_view patternId, const string_view stageId, const uint32_t cursorMs)
{
	// 판단 1. items의 항목이 조건을 만족하면 item.strStableId을 돌려준다. 끝까지 일치하지 않을 때의 결과는 {}이다.
	for (const auto& item : items)
	{
		if (item.eLane == Client::CValtanActionWorkbench::TIMELINE_LANE::ANIMATION && item.strPatternId == patternId &&
			item.strStageId == stageId && item.iStartMs <= cursorMs && cursorMs < item.iEndMs)
		{
			return item.strStableId;
		}
	}

	return {};
}

// 전송된 이펙트가 참조하는 리소스 경로들을 목적 목록에 추가한다.
void InsertEffectResourcePaths(
	Client::COMPOSITION_RESOURCE_TREE_NODE& tree,
	const bool v1,
	const bool group,
	const vector<string>& categories,
	const vector<vector<string>>& patternCategories,
	const size_t index)
{
	const auto insert = [&](const vector<string>& segments)
	{
		vector<string> path{v1 ? "V1" : "V2"};

		if (!v1)
		{
			path.push_back(group ? "Groups" : "Leaves");
		}

		path.insert(path.end(), segments.begin(), segments.end());
		Client::InsertResourceTree(tree, path, index);
	};

	insert(categories);

	// 판단 1. V2는 그룹과 단일 자원의 경로를 나눈다. 패턴 분류로도 찾을 수 있게 추가하되 이미 같은 경로에 넣은
	// 항목은 중복 표시하지 않는다.
	for (const auto& path : patternCategories)
	{
		if (path != categories)
		{
			insert(path);
		}
	}
}

// 삭제·재정렬 뒤에도 현재 행과 충돌하지 않는 occurrence ID를 찾는다.
// 순번 후보마다 기존 행을 순회하므로 크기만으로 즉시 ID를 계산하는 방식보다 검사가 늘지만 실제 중복을 피한다.
// 직접 호출 위치 · CValtanActionWorkbench::Apply_CompositionTransfer(ValtanActionWorkbench.cpp).
template <class Rows, class Id> string NextValtanOccurrenceId(const string& prefix, const Rows& rows, Id id)
{
	// 판단 1. 발생 ID는 목록 길이에서 고정 발급하지 않고 현재 행에서 쓰지 않는 번호를 찾는다. 중간 삭제나 재배열
	// 뒤에도 기존 발생을 참조하는 링크가 유지된다.
	for (size_t ordinal = 1u; ordinal <= rows.size() + 1u; ++ordinal)
	{
		const auto value = prefix + std::to_string(ordinal);

		if (std::none_of(
				rows.begin(),
				rows.end(),
				[&](const auto& row)
				{
					return id(row) == value;
				}))
		{
			return value;
		}
	}

	return {};
}

COMPOSITION_DEFAULT_LAYOUT BuildCompositionDefaultLayout(const ImGuiViewport* const pViewport)
{
	const ImVec2 origin = nullptr == pViewport ? ImVec2(20.f, 20.f) : pViewport->WorkPos;
	const ImVec2 available = nullptr == pViewport ? ImVec2(1600.f, 900.f) : pViewport->WorkSize;
	constexpr float margin = 8.f;
	constexpr float gap = 8.f;
	const float width = (std::max)(available.x, 1.f);
	const float height = (std::max)(available.y, 1.f);
	const float contentWidth = (std::max)(1.f, width - margin * 2.f - gap * 2.f);
	const float leftWidth = contentWidth * COMPOSITION_LEFT_COLUMN_WIDTH_RATIO;
	const float rightWidth = contentWidth * COMPOSITION_RIGHT_COLUMN_WIDTH_RATIO;
	const float centerWidth = contentWidth - leftWidth - rightWidth;
	const float contentHeight = (std::max)(1.f, height - margin * 2.f);
	const float leftTopHeight = contentHeight * 0.58f;
	const float leftBottomHeight = (std::max)(1.f, contentHeight - leftTopHeight - gap);
	const float centerTopHeight = contentHeight * 0.30f;
	const float sessionHeight = contentHeight * 0.18f;
	const float sequencerHeight = (std::max)(1.f, contentHeight - centerTopHeight - sessionHeight - gap * 2.f);

	const float leftX = origin.x + margin;
	const float centerX = leftX + leftWidth + gap;
	const float rightX = centerX + centerWidth + gap;
	const float topY = origin.y + margin;
	COMPOSITION_DEFAULT_LAYOUT layout;
	layout.PatternsPos = ImVec2(leftX, topY);
	layout.PatternsSize = ImVec2(leftWidth, leftTopHeight);
	layout.ResourcesPos = ImVec2(leftX, topY + leftTopHeight + gap);
	layout.ResourcesSize = ImVec2(leftWidth, leftBottomHeight);
	layout.PreviewPos = ImVec2(centerX, topY);
	layout.PreviewSize = ImVec2(centerWidth, centerTopHeight);
	layout.SequencerPos = ImVec2(centerX, topY + centerTopHeight + gap);
	layout.SequencerSize = ImVec2(centerWidth, sequencerHeight);
	layout.SessionPos = ImVec2(centerX, layout.SequencerPos.y + sequencerHeight + gap);
	layout.SessionSize = ImVec2(centerWidth, sessionHeight);
	layout.DetailsPos = ImVec2(rightX, topY);
	layout.DetailsSize = ImVec2(rightWidth, contentHeight);

	return layout;
}

// 분기 대상 식별자를 문서에서 일관되게 비교할 stable ID로 정규화한다.
string NormalizeBranchStableId(const string& stageId, const string& stableId)
{
	const string prefix = stageId + "/branch/";

	if (0u != stableId.rfind(prefix, 0u))
	{
		return stableId;
	}

	const size_t targetSeparator = stableId.find('/', prefix.size());

	return string::npos == targetSeparator ? stableId : stableId.substr(0u, targetSeparator);
}

string BuildCompositionSlotId(const string& patternId, const string& stageId, const size_t ordinal)
{
	// 판단 1. 조합 슬롯을 소유 단계와 항목으로 다시 찾을 수 있는 식별자를 만든다.
	ostringstream suffix;
	suffix << ".composition.clip." << std::setw(2) << std::setfill('0') << ordinal + 1u;

	const string readable = patternId + "." + stageId + suffix.str();

	if (readable.size() <= 160u)
	{
		return readable;
	}

	uint64_t hash = 1469598103934665603ull;

	for (const unsigned char ch : patternId + "/" + stageId)
	{
		hash ^= ch;
		hash *= 1099511628211ull;
	}

	ostringstream compact;
	compact << "valtan.composition." << std::hex << std::setw(16) << std::setfill('0') << hash << std::dec
			<< suffix.str();

	return compact.str();
}

// 편집기에 표시할 리소스 경로를 경로 구성 요소로 나눈다.
vector<string> SplitResourcePath(const string_view value)
{
	vector<string> Segments;
	size_t iStart = 0u;

	// 판단 1. 경로 경계 사이에 실제 문자가 있을 때만 하위 분류를 만든다. 구분자가 연속되거나 마지막에 있어도 빈 트리
	// 항목이 생기지 않는다.
	for (size_t i = 0u; i <= value.size(); ++i)
	{
		const bool_t bBoundary = i == value.size() || '.' == value[i] || '/' == value[i] || ':' == value[i];

		if (!bBoundary)
		{
			continue;
		}

		if (i > iStart)
		{
			Segments.emplace_back(value.substr(iStart, i - iStart));
		}

		iStart = i + 1u;
	}

	return Segments;
}

// V2 이펙트 종류를 발탄 워크벤치에 쓸 레이블로 바꾼다. 미등록 종류는 Unknown으로 표시한다.
const char_t* EffectV2TypeLabel(const int32_t iType)
{
	// 판단 1. static_cast<Client::EFFECT_V2_TYPE>(iType의 각 값에 대응하는 문자열을 여기서 선택한다.
	// Client::EFFECT_V2_TYPE::MESH에는 "Mesh"이 대응한다.
	switch (static_cast<Client::EFFECT_V2_TYPE>(iType))
	{
	case Client::EFFECT_V2_TYPE::MESH:
		return "Mesh";
	case Client::EFFECT_V2_TYPE::TEXTURE:
		return "Texture";
	case Client::EFFECT_V2_TYPE::PARTICLE:
		return "Particle";
	case Client::EFFECT_V2_TYPE::DECAL:
		return "Decal";
	case Client::EFFECT_V2_TYPE::TRAIL:
		return "Trail";
	case Client::EFFECT_V2_TYPE::SCREEN_POST:
		return "Screen Post";
	default:
		return "Unknown";
	}
}

string StableEffectIdFragment(string value)
{
	// 판단 1. 원본 이름에서 이펙트 stable ID에 사용할 수 있는 식별자 조각을 만든다.
	std::transform(
		value.begin(),
		value.end(),
		value.begin(),
		[](const unsigned char ch)
		{
			return static_cast<char>(std::tolower(ch));
		});

	for (char& ch : value)
	{
		if (0 == std::isalnum(static_cast<unsigned char>(ch)) && '_' != ch && '-' != ch)
		{
			ch = '-';
		}
	}

	return value;
}

// 패턴 사운드 편집 후보가 참조할 단계와 타임라인 입력을 구성한다.
Client::VALTAN_STAGE_VIEW BuildPatternSoundCandidateStage(
	const Client::VALTAN_STAGE_VIEW& BaselineStage, const Client::CBalanceTool::PATTERN_STAGE_EDIT& Draft)
{
	Client::VALTAN_STAGE_VIEW Candidate = BaselineStage;
	Candidate.strActionId = Draft.actionId;
	Candidate.iDurationMs = Draft.durationMs;
	Candidate.iAuthoringRepeatCount = Draft.animationRepeatCount;
	Candidate.strAnimationEndPolicy = Draft.animationEndPolicy;
	Candidate.bSuppressAnimation = Draft.animationSlots.empty();
	Candidate.ClipOccurrences.clear();
	Candidate.ClipOccurrences.reserve(Draft.animationSlots.size());

	// 판단 1. Candidate.ClipOccurrences에 넣을 값은 Draft.animationSlots의 각 항목에서 가져온다.
	for (const Client::CBalanceTool::ANIMATION_SLOT_EDIT& Slot : Draft.animationSlots)
	{
		Client::VALTAN_CLIP_OCCURRENCE_VIEW Occurrence;
		Occurrence.strClipOccurrenceId = Slot.clipOccurrenceId;
		Occurrence.strClipName = Slot.clip;
		Occurrence.strMappingBasis = Slot.mappingBasis;
		Occurrence.iSourceStartMs = Slot.sourceStartMs;
		Occurrence.iPlayMs = Slot.playMs;
		Occurrence.fPlayRate = static_cast<f32_t>(Slot.playRate);
		Occurrence.bLoop = Slot.repeatUntilStageEnd;
		Candidate.ClipOccurrences.push_back(std::move(Occurrence));
	}

	return Candidate;
}

bool_t ValidateClipSourceDependencyWindow(
	const Client::VALTAN_STAGE_VIEW& CandidateStage,
	const string& strClipOccurrenceId,
	const uint32_t iSourceStartMs,
	const bool_t bHasSourceEnd,
	const uint32_t iSourceEndMs,
	const bool_t bRequireLoop,
	const string& strDependencyLabel,
	string& Status,
	const bool_t bAllowEffectTail = false)
{
	// 판단 1. 클립 원본에 의존하는 구간이 허용된 클립 시간 범위 안에 들어가는지 확인한다.
	const size_t iOccurrenceCount = static_cast<size_t>(std::count_if(
		CandidateStage.ClipOccurrences.begin(),
		CandidateStage.ClipOccurrences.end(),
		[&strClipOccurrenceId](const Client::VALTAN_CLIP_OCCURRENCE_VIEW& Clip)
		{
			return Clip.strClipOccurrenceId == strClipOccurrenceId;
		}));
	const auto Found = std::find_if(
		CandidateStage.ClipOccurrences.begin(),
		CandidateStage.ClipOccurrences.end(),
		[&strClipOccurrenceId](const Client::VALTAN_CLIP_OCCURRENCE_VIEW& Clip)
		{
			return Clip.strClipOccurrenceId == strClipOccurrenceId;
		});

	if (1u != iOccurrenceCount || CandidateStage.ClipOccurrences.end() == Found)
	{
		Status = strDependencyLabel + " no longer resolves exactly one clipOccurrenceId: " + strClipOccurrenceId + ".";
		return false;
	}

	const uint64_t iWindowBeginMs = Found->iSourceStartMs;
	const bool_t bFiniteWindow = 0u != Found->iPlayMs;
	const uint64_t iWindowEndExclusiveMs = iWindowBeginMs + static_cast<uint64_t>(Found->iPlayMs);
	const bool_t bStartInside = static_cast<uint64_t>(iSourceStartMs) >= iWindowBeginMs &&
								(!bFiniteWindow || static_cast<uint64_t>(iSourceStartMs) < iWindowEndExclusiveMs);
	const bool_t bEndInside =
		!bHasSourceEnd ||
		(iSourceEndMs > iSourceStartMs && iSourceEndMs <= 600000u &&
		 (bAllowEffectTail || !bFiniteWindow || static_cast<uint64_t>(iSourceEndMs) <= iWindowEndExclusiveMs));

	if (!bStartInside || !bEndInside || (bRequireLoop && !Found->bLoop))
	{
		Status = strDependencyLabel + " is outside the candidate Animation source window or requires a removed loop: " +
				 strClipOccurrenceId + ".";
		return false;
	}

	return true;
}

// 현재 패턴의 단계·분기를 검사해 처음 재생할 미리보기 경로를 정한다.
Client::VALTAN_PATTERN_PREVIEW_PATH InitialPreviewPath(const Client::VALTAN_PATTERN_VIEW& Pattern)
{
	vector<const Client::VALTAN_STAGE_VIEW*> Normal, Capture;
	string Status;

	if (Client::CValtanPatternTree::Build_PreviewStagePath(
			Pattern,
			Client::VALTAN_PATTERN_PREVIEW_PATH::NORMAL,
			Normal,
			Status) &&
		Client::CValtanPatternTree::Build_PreviewStagePath(
			Pattern,
			Client::VALTAN_PATTERN_PREVIEW_PATH::CAPTURE_SUCCESS,
			Capture,
			Status) &&
		Capture.size() > Normal.size())
	{
		return Client::VALTAN_PATTERN_PREVIEW_PATH::CAPTURE_SUCCESS;
	}

	return Client::VALTAN_PATTERN_PREVIEW_PATH::NORMAL;
}
NS_END

// 분리된 CPP가 함께 사용하는 함수는 이름 있는 구현 전용 이름 공간에 둔다.
// 익명 이름 공간에 그대로 두면 다른 CPP에서 링크할 수 없으므로 private EditSupport 선언과 이 단일 정의를 연결한다.
// 상태를 가진 새 manager를 만드는 분리가 아니며 기본 인자는 선언 쪽에만 둔다.
NS_BEGIN(Client::ValtanWorkbenchDetail)

// 서버의 발탄 패턴 재생이 이미 진행 중이어서 새 편집 작업과 겹치는지 확인한다.
bool IsValtanServerPlaybackBusy(const Client::CValtanBossTool* boss)
{
	return (boss && boss->Is_PlayPreparationPending()) ||
		   Client::CValtanPatternTestService::Get().Has_PlaybackOwnership() ||
		   Client::CValtanPatternFlowService::Get().Has_PlaybackOwnership();
}

// 편집기 검색 문자열이 대상 이름에 포함되는지 대소문자 차이를 무시하고 비교한다.
bool ContainsInsensitive(const string_view text, const string_view query)
{
	if (query.empty())
	{
		return true;
	}

	return string::npos != Lower(string(text)).find(Lower(string(query)));
}

string BuildBranchTargetLabel(const Client::VALTAN_STAGE_BRANCH_VIEW& Branch)
{
	// 판단 1. 분기 편집에서 목적 단계를 구별할 화면 표시 이름을 만든다.
	if (Branch.strNextPatternId.has_value())
	{
		return "PATTERN " + *Branch.strNextPatternId;
	}

	if (Branch.strNextActionId.has_value())
	{
		return *Branch.strNextActionId;
	}

	return "PATTERN END";
}

// 패턴 분기를 문서에서 다시 찾을 stable ID를 생성한다.
string BuildBranchStableId(const string& stageId, const string& outcome)
{
	return stageId + "/branch/" + outcome;
}

string BuildNextCompositionSlotId(
	const string& patternId, const string& stageId, const vector<Client::CBalanceTool::ANIMATION_SLOT_EDIT>& Slots)
{
	/* slot은 다음 Sequence를 추가하기 전에 삭제되거나 순서가 바뀔 수 있다. vector 크기는 ID 발급기가 아니다.
		   현재 개수+1개의 후보를 검사해 실제로 사용하지 않는 ID를 고른다. */
	// 판단 1. 슬롯 삭제와 재배열로 번호에는 빈자리가 생길 수 있다. 추가할 슬롯은 기존 안정 ID와 충돌하지 않는 후보로
	// 골라 참조를 보존한다.
	for (size_t ordinal = 0u; ordinal <= Slots.size(); ++ordinal)
	{
		const string candidate = BuildCompositionSlotId(patternId, stageId, ordinal);
		const bool_t exists = std::any_of(
			Slots.begin(),
			Slots.end(),
			[&candidate](const Client::CBalanceTool::ANIMATION_SLOT_EDIT& Slot)
			{
				return Slot.clipOccurrenceId == candidate;
			});

		if (!exists)
		{
			return candidate;
		}
	}

	return {};
}

// V2 이펙트 바인딩을 소유 단계·발생 항목과 연결할 stable ID를 만든다.
string BuildEffectV2BindingStableId(const Client::EFFECT_V2_BINDING& Binding, const string_view strClipOccurrenceId)
{
	// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 찾지 못한 경우에는 {}를 돌려준다.
	if (Binding.strBindingId.empty())
	{
		return {};
	}

	string StableId = "effect-v2/" + Binding.strBindingId;

	if (!strClipOccurrenceId.empty())
	{
		StableId += "/occurrence/" + string(strClipOccurrenceId);
	}

	return StableId;
}

// 직접 호출 · CValtanActionWorkbench::Apply_TimelineGroupEdit
// 선택한 V2 이펙트 바인딩을 실제 소유 문서의 항목으로 해석한다.
const Client::EFFECT_V2_BINDING* ResolveEffectV2Binding(
	const Client::EFFECT_V2_CATALOG_SNAPSHOT& Snapshot,
	const string_view strStableId,
	const string_view strClipOccurrenceId)
{
	const Client::EFFECT_V2_BINDING* pResolved = nullptr;

	// 판단 1. 조건을 만족한 시점의 반환값은 nullptr이다. 끝까지 순회한 뒤의 반환값은 pResolved이다.
	for (const Client::EFFECT_V2_BINDING& Binding : Snapshot.Get_BossValtanBindings())
	{
		// 판단 1-1. 이번 순회가 찾는 배치 ID는 strClipOccurrenceId다. Binding.strClipOccurrenceId가 다른 항목에는 같은 처리를 적용하지
		// 않는다.
		if ((Client::EFFECT_V2_CLOCK_BASIS::CLIP_OCCURRENCE == Binding.eClockBasis &&
			 Binding.strClipOccurrenceId != strClipOccurrenceId) ||
			(Client::EFFECT_V2_CLOCK_BASIS::STAGE == Binding.eClockBasis && !strClipOccurrenceId.empty()))
		{
			continue;
		}

		if (BuildEffectV2BindingStableId(Binding, strClipOccurrenceId) != strStableId)
		{
			continue;
		}

		if (nullptr != pResolved)
		{
			return nullptr;
		}

		pResolved = &Binding;
	}

	return pResolved;
}

// 단계의 시퀀스 역할을 타임라인에서 표시할 이름으로 변환한다.
string StageSequenceRoleLabel(const Client::VALTAN_STAGE_VIEW& Stage)
{
	const string& Role = Stage.strSequenceRole.empty() ? Stage.strStageKind : Stage.strSequenceRole;

	return "WAIT" == Role ? "WAIT (blank gap)" : Role;
}

string BuildNextCompositionEffectCueId(
	const Client::VALTAN_PATTERN_VIEW& pattern, const Client::VALTAN_STAGE_VIEW& stage)
{
	// 판단 1. 조합에 새 이펙트 큐를 넣을 때 기존 항목과 충돌하지 않을 다음 ID를 찾는다.
	constexpr string_view OCCURRENCE_SUFFIX = ".occurrence.01";
	const string prefix = "cue.valtan.composition." + StableEffectIdFragment(pattern.strPatternId) + "." +
						  StableEffectIdFragment(stage.strStageId) + ".";
	const auto IsUsed = [&stage](const string& candidate)
	{
		return std::any_of(
			stage.ProductCues.begin(),
			stage.ProductCues.end(),
			[&candidate](const Client::VALTAN_PRODUCT_EFFECT_CUE_VIEW& cue)
			{
				return cue.strBindingId == candidate;
			});
	};
	const auto FindFreeId = [&IsUsed, OCCURRENCE_SUFFIX](const string& candidatePrefix) -> string
	{
		for (uint32_t ordinal = 1u; ordinal <= 9999u; ++ordinal)
		{
			ostringstream id;
			id << candidatePrefix << std::setw(2) << std::setfill('0') << ordinal;

			const string candidate = id.str();

			if (candidate.size() + OCCURRENCE_SUFFIX.size() > 160u)
			{
				return {};
			}

			if (!IsUsed(candidate))
			{
				return candidate;
			}
		}

		return {};
	};

	if (string readable = FindFreeId(prefix); !readable.empty())
	{
		return readable;
	}

	uint64_t hash = 1469598103934665603ull;

	for (const unsigned char ch : pattern.strPatternId + "/" + stage.strStageId)
	{
		hash ^= ch;
		hash *= 1099511628211ull;
	}

	ostringstream compact;
	compact << "cue.valtan.composition." << std::hex << std::setw(16) << std::setfill('0') << hash << std::dec << ".";

	return FindFreeId(compact.str());
}

// 재생 배율과 슬롯 구간을 반영해 애니메이션이 실제로 차지하는 시간을 밀리초로 합산한다.
bool_t ComputeExactAnimationWallMs(const Client::CBalanceTool::PATTERN_STAGE_EDIT& Draft, uint32_t& iOutWallMs)
{
	uint64_t iWallMs = 0u;

	if (!Draft.animationEditable || Draft.animationSlots.empty())
	{
		return false;
	}

	for (const Client::CBalanceTool::ANIMATION_SLOT_EDIT& Slot : Draft.animationSlots)
	{
		// 판단 1. Slot.playRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (0u == Slot.playMs || Slot.repeatUntilStageEnd || !std::isfinite(Slot.playRate) || Slot.playRate <= 0.0)
		{
			return false;
		}

		iWallMs += static_cast<uint64_t>(std::llround(static_cast<double>(Slot.playMs) / Slot.playRate));

		if (iWallMs > 600000u)
		{
			return false;
		}
	}

	iOutWallMs = static_cast<uint32_t>(iWallMs);

	return 0u != iOutWallMs;
}

// 단계 종료 정책을 애니메이션 슬롯의 실제 재생 시간과 대조하여 단계 시계에 반영한다.
bool_t ApplyStageClockPolicy(
	Client::CBalanceTool::PATTERN_STAGE_EDIT& Draft, const uint32_t iRequestedDurationMs, string& Status)
{
	if (!Draft.animationEditable || Draft.animationSlots.empty() || "NONE" == Draft.animationEndPolicy ||
		"LOOP_TO_STAGE_END" == Draft.animationEndPolicy)
	{
		Draft.durationMs = iRequestedDurationMs;
		return true;
	}

	uint32_t iAnimationWallMs = 0u;

	// 판단 1. 편집 가능한 슬롯의 원본 재생 시간을 합산한 뒤 요청한 단계 길이와 비교한다. 애니메이션이 끝나기 전에
	// 단계가 끝나도록 줄이는 요청은 거절한다.
	if (!ComputeExactAnimationWallMs(Draft, iAnimationWallMs))
	{
		Status =
			"Stage clock edit blocked: the Animation Sequence wall is unresolved. Fix zero/native/loop slots first.";
		return false;
	}

	if (iRequestedDurationMs < iAnimationWallMs)
	{
		Status =
			"Stage clock cannot trim below its Animation Sequence wall (" + std::to_string(iAnimationWallMs) + " ms).";
		return false;
	}

	Draft.durationMs = iRequestedDurationMs;
	Draft.animationEndPolicy = iRequestedDurationMs == iAnimationWallMs ? "EXACT" : "HOLD_LAST_POSE";

	return true;
}

// V2 이펙트가 단계 시계와 클립 occurrence 시계의 범위·참조 규칙을 충족하는지 검사한다.
bool_t ValidateValtanEffectInvocationClock(
	Client::CAnimation_Tool* animation,
	const Client::VALTAN_STAGE_VIEW& stage,
	const Client::VALTAN_PRODUCT_EFFECT_CUE_VIEW& cue,
	string& status)
{
	if (cue.bUsesStageClock)
	{
		if (!cue.strClipOccurrenceId.empty() || cue.iStageOffsetMs >= stage.iDurationMs ||
			cue.iSourceStartMs != cue.iStageOffsetMs || cue.strRepeatPolicy != "once" ||
			(cue.bHasSourceEnd && (cue.iSourceEndMs <= cue.iStageOffsetMs || cue.iSourceEndMs > 600000u)))
		{
			status =
				"Independent Effect start must be inside its Stage; its explicit end must follow the start and remain within 600000 ms.";
			return false;
		}

		return true;
	}

	uint64_t wallCursor = 0u;

	for (const auto& clip : stage.ClipOccurrences)
	{
		uint32_t nativeMs = 0u;

		if (!animation || !animation->Resolve_ValtanCompositionNativeClipDurationMs(clip.strClipName, nativeMs, status))
		{
			status = "Effect timing requires the selected Animation source duration. " + status;
			return false;
		}

		// 판단 1. clip.fPlayRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(clip.fPlayRate) || clip.fPlayRate <= 0.f || nativeMs <= clip.iSourceStartMs ||
			wallCursor >= stage.iDurationMs)
		{
			status = "Effect timing has no reachable Animation source window.";
			return false;
		}

		const uint32_t sourceSpan =
			clip.iPlayMs ? (std::min)(clip.iPlayMs, nativeMs - clip.iSourceStartMs) : nativeMs - clip.iSourceStartMs;
		const uint64_t wallSpan = clip.bLoop ? stage.iDurationMs - wallCursor
											 : static_cast<uint64_t>(std::llround(sourceSpan / double(clip.fPlayRate)));

		if (clip.strClipOccurrenceId == cue.strClipOccurrenceId)
		{
			const bool unwrapped =
				clip.bLoop && cue.strRepeatPolicy == "once" && cue.strBindingId.starts_with("cue.valtan.composition.");
			const double availableSource =
				(std::min)(double(stage.iDurationMs - wallCursor) * clip.fPlayRate,
						   unwrapped ? double(stage.iDurationMs - wallCursor) * clip.fPlayRate : double(sourceSpan));
			const double end = clip.iSourceStartMs + availableSource;

			if (cue.iSourceStartMs < clip.iSourceStartMs || cue.iSourceStartMs >= end ||
				(cue.bHasSourceEnd && (cue.iSourceEndMs <= cue.iSourceStartMs ||
									   cue.iSourceEndMs > (cue.strRepeatPolicy == "once" ? 600000.0 : end))) ||
				(cue.strRepeatPolicy == "each_loop" && !clip.bLoop))
			{
				status =
					"Effect start/end is outside its Animation and Stage window. Move the box onto the Stage that owns the desired time.";
				return false;
			}

			return true;
		}

		wallCursor += wallSpan;
	}

	status = "Effect timing lost its exact Animation occurrence.";

	return false;
}

bool_t SetValtanStageDraftWithSoundDependencyAdmission(
	Client::CAnimation_Tool* const pAnimationTool,
	Client::CBalanceTool* const pBalanceTool,
	const Client::VALTAN_PATTERN_SHAKE_CUE_DOCUMENT* const pPatternShakes,
	const Client::VALTAN_PATTERN_VIEW& BaselinePattern,
	const Client::VALTAN_STAGE_VIEW& BaselineStage,
	const Client::CBalanceTool::PATTERN_STAGE_EDIT& Draft,
	string& Status,
	const uint32_t iSourceActionId,
	const uint32_t iSourceSequenceIndex,
	const bool_t bValidateOnly)
{
	// 판단 1. pAnimationTool의 멤버 Validate_ValtanCompositionAnimationStageMutation에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pAnimationTool || nullptr == pBalanceTool)
	{
		Status = "Pattern/Animation mutation requires both the typed Stage owner and Pattern Sound dependency owner.";
		return false;
	}

	const Client::VALTAN_STAGE_VIEW CandidateStage = BuildPatternSoundCandidateStage(BaselineStage, Draft);
	const auto fits = [&Draft](uint32_t begin, uint32_t duration)
	{
		return duration > 0u && static_cast<uint64_t>(begin) + duration <= Draft.durationMs;
	};

	for (const auto& cue : CandidateStage.SceneProfileOccurrences)
	{
		if (!fits(cue.iStartMs, cue.iDurationMs))
		{
			Status = "Stage duration would cut Scene Profile occurrence " + cue.strOccurrenceId +
					 ". Move or trim that box first.";
			return false;
		}
	}

	for (const auto& cue : CandidateStage.LightOccurrences)
	{
		if (!fits(cue.iStartMs, cue.iDurationMs))
		{
			Status =
				"Stage duration would cut Light occurrence " + cue.strOccurrenceId + ". Move or trim that box first.";
			return false;
		}
	}

	for (const auto& cue : CandidateStage.CameraInvocations)
	{
		if (cue.strDurationPolicy == "EXPLICIT" && !fits(cue.iStartOffsetMs, cue.iDurationMs))
		{
			Status = "Stage duration would cut Camera occurrence " + cue.strCameraInvocationId +
					 ". Move or trim that box first.";
			return false;
		}
	}

	for (const auto& cue : CandidateStage.CombatObjectEffects)
	{
		const uint64_t lastSpawn =
			static_cast<uint64_t>(cue.iFirstSpawnOffsetMs) +
			static_cast<uint64_t>(cue.iSpawnScheduleCount > 0u ? cue.iSpawnScheduleCount - 1u : 0u) *
				cue.iSpawnIntervalMs;

		if (lastSpawn >= Draft.durationMs)
		{
			Status = "Stage duration would discard a Summon spawn for " + cue.strCombatObjectArchetypeId +
					 ". Move that box first.";
			return false;
		}
	}

	if (!pAnimationTool->Validate_ValtanCompositionAnimationStageMutation(BaselineStage, CandidateStage, Status))
	{
		Status = "Stage mutation rejected before the typed draft changed: " + Status;
		return false;
	}

	if (!pAnimationTool->Validate_ValtanCompositionPatternSoundStageDependencies(
			BaselinePattern,
			BaselineStage,
			CandidateStage,
			Status))
	{
		Status = "Stage mutation rejected before the typed draft changed: " + Status;
		return false;
	}

	const bool_t bAnimationDependencyChanged =
		BaselineStage.strActionId != CandidateStage.strActionId ||
		BaselineStage.ClipOccurrences.size() != CandidateStage.ClipOccurrences.size() ||
		!std::equal(
			BaselineStage.ClipOccurrences.begin(),
			BaselineStage.ClipOccurrences.end(),
			CandidateStage.ClipOccurrences.begin(),
			[](const Client::VALTAN_CLIP_OCCURRENCE_VIEW& Baseline,
			   const Client::VALTAN_CLIP_OCCURRENCE_VIEW& Candidate)
			{
				return Baseline.strClipOccurrenceId == Candidate.strClipOccurrenceId &&
					   Baseline.strClipName == Candidate.strClipName &&
					   Baseline.strMappingBasis == Candidate.strMappingBasis &&
					   Baseline.iSourceStartMs == Candidate.iSourceStartMs && Baseline.iPlayMs == Candidate.iPlayMs &&
					   Baseline.fPlayRate == Candidate.fPlayRate && Baseline.bLoop == Candidate.bLoop;
			});

	if (bAnimationDependencyChanged)
	{
		for (const Client::VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue : CandidateStage.ProductCues)
		{
			if (Cue.bUsesStageClock)
			{
				continue;
			}

			if (!ValidateClipSourceDependencyWindow(
					CandidateStage,
					Cue.strClipOccurrenceId,
					Cue.iSourceStartMs,
					Cue.bHasSourceEnd,
					Cue.iSourceEndMs,
					"each_loop" == Cue.strRepeatPolicy,
					"Effect occurrence " + Cue.strOccurrenceId,
					Status,
					Cue.strRepeatPolicy == "once"))
			{
				Status = "Stage mutation rejected before the typed draft changed: " + Status;
				return false;
			}
		}
	}

	if (bAnimationDependencyChanged && nullptr == pPatternShakes)
	{
		Status =
			"Stage mutation rejected before the typed draft changed: the Pattern Shake dependency source is unavailable.";
		return false;
	}

	if (bAnimationDependencyChanged)
	{
		for (const Client::VALTAN_PATTERN_SHAKE_CUE& Cue : pPatternShakes->Cues)
		{
			// 판단 2. 이번 순회가 찾는 패턴 ID는 BaselinePattern다. Cue.strPatternId가 다른 항목에는 같은 처리를 적용하지 않는다.
			if (Cue.strPatternId != BaselinePattern.strPatternId || Cue.strStageId != BaselineStage.strStageId)
			{
				continue;
			}

			if (Cue.strActionId != BaselineStage.strActionId || Cue.strActionId != CandidateStage.strActionId)
			{
				Status =
					"Stage mutation rejected before the typed draft changed: Pattern Shake row no longer resolves the exact Pattern/Stage/action tuple: " +
					Cue.strOccurrenceId + ".";
				return false;
			}

			const auto FindOccurrence = [&Cue](const Client::VALTAN_STAGE_VIEW& Stage)
			{
				return std::find_if(
					Stage.ClipOccurrences.begin(),
					Stage.ClipOccurrences.end(),
					[&Cue](const Client::VALTAN_CLIP_OCCURRENCE_VIEW& Clip)
					{
						return Clip.strClipOccurrenceId == Cue.strClipOccurrenceId;
					});
			};
			const size_t iBaselineCount = static_cast<size_t>(std::count_if(
				BaselineStage.ClipOccurrences.begin(),
				BaselineStage.ClipOccurrences.end(),
				[&Cue](const Client::VALTAN_CLIP_OCCURRENCE_VIEW& Clip)
				{
					return Clip.strClipOccurrenceId == Cue.strClipOccurrenceId;
				}));
			const size_t iCandidateCount = static_cast<size_t>(std::count_if(
				CandidateStage.ClipOccurrences.begin(),
				CandidateStage.ClipOccurrences.end(),
				[&Cue](const Client::VALTAN_CLIP_OCCURRENCE_VIEW& Clip)
				{
					return Clip.strClipOccurrenceId == Cue.strClipOccurrenceId;
				}));
			const auto BaselineClip = FindOccurrence(BaselineStage);
			const auto CandidateClip = FindOccurrence(CandidateStage);

			if (1u != iBaselineCount || 1u != iCandidateCount || BaselineStage.ClipOccurrences.end() == BaselineClip ||
				CandidateStage.ClipOccurrences.end() == CandidateClip)
			{
				Status =
					"Stage mutation rejected before the typed draft changed: Pattern Shake row would dangle; retarget or remove it explicitly before replacing its clip occurrence: " +
					Cue.strOccurrenceId + ".";
				return false;
			}

			if (BaselineClip->strClipName != CandidateClip->strClipName &&
				"PROJECT_AUTHORED" != CandidateClip->strMappingBasis)
			{
				Status =
					"Stage mutation rejected before the typed draft changed: Pattern Shake-qualified clipOccurrenceId can change its resource only through an explicit PROJECT_AUTHORED slot replacement: " +
					Cue.strClipOccurrenceId + ".";
				return false;
			}

			if (!ValidateClipSourceDependencyWindow(
					CandidateStage,
					Cue.strClipOccurrenceId,
					Cue.iStartMs,
					false,
					0u,
					Client::VALTAN_PATTERN_SHAKE_REPEAT_POLICY::EACH_LOOP == Cue.eRepeatPolicy,
					"Pattern Shake occurrence " + Cue.strOccurrenceId,
					Status))
			{
				Status = "Stage mutation rejected before the typed draft changed: " + Status;
				return false;
			}
		}
	}

	if (bValidateOnly)
	{
		Status = "Validated native Animation, Effect, Sound, and Shake dependencies without mutating the Stage draft.";
		return true;
	}

	if (0u != iSourceActionId)
	{
		return pBalanceTool->Set_ValtanStageSequenceDraft(
			BaselinePattern.strPatternId,
			BaselineStage.strStageId,
			iSourceActionId,
			iSourceSequenceIndex,
			Draft,
			Status);
	}

	return pBalanceTool->Set_ValtanStageDraft(BaselinePattern.strPatternId, BaselineStage.strStageId, Draft, Status);
}

// 직접 호출 · CValtanActionWorkbench::Render_Preview(ValtanActionWorkbench_Preview.cpp)
// ePath의 Client::VALTAN_PATTERN_PREVIEW_PATH::NORMAL 분기는 "Normal / Timeout"로 대응한다. 별도 분기가 없는 값은 "Invalid"를 반환한다.
const char* PreviewPathLabel(const Client::VALTAN_PATTERN_PREVIEW_PATH ePath)
{
	switch (ePath)
	{
	case Client::VALTAN_PATTERN_PREVIEW_PATH::NORMAL:
		return "Normal / Timeout";
	case Client::VALTAN_PATTERN_PREVIEW_PATH::COUNTER_GROGGY:
		return "Counter Hit -> Groggy";
	case Client::VALTAN_PATTERN_PREVIEW_PATH::WALL_GROGGY:
		return "Wall Contact -> Groggy";
	case Client::VALTAN_PATTERN_PREVIEW_PATH::PART_BREAK:
		return "Wall Contact -> Part Break";
	case Client::VALTAN_PATTERN_PREVIEW_PATH::CAPTURE_SUCCESS:
		return "Capture Success -> Throw";
	default:
		return "Invalid";
	}
}
NS_END

NS_BEGIN(Client)

void CValtanActionWorkbench::Set_AuthoringCommands(ISequencerAuthoringCommands& commands)
{
	m_CameraPanel.pAuthoring = &commands;
}

// 발탄 워크벤치의 패턴·미리보기·시퀀서 창을 열어 현재 편집 작업을 시작한다.
bool_t CValtanActionWorkbench::Open_Valtan()
{
	m_bPatternsWindowVisible = true;
	m_bPreviewWindowVisible = true;
	m_bSequencerWindowVisible = true;
	m_bDetailsWindowVisible = true;
	m_bResourcesWindowVisible = true;

	if (!m_bLoadAttempted || !Can_MutateValtanView(m_eAdmission))
	{
		return Reload_Canonical();
	}

	return true;
}

void CValtanActionWorkbench::Set_EnvironmentResources(vector<string> profiles, vector<string> lights)
{
	m_SceneProfileResourceIds = std::move(profiles);
	m_LightResourceIds = std::move(lights);
}

bool_t CValtanActionWorkbench::Ensure_CanonicalLoaded(string& strOutStatus)
{
	// 판단 1. 이미 읽은 원본이라도 현재 편집 권한이 유효해야 재사용한다. 읽기 전용 제품 화면이나 실패한 읽기를 편집
	// 가능한 원본으로 취급하지 않는다.
	if (m_bLoadAttempted && Can_MutateValtanView(m_eAdmission))
	{
		return true;
	}

	if (!Reload_Canonical())
	{
		strOutStatus = m_strStatus;
		return false;
	}

	return true;
}

// 워크벤치가 제공하는 발탄 패턴들에서 유효한 패턴 ID 목록을 수집해 반환한다.
vector<string> CValtanActionWorkbench::Get_PatternIds() const
{
	vector<string> Ids;

	for (const VALTAN_PATTERN_VIEW* const pPattern : Collect_Patterns())
	{
		Ids.push_back(pPattern->strPatternId);
	}

	return Ids;
}

// 저장·게시 작업의 편집 제한을 확인한 뒤 stable ID로 새 패턴을 선택한다.
bool_t CValtanActionWorkbench::Select_PatternById(const string& strPatternId, string& strOutStatus)
{
	if (nullptr != m_pBalanceTool &&
		(m_pBalanceTool->Is_ValtanSaveJobBlockingAuthoring() || m_pBalanceTool->Is_ServerRuntimeSetPublishRunning()))
	{
		strOutStatus = "Pattern selection is blocked until the exact Save/publish receipt is terminal.";
		return false;
	}

	if (!Ensure_CanonicalLoaded(strOutStatus))
	{
		return false;
	}

	const VALTAN_PATTERN_VIEW* const pPattern = Find_PatternById(strPatternId);

	// 판단 1. pPattern의 멤버 strPatternId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pPattern)
	{
		strOutStatus = "Pattern is not in the playable Composition inventory: " + strPatternId;
		return false;
	}

	if (pPattern->strPatternId != m_strSelectedPatternId)
	{
		bool_t bAuthoringDirty = false;
		string Revision;
		string AuthoringStatus;

		// 판단 2. m_pBalanceTool의 참조를 얻은 경우에만 멤버 Get_ValtanAuthoringState에 접근한다.
		if (nullptr != m_pBalanceTool)
		{
			(void)m_pBalanceTool->Get_ValtanAuthoringState(Revision, bAuthoringDirty, AuthoringStatus);
		}

		string SoundStatus;

		if (bAuthoringDirty || Is_PatternSoundDraftDirty(SoundStatus) || m_CombatObjectSounds.bDraftDirty ||
			CEffectV2Catalog::Get().Has_BossValtanBindingDraft())
		{
			strOutStatus =
				"Save or discard the Composition draft in the Workbench before selecting another Pattern from the Sequencer.";
			return false;
		}

		Select_Pattern(*pPattern);
	}

	return Ensure_SelectedTimeline(strOutStatus);
}

// 현재 선택한 패턴 정의를 찾아 그 타임라인을 표시할 준비를 한다.
bool_t CValtanActionWorkbench::Ensure_SelectedTimeline(string& strOutStatus)
{
	const VALTAN_PATTERN_VIEW* const pPattern = Find_PatternById(m_strSelectedPatternId);

	if (nullptr == pPattern)
	{
		strOutStatus = "No Composition Pattern is selected.";
		return false;
	}

	Ensure_TimelineCache(pPattern);

	return true;
}

void CValtanActionWorkbench::On_LevelChanged()
{
	m_PendingLocalPreview.reset();
	m_bWorkbenchBossLoadAttempted = false;
	m_PendingResourceAppend.reset();
	m_PendingCompositionPaste.reset();
	/* canonical 데이터는 Level 전환 뒤에도 남지만 모델 자세와 Server occurrence는 같은 수명을 갖지 않는다.
	   의미상의 선택 ID는 보존하고 preview 상태는 다시 조회한다. */
	m_iPlayheadMs = 0u;
}

// Browser 표시를 위해 저작 관리 Pattern의 포인터 목록만 만든 뒤 phase·gimmick·ID 순으로 안정 정렬한다.
// 원본 Pattern vector는 재배치하지 않는다. 반환 포인터는 canonical 저장소가 교체되기 전까지만 유효하다.
vector<const Client::VALTAN_PATTERN_VIEW*> CValtanActionWorkbench::Collect_Patterns() const
{
	vector<const VALTAN_PATTERN_VIEW*> Patterns;
	Patterns.reserve(m_CanonicalView.Get_PatternCount());

	// 판단 1. Patterns에 넣을 값은 m_CanonicalView.Gimmicks의 각 항목에서 가져온다.
	for (const VALTAN_PATTERN_VIEW& Pattern : m_CanonicalView.Gimmicks)
	{
		if (Pattern.bAuthoringMasterManaged)
		{
			Patterns.push_back(&Pattern);
		}
	}

	for (const VALTAN_PATTERN_VIEW& Pattern : m_CanonicalView.Rotation)
	{
		if (Pattern.bAuthoringMasterManaged)
		{
			Patterns.push_back(&Pattern);
		}
	}

	std::stable_sort(
		Patterns.begin(),
		Patterns.end(),
		[](const VALTAN_PATTERN_VIEW* const pLeft, const VALTAN_PATTERN_VIEW* const pRight)
		{
			if (pLeft->iMinimumPhase != pRight->iMinimumPhase)
			{
				return pLeft->iMinimumPhase < pRight->iMinimumPhase;
			}

			if (pLeft->Is_Gimmick() != pRight->Is_Gimmick())
			{
				return pLeft->Is_Gimmick() > pRight->Is_Gimmick();
			}

			return pLeft->strPatternId < pRight->strPatternId;
		});

	return Patterns;
}

// 호출 위치 · CValtanActionWorkbench::Reload_Canonical
void CValtanActionWorkbench::Reload_SemanticValtanEffects(const bool_t bReloadCatalog)
{
	m_bSemanticValtanEffectLoadAttempted = true;

	if (bReloadCatalog || !m_bCinematicEffectLibraryLoadAttempted)
	{
		m_bCinematicEffectLibraryLoadAttempted = true;

		if (Load_ValtanCinematicEffectLibrary(m_CinematicEffectLibrary, m_strCinematicEffectLibraryStatus))
		{
			m_strCinematicEffectLibraryStatus.clear();
		}
	}

	const auto previousV1Ids = m_SemanticValtanEffectAssetIds;

	m_SemanticValtanEffectAssetIds.clear();
	m_FilteredEffectAssetIndices.clear();
	m_FilteredEffectV2DocumentIndices.clear();
	m_FilteredEffectV2GroupIndices.clear();
	m_bEffectFilterDirty = true;

	// 판단 1. m_SemanticValtanEffectAssetIds에 넣을 값은 CEffectCatalog::Get_EffectAssetIds()의 각 항목에서 가져온다.
	for (const string& EffectAssetId : CEffectCatalog::Get_EffectAssetIds())
	{
		if (CEffectCatalog::Is_DirectAuthoredDocument(EffectAssetId))
		{
			m_SemanticValtanEffectAssetIds.push_back(EffectAssetId);
		}
	}

	std::sort(m_SemanticValtanEffectAssetIds.begin(), m_SemanticValtanEffectAssetIds.end());
	m_SemanticValtanEffectAssetIds.erase(
		std::unique(m_SemanticValtanEffectAssetIds.begin(), m_SemanticValtanEffectAssetIds.end()),
		m_SemanticValtanEffectAssetIds.end());

	// 목록을 갱신할 때 저장된 작은 header와 category 정보만 읽는다.
	// resource 목록을 매 프레임 그리거나 필터링할 때 전체 Effect 내용을 읽지 않는다.
	VALTAN_FULL_RESTORE_CLIP_INDEX restoreClips;
	string restoreStatus;
	const bool restoreReady = CValtanPatternTree::Load_FullRestoreSourceClips(
		CProjectDataRoot::Resolve("Effects/ValtanFullRestoreAnimations.json"),
		restoreClips,
		restoreStatus);
	vector<CEffectAuthoringResourceTree::RESOURCE> inventory, organization;
	string inventoryStatus, organizationStatus;
	const bool inventoryReady = CEffectAuthoringResourceTree::Read_V1Inventory(inventory, inventoryStatus);
	const bool organizationReady = CEffectAuthoringResourceTree::Read_V1Organization(organization, organizationStatus);

	// 판단 2. All Effects와 같은 실제 파일 목록을 사용한다. Catalog 등록 여부는 목록 필터가 아닌
	// 각 Open/Preview/Append 소비자가 실행 시 확인한다.
	if (inventoryReady)
	{
		// 판단 2-1. m_SemanticValtanEffectAssetIds에 넣을 값은 inventory의 각 항목에서 가져온다.
		for (const auto& row : inventory)
		{
			m_SemanticValtanEffectAssetIds.push_back(row.strAssetId);
		}
	}
	else
	{
		m_SemanticValtanEffectAssetIds.insert(
			m_SemanticValtanEffectAssetIds.end(),
			previousV1Ids.begin(),
			previousV1Ids.end());
	}

	for (const auto& group : m_CinematicEffectLibrary.Groups)
	{
		for (const auto& effect : group.Effects)
		{
			if (effect.Key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT)
			{
				m_SemanticValtanEffectAssetIds.push_back(effect.Key.strStableId);
			}
		}
	}

	std::sort(m_SemanticValtanEffectAssetIds.begin(), m_SemanticValtanEffectAssetIds.end());
	m_SemanticValtanEffectAssetIds.erase(
		std::unique(m_SemanticValtanEffectAssetIds.begin(), m_SemanticValtanEffectAssetIds.end()),
		m_SemanticValtanEffectAssetIds.end());

	auto labels = m_EffectResourceLabels;

	for (const auto& id : m_SemanticValtanEffectAssetIds)
	{
		auto& label = labels[id];

		if (inventoryReady)
		{
			label.displayName = id;
			label.categories.clear();
			label.status.clear();
		}

		if (label.displayName.empty())
		{
			label.displayName = id;
		}
	}

	if (inventoryReady)
	{
		for (const auto& row : inventory)
		{
			if (auto entry = labels.find(row.strAssetId); entry != labels.end())
			{
				if (!row.strDisplayName.empty())
				{
					entry->second.displayName = row.strDisplayName;
				}

				entry->second.status = row.strStatus;
			}
		}
	}

	if (organizationReady)
	{
		for (const auto& row : organization)
		{
			if (auto entry = labels.find(row.strAssetId); entry != labels.end())
			{
				if (!row.strDisplayName.empty())
				{
					entry->second.displayName = row.strDisplayName;
				}

				entry->second.categories = row.CategoryPath;
			}
		}
	}

	// 판단 3. m_SemanticValtanEffectAssetIds에서 id에 대응하는 항목을 찾기 위해 id를 하나씩 대조한다.
	for (const auto& id : m_SemanticValtanEffectAssetIds)
	{
		auto& label = labels[id];
		const bool valtan = id.starts_with("effect.valtan.");

		if (restoreReady)
		{
			label.fullRestore = restoreClips.contains(id);
		}

		const bool restored = valtan && label.fullRestore;
		label.searchText = "V1 " + id + " " + label.displayName;
		label.patternCategories.clear();
		string patternName;
		size_t patternCount = 0u;
		bool combatObject = false;
		const auto joinPattern = [&](const VALTAN_PATTERN_VIEW& pattern)
		{
			const bool restoreMatch =
				restored && restoreReady && CValtanPatternTree::Matches_FullRestoreSource(pattern, id, restoreClips);
			bool productMatch = false;
			bool objectMatch = false;

			for (const auto& stage : pattern.Stages)
			{
				for (const auto& cue : stage.ProductCues)
				{
					if (cue.strEffectAssetId == id || cue.strV1EffectAssetId == id)
					{
						productMatch = true;
					}
				}

				for (const auto& object : stage.CombatObjectEffects)
				{
					if (object.strEffectAssetId == id)
					{
						objectMatch = true;
						combatObject = true;
					}
				}
			}

			if (!restoreMatch && !productMatch && !objectMatch)
			{
				return;
			}

			++patternCount;
			label.searchText += " " + pattern.strPatternId + " " + pattern.strDisplayName;

			const auto name = pattern.strDisplayName.empty() ? pattern.strPatternId : pattern.strDisplayName;

			if (patternName.empty())
			{
				patternName = name;
			}

			if (restoreMatch)
			{
				label.patternCategories.push_back({"Patterns", name, "Full Restore"});
			}

			if (productMatch || objectMatch)
			{
				label.patternCategories.push_back({"Patterns", name, "Product"});
			}
		};

		for (const auto& pattern : m_CanonicalView.Gimmicks)
		{
			joinPattern(pattern);
		}

		for (const auto& pattern : m_CanonicalView.Rotation)
		{
			joinPattern(pattern);
		}

		bool independent = false;

		for (const auto& row : m_CanonicalView.IndependentEffects)
		{
			if (row.strEffectAssetId == id)
			{
				independent = true;
				label.searchText += " " + row.strDisplayName + " " + row.strOwnerPatternId;
			}
		}

		if (valtan)
		{
			if (independent || combatObject || patternCount > 1u)
			{
				label.categories = {"Common", combatObject ? "Combat Objects" : restored ? "Full Restore" : "Effects"};
			}
			else if (patternCount == 1u)
			{
				label.categories = {"Patterns", patternName, restored ? "Full Restore" : "Product"};
			}
			// 판단 3-1. label.categories에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
			else if (!label.categories.empty())
			{
				if (label.categories.front() == "Valtan")
				{
					label.categories.erase(label.categories.begin());
				}

				if (label.categories.empty())
				{
					label.categories = {"Library", "Saved Effects"};
				}
			}
			else
			{
				label.categories = {"Library", restored ? "Full Restore" : "Saved Effects"};
			}

			if (const auto source = restoreClips.find(id); source != restoreClips.end())
			{
				for (const auto& clip : source->second)
				{
					label.searchText += " " + clip.strClipName;
				}
			}
		}
		else if (label.categories.empty())
		{
			label.categories = {"Other Effects"};
		}

		// 현재 Product binding이 없어도 재사용 가능한 원본 본문을 목록에서 찾을 수 있게 한다.
		if (id == "effect.valtan.source.fx_mn_rpbf_00_n.par_n_rpbf_dash_01_1" ||
			id == "effect.valtan.source.fx_mn_rpbf_00_s.par_s_rpbf_dash_01_1")
		{
			label.searchText += " VALTAN_DASH_CHARGE dash-charge";

			const auto joinSourceLibrary = [&](const VALTAN_PATTERN_VIEW& pattern)
			{
				if (pattern.strPatternId != "VALTAN_DASH_CHARGE")
				{
					return;
				}

				const auto name = pattern.strDisplayName.empty() ? pattern.strPatternId : pattern.strDisplayName;
				label.patternCategories.push_back({"Patterns", name, "Source Library"});
				label.searchText += " " + name;
			};

			for (const auto& pattern : m_CanonicalView.Gimmicks)
			{
				joinSourceLibrary(pattern);
			}

			for (const auto& pattern : m_CanonicalView.Rotation)
			{
				joinSourceLibrary(pattern);
			}
		}

		bool firstCinematic = true;

		// 판단 3-2. m_CinematicEffectLibrary.Groups에서 id에 대응하는 항목을 찾기 위해 group를 하나씩 대조한다.
		for (const auto& group : m_CinematicEffectLibrary.Groups)
		{
			if (std::none_of(
					group.Effects.begin(),
					group.Effects.end(),
					[&](const auto& effect)
					{
						return effect.Key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT &&
							   effect.Key.strStableId == id;
					}))
			{
				continue;
			}

			const vector<string> path{"Cinematics", group.strDisplayName};
			label.patternCategories.push_back(path);

			if (firstCinematic && patternCount == 0u && !independent && !combatObject)
			{
				label.categories = path;
			}

			firstCinematic = false;
			label.searchText += " " + group.strSequenceId + " " + group.strSourceDisplayName + " " + group.strPatternId;

			for (const auto& pattern : m_CanonicalView.Gimmicks)
			{
				if (pattern.strPatternId == group.strPatternId)
				{
					label.searchText += " " + pattern.strDisplayName;
				}
			}

			label.status += (label.status.empty() ? "" : " | ") + string("Cinematic: ") + group.strDisplayName;
		}

		for (const auto& category : label.categories)
		{
			label.searchText += " " + category;
		}

		for (const auto& path : label.patternCategories)
		{
			for (const auto& category : path)
			{
				label.searchText += " " + category;
			}
		}
	}

	m_EffectResourceLabels = std::move(labels);

	string V2Status;
	const bool_t bV2Reloaded = !bReloadCatalog || CEffectV2Catalog::Get().Reload_BossValtan(V2Status);

	const shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> pV2Snapshot = CEffectV2Catalog::Get().Get_Snapshot();

	if (nullptr != pV2Snapshot && pV2Snapshot->Is_Ready())
	{
		m_EffectV2DocumentIds.clear();
		m_EffectV2DocumentTypes.clear();
		m_EffectV2GroupIds.clear();
		m_EffectV2DocumentIds.reserve(pV2Snapshot->Get_Documents().size());
		m_EffectV2DocumentTypes.reserve(pV2Snapshot->Get_Documents().size());

		for (const EFFECT_V2_DOCUMENT& Document : pV2Snapshot->Get_Documents())
		{
			m_EffectV2DocumentIds.push_back(Document.strEffectId);
			Describe_EffectV2Resource(*pV2Snapshot, Document.strEffectId, Document.strDisplayName);
			m_EffectV2DocumentTypes.push_back(static_cast<int32_t>(Document.eType));
		}

		m_EffectV2GroupIds.reserve(pV2Snapshot->Get_Groups().size());

		for (const EFFECT_V2_GROUP& Group : pV2Snapshot->Get_Groups())
		{
			m_EffectV2GroupIds.push_back(Group.strGroupId);
			Describe_EffectV2Resource(*pV2Snapshot, Group.strGroupId, Group.strDisplayName);
		}

		m_iEffectV2CatalogRevision = pV2Snapshot->Get_Revision();
	}
	else
	{
		m_EffectV2DocumentIds.clear();
		m_EffectV2DocumentTypes.clear();
		m_EffectV2GroupIds.clear();
		m_iEffectV2CatalogRevision = 0u;
	}

	vector<EFFECT_V2_RESOURCE_SUMMARY> typedInventory;
	string typedInventoryStatus;
	const bool typedInventoryReady = CEffectV2Catalog::Get().Read_Inventory(typedInventory, typedInventoryStatus);

	if (typedInventoryReady)
	{
		for (const auto& row : typedInventory)
		{
			auto& ids = EFFECT_V2_RESOURCE_KIND::GROUP == row.eKind ? m_EffectV2GroupIds : m_EffectV2DocumentIds;

			if (ids.end() == std::find(ids.begin(), ids.end(), row.strResourceId))
			{
				ids.push_back(row.strResourceId);

				if (EFFECT_V2_RESOURCE_KIND::LEAF == row.eKind)
				{
					m_EffectV2DocumentTypes.push_back(static_cast<int32_t>(EFFECT_V2_TYPE::END));
				}

				auto& label = m_EffectResourceLabels[row.strResourceId];
				label.categories = {
					row.strResourceId.starts_with("boss.valtan.") ? "Library" : "Other Effects",
					"Saved Effects"};
				label.patternCategories.clear();
			}

			auto& label = m_EffectResourceLabels[row.strResourceId];
			label.displayName = row.strDisplayName.empty() ? row.strResourceId : row.strDisplayName;
			label.searchText += " V2 " + row.strResourceId + " " + label.displayName + " " + row.strCategory;
			label.status = row.strStatus;
		}
	}

	unordered_map<string, string> friendlySavedNames;

	for (const auto& row : inventory)
	{
		friendlySavedNames[row.strAssetId] = row.strDisplayName;
	}

	for (const auto& row : typedInventory)
	{
		friendlySavedNames[row.strResourceId] = row.strDisplayName;
	}

	CValtanPatternTree::Build_EffectResourceDisplayLabels(m_CanonicalView, friendlySavedNames, restoreClips);

	for (auto& [id, label] : m_EffectResourceLabels)
	{
		label.displayName =
			CValtanPatternTree::Describe_EffectResource(m_CanonicalView, id, label.displayName, restoreClips);
		label.searchText += " " + label.displayName;
	}

	m_strEffectCatalogStatus = "V1 authored " + std::to_string(m_SemanticValtanEffectAssetIds.size()) +
							   " | BOSS_VALTAN V2 group " + std::to_string(m_EffectV2GroupIds.size()) +
							   " | advanced leaf " + std::to_string(m_EffectV2DocumentIds.size());

	if (!bV2Reloaded && !V2Status.empty())
	{
		m_strEffectCatalogStatus += " | V2 reload preserved previous snapshot: " + V2Status;
	}

	if (!m_strCinematicEffectLibraryStatus.empty())
	{
		m_strEffectCatalogStatus += " | " + m_strCinematicEffectLibraryStatus;
	}

	if (!restoreReady)
	{
		m_strEffectCatalogStatus += " | Full Restore: " + restoreStatus;
	}

	if (!inventoryReady)
	{
		m_strEffectCatalogStatus += " | Saved names: " + inventoryStatus;
	}

	if (!organizationReady)
	{
		m_strEffectCatalogStatus += " | Categories: " + organizationStatus;
	}

	if (!typedInventoryReady)
	{
		m_strEffectCatalogStatus += " | V2 inventory: " + typedInventoryStatus;
	}

	bool_t bSelectedExists = m_strEffectAddAssetId.empty();

	if (!bSelectedExists)
	{
		const vector<string>* pOwner = nullptr;

		switch (m_eEffectAddResourceKind)
		{
		case EFFECT_RESOURCE_KIND::V1_PATTERN:
			pOwner = &m_SemanticValtanEffectAssetIds;
			break;
		case EFFECT_RESOURCE_KIND::V2_LEAF:
			pOwner = &m_EffectV2DocumentIds;
			break;
		case EFFECT_RESOURCE_KIND::V2_GROUP:
			pOwner = &m_EffectV2GroupIds;
			break;
		default:
			break;
		}

		bSelectedExists =
			nullptr != pOwner && pOwner->end() != std::find(pOwner->begin(), pOwner->end(), m_strEffectAddAssetId);
	}

	if (!bSelectedExists)
	{
		m_strEffectAddAssetId.clear();
	}

	Invalidate_TimelineCache();
}

void CValtanActionWorkbench::Describe_EffectV2Resource(
	const EFFECT_V2_CATALOG_SNAPSHOT& snapshot, const string& id, const string& name)
{
	auto& label = m_EffectResourceLabels[id];
	label.displayName = name.empty() ? id : name;
	label.searchText = "V2 " + id + " " + name;
	label.status.clear();
	label.patternCategories.clear();
	size_t patternCount = 0u;
	bool combatObject = false;
	string patternName;

	for (const auto* patterns : {&m_CanonicalView.Gimmicks, &m_CanonicalView.Rotation})
	{
		// 판단 1. *patterns에서 id에 대응하는 항목을 찾기 위해 pattern를 하나씩 대조한다.
		for (const auto& pattern : *patterns)
		{
			bool used = std::any_of(
				snapshot.Get_BossValtanBindings().begin(),
				snapshot.Get_BossValtanBindings().end(),
				// 람다 사유: (1) 현재 읽기 사본에서 해당 행의 식별자 또는 표시 조건을 검사한다.
				[&](const auto& row)
				{
					return row.strResourceId == id && row.strPatternId == pattern.strPatternId;
				});

			for (const auto& stage : pattern.Stages)
			{
				for (const auto& object : stage.CombatObjectEffects)
				{
					if (object.strEffectV2GroupId == id)
					{
						used = true;
						combatObject = true;
					}
				}
			}

			if (used)
			{
				++patternCount;
				label.searchText += " " + pattern.strPatternId + " " + pattern.strDisplayName;

				const auto name = pattern.strDisplayName.empty() ? pattern.strPatternId : pattern.strDisplayName;

				if (patternName.empty())
				{
					patternName = name;
				}

				label.patternCategories.push_back({"Patterns", name, "Product"});
			}
		}
	}

	if (!id.starts_with("boss.valtan."))
	{
		label.categories = {"Other Effects"};
	}
	else if (combatObject || patternCount > 1u)
	{
		label.categories = {"Common", combatObject ? "Combat Objects" : "Effects"};
	}
	else if (patternCount == 1u)
	{
		label.categories = {"Patterns", patternName, "Product"};
	}
	else
	{
		label.categories = {"Library", "Saved Effects"};
	}

	for (const auto& category : label.categories)
	{
		label.searchText += " " + category;
	}
}

// 이전 선택 항목의 이펙트 큐 초안과 편집용 식별자를 비운다.
void CValtanActionWorkbench::Reset_EffectCueEditor()
{
	m_strEffectEditIdentity.clear();
	m_EffectCueEditDraft = {};
	m_strEffectAddClipOccurrenceId.clear();
}

// 호출 위치 · CValtanActionWorkbench::Render_PatternsPane
// m_eAdmission의 VALTAN_VIEW_ADMISSION::UNLOADED 분기는 "NOT LOADED"로 대응한다. 별도 분기가 없는 값은 "INVALID"를 반환한다.
const char_t* CValtanActionWorkbench::Admission_Label() const
{
	// 판단 1. m_eAdmission의 각 값에 대응하는 문자열을 여기서 선택한다. VALTAN_VIEW_ADMISSION::UNLOADED에는 "NOT LOADED"이
	// 대응한다.
	switch (m_eAdmission)
	{
	case VALTAN_VIEW_ADMISSION::UNLOADED:
		return "NOT LOADED";
	case VALTAN_VIEW_ADMISSION::ADMITTED:
		return "ADMITTED";
	case VALTAN_VIEW_ADMISSION::STALE_PRESERVED:
		return "STALE PRESERVED / READ ONLY";
	case VALTAN_VIEW_ADMISSION::REJECTED:
		return "REJECTED";
	default:
		return "INVALID";
	}
}

// 직접 호출 · CValtanActionWorkbench::Render_Details(ValtanActionWorkbench_Details.cpp)
// eOwner의 DETAIL_OWNER::PATTERN 분기는 "Pattern Root / Flow"로 대응한다. 별도 분기가 없는 값은 "Unknown"를 반환한다.
const char_t* CValtanActionWorkbench::Owner_Label(const DETAIL_OWNER eOwner)
{
	// 판단 1. eOwner의 각 값에 대응하는 문자열을 여기서 선택한다. DETAIL_OWNER::PATTERN에는 "Pattern Root / Flow"이 대응한다.
	switch (eOwner)
	{
	case DETAIL_OWNER::PATTERN:
		return "Pattern Root / Flow";
	case DETAIL_OWNER::GAMEPLAY_STAGE:
		return "Gameplay / Logic / Collider";
	case DETAIL_OWNER::ANIMATION:
		return "Animation Sequence";
	case DETAIL_OWNER::EFFECT:
		return "Effect";
	case DETAIL_OWNER::SOUND:
		return "Sound";
	case DETAIL_OWNER::CAMERA:
		return "Camera / Light";
	case DETAIL_OWNER::WORLD:
		return "World";
	case DETAIL_OWNER::SCENE_PROFILE:
		return "Scene Profile";
	case DETAIL_OWNER::LIGHT:
		return "Light";
	case DETAIL_OWNER::COMBAT_OBJECT:
		return "Combat Object";
	default:
		return "Unknown";
	}
}

// 직접 호출 · CValtanActionWorkbench::Render_LaneAuthoringButtons(ValtanActionWorkbench_TimelinePanel.cpp)
// eLane의 TIMELINE_LANE::STAGE 분기는 "Stages"로 대응한다. 별도 분기가 없는 값은 "Invalid"를 반환한다.
const char_t* CValtanActionWorkbench::Lane_Label(const TIMELINE_LANE eLane)
{
	// 판단 1. eLane의 각 값에 대응하는 문자열을 여기서 선택한다. TIMELINE_LANE::STAGE에는 "Stages"이 대응한다.
	switch (eLane)
	{
	case TIMELINE_LANE::STAGE:
		return "Stages";
	case TIMELINE_LANE::ANIMATION:
		return "Animation";
	case TIMELINE_LANE::EFFECT:
		return "Effect";
	case TIMELINE_LANE::SOUND:
		return "Sound";
	case TIMELINE_LANE::LOGIC:
		return "Logic";
	case TIMELINE_LANE::COLLIDER:
		return "Collider";
	case TIMELINE_LANE::CAMERA:
		return "Camera";
	case TIMELINE_LANE::WORLD:
		return "World";
	case TIMELINE_LANE::SUMMON:
		return "Summon";
	case TIMELINE_LANE::SCENE_PROFILE:
		return "Scene Profile";
	case TIMELINE_LANE::LIGHT:
		return "Light";
	default:
		return "Invalid";
	}
}

vector<const VALTAN_PATTERN_VIEW*> CValtanActionWorkbench::
	Collect_CanonicalPatternsForDependencyValidation() const
{
	/* Sound 종속 검증은 Browser의 bAuthoringMasterManaged 필터와 달리 전체 canonical 목록을 모은다.
	   호환 행의 track도 검사 대상에 포함하며 Server Complete Play 허용 여부와는 구분한다. */
	vector<const VALTAN_PATTERN_VIEW*> Patterns;
	Patterns.reserve(m_CanonicalView.Get_PatternCount());

	// 판단 1. Patterns에 넣을 값은 m_CanonicalView.Gimmicks의 각 항목에서 가져온다.
	for (const VALTAN_PATTERN_VIEW& Pattern : m_CanonicalView.Gimmicks)
	{
		Patterns.push_back(&Pattern);
	}

	for (const VALTAN_PATTERN_VIEW& Pattern : m_CanonicalView.Rotation)
	{
		Patterns.push_back(&Pattern);
	}

	return Patterns;
}

// 원본 시퀀스 소유자 조회 캐시를 비우고 세대를 무효화해 다음 조회에서 다시 구성하도록 한다.
void CValtanActionWorkbench::Invalidate_SourceSequenceOwnerIndex()
{
	m_SourceSequenceOwnerIndex.clear();
	m_iSourceSequenceOwnerIndexGeneration = ~uint64_t{0u};
	m_AnimationPanel.sourceServerPatternId.clear();
}

Client::SEQUENCER_BOX_VIEW<Client::CValtanActionWorkbench::DETAIL_OWNER> CValtanActionWorkbench::Read_SelectedBox()
	const noexcept
{
	return {m_eDetailOwner, m_strSelectedStableId, m_strSelectedPatternId, m_strSelectedStageId};
}

// 저장 작업과 미저장 draft를 확인한 뒤 canonical 읽기 승인을 얻고 임시 view를 준비한다.
// 로드 실패는 이전 표시를 보존하되 변경 승인을 제한한다. 표시 성공과 source 편집 가능·Server Product 재생 가능은 서로 다른 판정이다.
// 호출 위치 · CValtanActionWorkbench::Open_Valtan
bool_t CValtanActionWorkbench::Reload_Canonical(const bool_t bReuseCommittedSource)
{
	// Engine::CProfilerScope reloadScope(
	// CGameInstance::Get().Get_Profiler(), "Tool.Composition.ReloadCanonical");
	if (nullptr != m_pBalanceTool &&
		(m_pBalanceTool->Is_ValtanSaveJobBlockingAuthoring() || m_pBalanceTool->Is_ServerRuntimeSetPublishRunning()))
	{
		m_strStatus =
			"Canonical reload blocked until the exact Save/publish receipt is terminal; the current snapshot was preserved.";
		return false;
	}

	m_bLoadAttempted = true;
	m_bCanonicalReloadRetryPending = false;
	Invalidate_EffectivePatternCache();

	if (m_CombatObjectSounds.bDraftDirty)
	{
		m_strStatus = "Canonical reload blocked: save or explicitly discard the unsaved Object Sound draft.";
		return false;
	}

	string SoundDraftStatus;

	if (Is_PatternSoundDraftDirty(SoundDraftStatus))
	{
		m_strStatus =
			"Canonical reload blocked: save or explicitly discard the unsaved Pattern Sound owner draft before changing its dependency generation. " +
			SoundDraftStatus;
		return false;
	}

	string AuthoringRevision;
	string CanonicalSourceRevision;
	bool_t bAuthoringDirty = false;
	const bool_t bBalanceDraftDirty = nullptr != m_pBalanceTool && m_pBalanceTool->Is_ValtanDraftDirty();
	const bool_t bHasDisplaySnapshot = 0u != m_CanonicalView.Get_PatternCount();

	if (bBalanceDraftDirty && bHasDisplaySnapshot)
	{
		m_strStatus =
			"Canonical reload skipped because the admitted effective authoring draft has unsaved changes. Save it first; the current admitted draft and read-only Product display were preserved.";
		return false;
	}

	CValtanCanonicalProductReadAdmission CanonicalAdmission;
	VALTAN_CANONICAL_READ_DIAGNOSTIC CanonicalDiagnostic;

	// 판단 1. CValtanPatternTree::Load_WhileAdmitted도 CanonicalDiagnostic를 사용하므로 먼저 Acquire의 결과를 확인한다. 이
	// 경우에는 false를 반환한다.
	if (!CanonicalAdmission.Acquire(CanonicalDiagnostic))
	{
		const bool_t bPreserved = 0u != m_CanonicalView.Get_PatternCount();

		m_bCanonicalReloadRetryPending = CanonicalDiagnostic.Is_AutomaticRetryable();

		if (m_bCanonicalReloadRetryPending)
		{
			m_dNextCanonicalReloadRetrySeconds = ImGui::GetTime() + CANONICAL_RELOAD_RETRY_SECONDS;
		}

		m_eAdmission = bPreserved ? VALTAN_VIEW_ADMISSION::STALE_PRESERVED : VALTAN_VIEW_ADMISSION::REJECTED;

		if (m_bCanonicalReloadRetryPending)
		{
			m_strStatus =
				bPreserved
					? "Canonical reload admission was busy; previous Workbench data is read-only and reload will retry automatically: " +
						  CanonicalDiagnostic.strStatus
					: "Canonical reload admission is temporarily busy; Pattern / Stage Browser will retry automatically: " +
						  CanonicalDiagnostic.strStatus;
		}
		else
		{
			m_strStatus =
				bPreserved
					? "Canonical reload admission failed; previous Workbench data is preserved read-only: " +
						  CanonicalDiagnostic.strStatus
					: (m_bProductFallbackReady
						   ? "READ-ONLY PRODUCT FALLBACK STALE_PRESERVED; canonical admission failed, so no unpinned Product files were reopened: " +
								 CanonicalDiagnostic.strStatus
						   : "Canonical reload admission failed; no mutation or Server playback is available and no unpinned fallback read was attempted: " +
								 CanonicalDiagnostic.strStatus);
		}

		return false;
	}

	// Product 재생은 Boss Tool이 계속 담당한다. 편집기는 아직 새 runtime generation을 만들 준비가 안 된
	// source 행도 열 수 있다.
	VALTAN_PATTERN_TREE_VIEW Staged;

	if (!bReuseCommittedSource)
	{
		m_bProductSourceReady = CValtanPatternTree::Load_WhileAdmitted(CanonicalAdmission, Staged, CanonicalDiagnostic);
		m_strProductReadiness = CanonicalDiagnostic.strStatus;
	}
	else
	{
		// source Save는 Product를 교체하지 않았다. 정확한 Balance 소유 도구가 Save 승인 아래 이미 다시 열었으므로
		// 아래에서 revision을 검증한 뒤 사용한다.
		m_bProductSourceReady = false;
		m_strProductReadiness = "Source saved; Publish is required to refresh Product.";
	}

	string Diagnostic;
	const bool_t bSourceLoaded =
		bReuseCommittedSource
			? (nullptr != m_pBalanceTool && m_pBalanceTool->Get_ValtanAuthoringView(Staged, Diagnostic))
			: CValtanPatternTree::Load_Authoring_WhileAdmitted(CanonicalAdmission, Staged, Diagnostic);

	if (!bSourceLoaded)
	{
		m_eAdmission = m_CanonicalView.Get_PatternCount() ? VALTAN_VIEW_ADMISSION::STALE_PRESERVED
														  : VALTAN_VIEW_ADMISSION::REJECTED;
		m_strStatus = "Source reload failed; the previous editing view was preserved: " + Diagnostic;
		return false;
	}

	VALTAN_TOOL_TEST_INVENTORY Inventory;
	string InventoryStatus;

	if (!CValtanPatternTree::Build_PlayablePatternInventory(Staged, Inventory, InventoryStatus))
	{
		const bool_t bPreserved = 0u != m_CanonicalView.Get_PatternCount();

		m_eAdmission = bPreserved ? VALTAN_VIEW_ADMISSION::STALE_PRESERVED : VALTAN_VIEW_ADMISSION::REJECTED;

		if (bPreserved)
		{
			m_strStatus = "Playable inventory rejected; previous graph is displayed read-only: " + InventoryStatus;
			Normalize_Selection();
		}
		else
		{
			(void)Stage_ProductFallback(CanonicalAdmission, InventoryStatus);
		}

		return false;
	}

	if (bBalanceDraftDirty)
	{
		return Preserve_OrCommitReadOnlyProduct(
			CanonicalAdmission,
			Staged,
			Diagnostic,
			Inventory,
			"Balance Tool has unsaved Valtan changes. The draft was left untouched; only the last saved canonical Product was staged for read-only browsing.");
	}

	string AuthoringStatus;

	if (nullptr == m_pBalanceTool ||
		(!bReuseCommittedSource && !m_pBalanceTool->Reload_ValtanSource(AuthoringStatus)) ||
		!m_pBalanceTool->Get_ValtanAuthoringState(AuthoringRevision, bAuthoringDirty, AuthoringStatus) ||
		!m_pBalanceTool->Get_ValtanCanonicalSourceRevision(CanonicalSourceRevision, AuthoringStatus))
	{
		return Preserve_OrCommitReadOnlyProduct(
			CanonicalAdmission,
			Staged,
			Diagnostic,
			Inventory,
			"Typed authoring source reload/join rejected: " + AuthoringStatus);
	}

	if (!m_pBalanceTool->Verify_ValtanCanonicalSourceRevision_WhileAdmitted(
			CanonicalAdmission,
			CanonicalSourceRevision,
			Diagnostic))
	{
		return Preserve_OrCommitReadOnlyProduct(
			CanonicalAdmission,
			Staged,
			Diagnostic,
			Inventory,
			"Canonical Balance/Product generation join rejected: " + Diagnostic);
	}

	if (!m_pBalanceTool->Get_ValtanAuthoringView(Staged, Diagnostic))
	{
		return Preserve_OrCommitReadOnlyProduct(CanonicalAdmission, Staged, Diagnostic, Inventory, Diagnostic);
	}

	// 판단 2. Sound 소유 도구의 실패는 해당 lane에 표시하며 무관한 source 편집까지 잠그지 않는다.
	if (m_pAnimationTool)
	{
		(void)m_pAnimationTool->Reload_ValtanCompositionPatternSounds(m_strSoundStatus);
	}

	VALTAN_PATTERN_SHAKE_CUE_DOCUMENT StagedPatternShakes;
	VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT StagedCombatObjectSounds;
	string StagedShakeStatus;
	string StagedCombatObjectSoundStatus;
	const bool_t bStagedPatternShakesReady =
		CValtanPatternShakeCueDocument::Load_Source(StagedPatternShakes, StagedShakeStatus);
	const bool_t bStagedCombatObjectSoundsReady =
		CValtanCombatObjectSoundCueDocument::Load_Source(StagedCombatObjectSounds, StagedCombatObjectSoundStatus);
	VALTAN_CANONICAL_READ_DIAGNOSTIC CommitDiagnostic;

	if (!CanonicalAdmission.Validate_StillCurrent(CommitDiagnostic))
	{
		const bool_t bPreserved = 0u != m_CanonicalView.Get_PatternCount();

		m_eAdmission = bPreserved ? VALTAN_VIEW_ADMISSION::STALE_PRESERVED : VALTAN_VIEW_ADMISSION::REJECTED;
		m_strStatus =
			bPreserved
				? "Canonical generation changed before Workbench commit; previous composition remains read-only: " +
					  CommitDiagnostic.strStatus
				: "Canonical generation changed before Workbench commit: " + CommitDiagnostic.strStatus;
		return false;
	}

	m_CanonicalView = std::move(Staged);
	m_PlayableInventory = Inventory;
	m_ProductFallbackEncounter.Clear();
	m_bProductFallbackReady = false;
	++m_iCanonicalDisplayGeneration;
	Invalidate_SourceSequenceOwnerIndex();
	m_strPinnedAuthoringSourceRevision = std::move(AuthoringRevision);
	m_strPinnedCanonicalSourceRevision = std::move(CanonicalSourceRevision);
	m_bAuthoringDraftDirty = false;
	m_eAdmission = VALTAN_VIEW_ADMISSION::ADMITTED;

	if (!m_bKeepHistoryOnReload)
	{
		Clear_EditHistory();
	}
	else
	{
		m_HistoryValues.reset();
		m_FrameHistoryBefore.reset();
	}

	m_bConfirmDiscardPatternSoundDraft = false;
	m_strDisplayProvenance = "SOURCE / paired gameplay and presentation; authoring revision " +
							 m_strPinnedAuthoringSourceRevision + ", canonical source revision " +
							 m_strPinnedCanonicalSourceRevision + ".";

	if (m_pAnimationTool)
	{
		m_PatternSoundEvents = m_pAnimationTool->Collect_ValtanCompositionPatternSoundEvents();
	}

	m_bSoundFilterDirty = true;
	m_PatternShakes = std::move(StagedPatternShakes);
	m_bPatternShakesReady = bStagedPatternShakesReady;
	m_strShakeStatus = std::move(StagedShakeStatus);
	m_CombatObjectSounds = std::move(StagedCombatObjectSounds);
	m_bCombatObjectSoundsReady = bStagedCombatObjectSoundsReady;
	m_strCombatObjectSoundStatus = std::move(StagedCombatObjectSoundStatus);
	// source 저장·재열기는 현재 Server generation에 그 내용을 적용하는 동작이 아니다.
	m_strStatus = "Canonical composition admitted: " + std::to_string(m_CanonicalView.Get_PatternCount()) +
				  " patterns / " + std::to_string(m_CanonicalView.Get_StageCount()) + " stages / " +
				  std::to_string(Inventory.Get_PatternCount()) + " Complete Play patterns. " + Diagnostic + " " +
				  m_strSoundStatus;
	/* stable cue ID가 같아도 원본 필드는 달라졌을 수 있다.
	   이전 세대의 편집용 값 복사본이 새로 승인된 내용을 덮지 않도록 초기화한다. */
	Reset_EffectCueEditor();
	/* Effect V2 clip binding은 Resource 탭만의 부가 정보가 아니라 주 Sequencer의 표시 입력이다.
	   canonical graph와 함께 BOSS_VALTAN catalog를 한 번 준비해 첫 timeline 프레임에도 group box가 나타나게 한다.
	   여기의 Reload_SemanticValtanEffects는 저작 Valtan catalog를 읽으며 저장소 전체 탐색이나 매 프레임 로드는 하지 않는다. */
	// 승인된 V2 소유 바이트는 이미 Save 완료 결과와 일치한다. resource 본문은 바뀌지 않았으므로
	// 그 snapshot은 유지하고 표시용 metadata만 다시 만든다.
	Reload_SemanticValtanEffects(!bReuseCommittedSource);
	Invalidate_TimelineCache();
	Normalize_Selection();

	return true;
}

bool_t CValtanActionWorkbench::Preserve_OrCommitReadOnlyProduct(
	CValtanCanonicalProductReadAdmission& CanonicalAdmission,
	VALTAN_PATTERN_TREE_VIEW& Staged,
	const string& Diagnostic,
	const VALTAN_TOOL_TEST_INVENTORY& Inventory,
	const string& Cause)
{
	VALTAN_PATTERN_SHAKE_CUE_DOCUMENT StagedPatternShakes;
	VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT StagedCombatObjectSounds;
	string StagedShakeStatus;
	string StagedCombatObjectSoundStatus;
	const bool_t bStagedPatternShakesReady =
		CValtanPatternShakeCueDocument::Load_Source(StagedPatternShakes, StagedShakeStatus);
	const bool_t bStagedCombatObjectSoundsReady =
		CValtanCombatObjectSoundCueDocument::Load_Source(StagedCombatObjectSounds, StagedCombatObjectSoundStatus);
	string CurrentStatus;

	// 판단 1. 공용 읽기 권한이 아직 현재 세대를 가리킬 때만 읽기 전용 Product를 보존하거나 교체한다. 읽는 중
	// 원본 세대가 바뀌면 도구가 이전 결합 상태를 새 결과로 표시하지 않는다.
	if (!CanonicalAdmission.Validate_StillCurrent(CurrentStatus))
	{
		const bool_t bPreserved = 0u != m_CanonicalView.Get_PatternCount();

		m_eAdmission = bPreserved ? VALTAN_VIEW_ADMISSION::STALE_PRESERVED : VALTAN_VIEW_ADMISSION::REJECTED;
		m_strStatus =
			bPreserved
				? "Product/source join failed and the candidate Product generation changed before display commit; the previous display snapshot was preserved: " +
					  CurrentStatus + " " + Cause
				: "Product/source join failed and no stable Product display generation was available: " +
					  CurrentStatus + " " + Cause;
		return false;
	}

	const bool_t bPreserved = 0u != m_CanonicalView.Get_PatternCount();

	if (!bPreserved)
	{
		m_CanonicalView = std::move(Staged);
		m_PlayableInventory = Inventory;
		m_ProductFallbackEncounter.Clear();
		m_bProductFallbackReady = false;
		++m_iCanonicalDisplayGeneration;
		Invalidate_SourceSequenceOwnerIndex();
		m_strPinnedAuthoringSourceRevision.clear();
		m_strPinnedCanonicalSourceRevision.clear();
		m_bAuthoringDraftDirty = false;
		m_bPatternSoundDependencyDirty = false;
		m_PatternSoundEvents.clear();
		m_PatternShakes = std::move(StagedPatternShakes);
		m_bPatternShakesReady = bStagedPatternShakesReady;
		m_strShakeStatus = std::move(StagedShakeStatus);
		m_CombatObjectSounds = std::move(StagedCombatObjectSounds);
		m_bCombatObjectSoundsReady = bStagedCombatObjectSoundsReady;
		m_strCombatObjectSoundStatus = std::move(StagedCombatObjectSoundStatus);
		m_strDisplayProvenance =
			"PRODUCT_ONLY / canonical Product read admission; typed authoring and Pattern Sound owners are not joined.";
		Reset_EffectCueEditor();
		m_SemanticValtanEffectAssetIds.clear();
		m_bSemanticValtanEffectLoadAttempted = false;
		Invalidate_TimelineCache();
		Normalize_Selection();
	}

	m_eAdmission = VALTAN_VIEW_ADMISSION::STALE_PRESERVED;
	m_bConfirmDiscardPatternSoundDraft = false;
	m_strStatus =
		bPreserved
			? "Typed source-owner join failed; the previous display snapshot was preserved read-only without mixing generations. Provenance: " +
				  m_strDisplayProvenance + " Cause: " + Cause
			: "Canonical Product display loaded read-only: " + std::to_string(m_CanonicalView.Get_PatternCount()) +
				  " patterns / " + std::to_string(m_CanonicalView.Get_StageCount()) + " stages / " +
				  std::to_string(Inventory.Get_PatternCount()) +
				  " Complete Play inventory rows. Provenance: " + m_strDisplayProvenance + " Cause: " + Cause + " " +
				  Diagnostic;

	return false;
}

bool_t CValtanActionWorkbench::Stage_ProductFallback(
	const CValtanCanonicalProductReadAdmission& Admission, const string& strStrictFailure)
{
	// 판단 1. 제품 패턴 참조를 임시 객체에 로드해 저작본 대신 확인할 제품 데이터를 준비한다.
	CEncounterPatternReference Staged;
	string ProductStatus;

	if (!Staged.Load(CProjectDataRoot::Resolve(L"Encounters/Valtan/ValtanEncounter.json"), ProductStatus))
	{
		m_strStatus =
			m_bProductFallbackReady
				? "READ-ONLY PRODUCT FALLBACK STALE_PRESERVED; strict graph and fallback refresh failed. Strict failure: " +
					  strStrictFailure + " | Product failure: " + ProductStatus
				: "Canonical graph admission and generated Product fallback both failed: " + strStrictFailure + " | " +
					  ProductStatus;
		return false;
	}

	string CurrentStatus;

	if (!Admission.Validate_StillCurrent(CurrentStatus))
	{
		m_strStatus =
			m_bProductFallbackReady
				? "READ-ONLY PRODUCT FALLBACK STALE_PRESERVED; Product generation changed before fallback commit: " +
					  CurrentStatus
				: "Generated Product fallback generation changed before commit: " + CurrentStatus;
		return false;
	}

	m_ProductFallbackEncounter = std::move(Staged);
	m_bProductFallbackReady = true;

	const auto& Patterns = m_ProductFallbackEncounter.Get_Patterns();
	const ENCOUNTER_PATTERN_REFERENCE* pSelected = m_ProductFallbackEncounter.Find_Pattern(m_strSelectedPatternId);

	if (nullptr == pSelected && !Patterns.empty())
	{
		pSelected = &Patterns.front();
	}

	m_strSelectedPatternId = nullptr == pSelected ? string{} : pSelected->patternId;
	m_strSelectedStageId =
		nullptr == pSelected || pSelected->stages.empty() ? string{} : pSelected->stages.front().stageId;
	m_strStatus =
		"READ-ONLY PRODUCT FALLBACK: " + std::to_string(Patterns.size()) +
		" generated Product patterns remain visible in Composition Actions. Save, preview, authoring, and Server playback stay blocked. Strict failure: " +
		strStrictFailure;

	return true;
}

void CValtanActionWorkbench::Normalize_Selection()
{
	const VALTAN_PATTERN_VIEW* pPattern = Find_SelectedPattern();
	bool_t bPatternSelectionChanged = false;

	if (nullptr == pPattern)
	{
		/* 선택 stable ID가 없거나 거절됐을 때만 목록을 모아 정렬한다.
		   유효한 선택을 가진 프레임은 이 분기에 들어오지 않아 이곳의 Pattern 포인터 목록을 다시 만들지 않는다. */
		const vector<const VALTAN_PATTERN_VIEW*> Patterns = Collect_Patterns();

		// 판단 1. Patterns에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
		if (Patterns.empty())
		{
			if (m_bProductFallbackReady)
			{
				const auto& ProductPatterns = m_ProductFallbackEncounter.Get_Patterns();
				const ENCOUNTER_PATTERN_REFERENCE* pFallback =
					m_ProductFallbackEncounter.Find_Pattern(m_strSelectedPatternId);

				if (nullptr == pFallback && !ProductPatterns.empty())
				{
					pFallback = &ProductPatterns.front();
				}

				m_strSelectedPatternId = nullptr == pFallback ? string{} : pFallback->patternId;

				if (nullptr == pFallback || pFallback->stages.empty())
				{
					m_strSelectedStageId.clear();
				}
				else if (
					pFallback->stages.end() == std::find_if(
												   pFallback->stages.begin(),
												   pFallback->stages.end(),
												   [this](const ENCOUNTER_STAGE_REFERENCE& Stage)
												   {
													   return Stage.stageId == m_strSelectedStageId;
												   }))
				{
					m_strSelectedStageId = pFallback->stages.front().stageId;
				}

				m_strSelectedStableId = m_strSelectedPatternId;
				m_TimelineItems.clear();
				m_iTimelineDurationMs = 0u;
				return;
			}

			m_strSelectedPatternId.clear();
			m_strSelectedStageId.clear();
			m_strSelectedStableId.clear();
			m_TimelineItems.clear();
			m_iTimelineDurationMs = 0u;
			return;
		}

		pPattern = Patterns.front();
		m_strSelectedPatternId = pPattern->strPatternId;
		m_ePreviewPath = InitialPreviewPath(*pPattern);
		bPatternSelectionChanged = true;
		m_eDetailOwner = DETAIL_OWNER::PATTERN;
		m_strSelectedStableId = pPattern->strPatternId;
	}

	if (pPattern->Stages.empty())
	{
		m_strSelectedStageId.clear();
	}
	else if (bPatternSelectionChanged || m_strSelectedStageId.empty())
	{
		m_strSelectedStageId = pPattern->Stages.front().strStageId;
	}

	m_iPlayheadMs = (std::min)(m_iPlayheadMs, m_iTimelineDurationMs);
}

// 호출 위치 · CValtanActionWorkbench::Render_Browser
void CValtanActionWorkbench::Request_PatternSelection(
	const VALTAN_PATTERN_VIEW& Pattern,
	const string& strStageId,
	const DETAIL_OWNER eDetailOwner,
	const string& strStableId,
	const bool_t bOpenSequencer)
{
	if (nullptr != m_pBalanceTool &&
		(m_pBalanceTool->Is_ValtanSaveJobBlockingAuthoring() || m_pBalanceTool->Is_ServerRuntimeSetPublishRunning()))
	{
		m_strStatus =
			"Pattern selection is blocked until the exact Save/publish receipt is terminal; the current selection was preserved.";
		return;
	}

	// 판단 1. 미저장 편집이 없어도 다른 창이 이전 패턴이나 단계 포인터를 보고 있을 수 있다. 선택 교체는 안정 ID로
	// 예약하고 현재 프레임이 끝난 뒤 처리한다.
	if (Pattern.strPatternId.empty() ||
		(Pattern.strPatternId == m_strSelectedPatternId && strStageId.empty() && !bOpenSequencer))
	{
		return;
	}

	m_PendingPatternSelection =
		PENDING_PATTERN_SELECTION{Pattern.strPatternId, strStageId, eDetailOwner, strStableId, bOpenSequencer};
	m_ePendingPatternSelectionDecision = PENDING_PATTERN_SELECTION_DECISION::NONE;
	string DraftStatus;

	if ((!bOpenSequencer || Pattern.strPatternId != m_strSelectedPatternId) &&
		Has_UnsavedCompositionDrafts(DraftStatus))
	{
		m_bPendingPatternSelectionModalRequested = true;
		m_strStatus = "Pattern switch is waiting for Save, Discard, or Cancel. Current Pattern " +
					  m_strSelectedPatternId + ", requested Pattern " + Pattern.strPatternId + ". " + DraftStatus;
		return;
	}

	/* 미저장 변경이 없는 선택 이동도 모든 창이 현재 불변 Pattern/Stage 포인터의 사용을 마친 뒤 처리한다. */
	m_bPendingPatternSelectionModalRequested = false;
	m_ePendingPatternSelectionDecision = PENDING_PATTERN_SELECTION_DECISION::SELECT;
}

void CValtanActionWorkbench::Select_Pattern(const VALTAN_PATTERN_VIEW& Pattern)
{
	if (m_strSelectedPatternId != Pattern.strPatternId)
	{
		m_ePreviewPath = InitialPreviewPath(Pattern);
	}

	m_strSelectedPatternId = Pattern.strPatternId;
	m_strSelectedStageId = Pattern.Stages.empty() ? string{} : Pattern.Stages.front().strStageId;
	m_strSelectedStableId = Pattern.strPatternId;
	m_eDetailOwner = DETAIL_OWNER::PATTERN;
	m_bDetailFocusRequested = false;
	m_iPlayheadMs = 0u;
	m_strSoundAddClipOccurrenceId.clear();
	m_iSoundAddStartMs = 0u;
	m_eSoundAddRepeatPolicy = VALTAN_PATTERN_SOUND_REPEAT_POLICY::ONCE;
	m_strResourceTargetPatternId = Pattern.strPatternId;
	m_strResourceTargetStageId = m_strSelectedStageId;
	m_strResourceTargetClipOccurrenceId.clear();
	m_iEffectV2AddStartMs = 0u;
	m_bEffectAddUsesStageClock = true;
	Reset_EffectCueEditor();
	/* Pattern은 같은 프레임의 다음 창도 사용하는 불변 effective snapshot을 가리킬 수 있다.
	   지금 저장소를 지우지 않는다. 선택 stable ID가 달라지면 다음 프레임에 cache key가 불일치해 안전한 시점에 교체된다. */
	Invalidate_TimelineCache();
}

// 호출 위치 · CValtanActionWorkbench::Render_Browser
void CValtanActionWorkbench::Select_Stage(
	const VALTAN_PATTERN_VIEW& Pattern,
	const VALTAN_STAGE_VIEW& Stage,
	const DETAIL_OWNER eOwner,
	const string& strStableId,
	const bool_t bPreserveTimelineSelection)
{
	// 판단 1. 현재 편집할 단계를 선택하고 요청에 따라 이전 타임라인 다중 선택을 유지하거나 비운다.
	if (!bPreserveTimelineSelection)
	{
		m_TimelineSelection.clear();
	}

	if (m_strSelectedPatternId != Pattern.strPatternId)
	{
		m_ePreviewPath = InitialPreviewPath(Pattern);
	}

	m_strSelectedPatternId = Pattern.strPatternId;
	m_strSelectedStageId = Stage.strStageId;
	m_eDetailOwner = eOwner;
	m_strSelectedStableId =
		NormalizeBranchStableId(Stage.strStageId, strStableId.empty() ? Stage.strStageId : strStableId);
	m_bDetailFocusRequested = true;
	m_strSoundAddClipOccurrenceId.clear();
	m_iSoundAddStartMs = 0u;
	m_eSoundAddRepeatPolicy = VALTAN_PATTERN_SOUND_REPEAT_POLICY::ONCE;
	Reset_EffectCueEditor();
}

// 호출 위치 · CValtanActionWorkbench::Normalize_Selection
// 현재 선택 ID를 사용해 발탄 패턴 정의를 조회한다.
const Client::VALTAN_PATTERN_VIEW* CValtanActionWorkbench::Find_SelectedPattern() const
{
	return Find_PatternById(m_strSelectedPatternId);
}

// 호출 위치 · CValtanActionWorkbench::Select_PatternById
const Client::VALTAN_PATTERN_VIEW* CValtanActionWorkbench::Find_PatternById(const string& strPatternId) const
{
	/* ID로 조회할 때는 호환 Pattern의 저장 track도 찾을 수 있다.
	   편집은 승인된 분리 source 소유권을 사용하며 Browser 표시 필터와 Server Play 허용 목록은 별도로 적용한다. */
	const auto Match = [&strPatternId](const VALTAN_PATTERN_VIEW& Pattern)
	{
		return Pattern.strPatternId == strPatternId;
	};

	// 판단 1. 패턴 ID 조회에는 편집 트리와 호환 패턴의 저장 트랙을 모두 고려한다. 어느 쪽에도 같은 ID가 없으면
	// 비슷한 표시 이름으로 대체하지 않는다.
	if (const auto Found = std::find_if(m_CanonicalView.Gimmicks.begin(), m_CanonicalView.Gimmicks.end(), Match);
		Found != m_CanonicalView.Gimmicks.end())
	{
		return &*Found;
	}

	if (const auto Found = std::find_if(m_CanonicalView.Rotation.begin(), m_CanonicalView.Rotation.end(), Match);
		Found != m_CanonicalView.Rotation.end())
	{
		return &*Found;
	}

	return nullptr;
}

// Pattern 포인터는 선택이 없을 때 nullptr를 표현한다. null을 먼저 거르고 선택 Stage ID로 원본 vector를 조회한다.
// 결과 역시 전달받은 Pattern 안의 차용 주소이므로 Pattern 교체 뒤에는 다시 찾아야 한다.
// 호출 위치 · CValtanActionWorkbench::Begin_WorkbenchFrame
const Client::VALTAN_STAGE_VIEW* CValtanActionWorkbench::Find_SelectedStage(
	const VALTAN_PATTERN_VIEW* const pPattern) const
{
	// 판단 1. pPattern의 멤버 Stages에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pPattern)
	{
		return nullptr;
	}

	const auto Found = std::find_if(
		pPattern->Stages.begin(),
		pPattern->Stages.end(),
		[this](const VALTAN_STAGE_VIEW& Stage)
		{
			return Stage.strStageId == m_strSelectedStageId;
		});

	return Found == pPattern->Stages.end() ? nullptr : &*Found;
}

// source action ID와 sequence index가 같은 항목에 Pattern 포인터를 모으고 정렬한다.
// 구축 중에는 선형 검색으로 묶으므로 대규모 입력에서 비용이 늘 수 있지만 매 frame이 아니라 canonical display generation 변경 때 다시 만든다.
// 조회는 아래 lower_bound의 정렬 전제를 사용하며 이 인덱스 자체가 Pattern 값을 소유하지 않는다.
void CValtanActionWorkbench::Ensure_SourceSequenceOwnerIndex()
{
	if (m_iSourceSequenceOwnerIndexGeneration == m_iCanonicalDisplayGeneration)
	{
		return;
	}

	vector<SOURCE_SEQUENCE_OWNER_INDEX_ENTRY> Staged;
	const vector<const VALTAN_PATTERN_VIEW*> Patterns = Collect_Patterns();
	Staged.reserve(Patterns.size());

	for (const VALTAN_PATTERN_VIEW* const pPattern : Patterns)
	{
		// 판단 1. pPattern의 멤버 PresentationSources에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == pPattern)
		{
			continue;
		}

		// 판단 2. Staged에 넣을 값은 pPattern->PresentationSources의 각 항목에서 가져온다.
		for (const VALTAN_PRESENTATION_SOURCE_VIEW& Source : pPattern->PresentationSources)
		{
			/* REFERENCE 행은 조사·출처 연결이다.
			   해당 Product Pattern이 이 원본 Sequence를 직접 소유해 Server Play할 수 있다는 뜻이 아니다. */
			if ("PRIMARY" != Source.strRole)
			{
				continue;
			}

			auto Entry = std::find_if(
				Staged.begin(),
				Staged.end(),
				[&Source](const SOURCE_SEQUENCE_OWNER_INDEX_ENTRY& Candidate)
				{
					return Candidate.iSourceActionId == Source.iSourceActionId &&
						   Candidate.iSequenceIndex == Source.iSequenceIndex;
				});

			// 판단 2-1. Staged의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 Candidate.iSourceActionId에 Source.iSourceActionId 값을
			// 저장한다.
			if (Entry == Staged.end())
			{
				SOURCE_SEQUENCE_OWNER_INDEX_ENTRY Candidate;
				Candidate.iSourceActionId = Source.iSourceActionId;
				Candidate.iSequenceIndex = Source.iSequenceIndex;
				Staged.push_back(std::move(Candidate));
				Entry = Staged.end() - 1;
			}

			if (Entry->Owners.end() == std::find(Entry->Owners.begin(), Entry->Owners.end(), pPattern))
			{
				Entry->Owners.push_back(pPattern);
			}
		}
	}

	std::sort(
		Staged.begin(),
		Staged.end(),
		[](const SOURCE_SEQUENCE_OWNER_INDEX_ENTRY& Left, const SOURCE_SEQUENCE_OWNER_INDEX_ENTRY& Right)
		{
			if (Left.iSourceActionId != Right.iSourceActionId)
			{
				return Left.iSourceActionId < Right.iSourceActionId;
			}

			return Left.iSequenceIndex < Right.iSequenceIndex;
		});
	m_SourceSequenceOwnerIndex = std::move(Staged);
	m_iSourceSequenceOwnerIndexGeneration = m_iCanonicalDisplayGeneration;
}

// 정렬 기준인 두 32bit 값을 64bit key의 상위·하위로 결합한다.
// lower_bound 뒤에도 두 필드를 확인해 삽입 위치를 일치 항목으로 오인하지 않는다. 반환은 인덱스 vector 안의 차용 포인터다.
// 직접 호출 · CValtanActionWorkbench::Render_SequenceBrowser(ValtanActionWorkbench_Animation.cpp)
const Client::CValtanActionWorkbench::SOURCE_SEQUENCE_OWNER_INDEX_ENTRY* CValtanActionWorkbench::
	Find_SourceSequenceOwners(const uint32_t iSourceActionId, const uint32_t iSequenceIndex) const
{
	const uint64_t iKey = (static_cast<uint64_t>(iSourceActionId) << 32u) | static_cast<uint64_t>(iSequenceIndex);
	const auto Found = std::lower_bound(
		m_SourceSequenceOwnerIndex.begin(),
		m_SourceSequenceOwnerIndex.end(),
		iKey,
		[](const SOURCE_SEQUENCE_OWNER_INDEX_ENTRY& Entry, const uint64_t iCandidateKey)
		{
			const uint64_t iEntryKey =
				(static_cast<uint64_t>(Entry.iSourceActionId) << 32u) | static_cast<uint64_t>(Entry.iSequenceIndex);

			return iEntryKey < iCandidateKey;
		});

	// 판단 1. m_SourceSequenceOwnerIndex의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (Found == m_SourceSequenceOwnerIndex.end() || Found->iSourceActionId != iSourceActionId ||
		Found->iSequenceIndex != iSequenceIndex)
	{
		return nullptr;
	}

	return &*Found;
}

bool_t CValtanActionWorkbench::Validate_EffectV2BindingClock(
	const VALTAN_STAGE_VIEW& Stage, const EFFECT_V2_BINDING& Binding, string& strOutStatus) const
{
	// 판단 1. V2 바인딩이 단계 기준인지 클립 기준인지 구분해 시작 시각과 참조 유효성을 검사한다.
	if (EFFECT_V2_CLOCK_BASIS::STAGE == Binding.eClockBasis)
	{
		if (Binding.iStartMs < Stage.iDurationMs)
		{
			return true;
		}

		strOutStatus = "V2 Stage start must precede the Stage end.";
		return false;
	}

	if (EFFECT_V2_CLOCK_BASIS::CLIP_OCCURRENCE != Binding.eClockBasis)
	{
		strOutStatus = "V2 clock basis is invalid.";
		return false;
	}

	const auto Found = std::find_if(
		Stage.ClipOccurrences.begin(),
		Stage.ClipOccurrences.end(),
		[&Binding](const VALTAN_CLIP_OCCURRENCE_VIEW& Clip)
		{
			return Clip.strClipOccurrenceId == Binding.strClipOccurrenceId;
		});

	if (Stage.ClipOccurrences.end() == Found)
	{
		strOutStatus = "V2 clipOccurrenceId must resolve in the selected Stage.";
		return false;
	}

	if (EFFECT_V2_REPEAT_POLICY::EACH_LOOP == Binding.eRepeatPolicy && !Found->bLoop)
	{
		strOutStatus = "V2 EACH_LOOP requires a looping Animation occurrence.";
		return false;
	}

	uint32_t iSourceDurationMs = Found->iPlayMs;

	if (0u == iSourceDurationMs)
	{
		uint32_t iNativeDurationMs = 0u;

		if (nullptr == m_pAnimationTool || !m_pAnimationTool->Resolve_ValtanCompositionNativeClipDurationMs(
											   Found->strClipName,
											   iNativeDurationMs,
											   strOutStatus))
		{
			strOutStatus = "V2 clock edit requires the selected clip's native source duration. " + strOutStatus;
			return false;
		}

		iSourceDurationMs = iNativeDurationMs > Found->iSourceStartMs ? iNativeDurationMs - Found->iSourceStartMs : 0u;
	}

	if (Binding.iStartMs < Found->iSourceStartMs ||
		static_cast<uint64_t>(Binding.iStartMs) >= static_cast<uint64_t>(Found->iSourceStartMs) + iSourceDurationMs)
	{
		strOutStatus = "V2 start lies outside the selected Animation source window.";
		return false;
	}

	return true;
}

// 패턴·단계·stable ID와 소유 종류를 묶어 타임라인 선택 키를 구성한다.
Client::CValtanActionWorkbench::TIMELINE_SELECTION CValtanActionWorkbench::Timeline_SelectionKey(
	const TIMELINE_ITEM& Item)
{
	return {Item.strPatternId, Item.strStageId, Item.strStableId, Item.eOwner};
}

// 주어진 타임라인 항목의 키가 현재 다중 선택 목록에 있는지 검사한다.
bool_t CValtanActionWorkbench::Is_TimelineBoxSelected(const TIMELINE_ITEM& Item) const
{
	const auto key = Timeline_SelectionKey(Item);

	return std::find(m_TimelineSelection.begin(), m_TimelineSelection.end(), key) != m_TimelineSelection.end();
}

// 직접 호출 · CValtanActionWorkbench::Apply_CompositionSelection(ValtanActionWorkbench_Composition.cpp)
// 편집할 타임라인 박스를 선택 목록에 추가하거나 단독 선택으로 전환한다.
void CValtanActionWorkbench::Select_TimelineBox(const TIMELINE_ITEM& Item, const bool_t bToggle)
{
	const auto key = Timeline_SelectionKey(Item);

	if (!bToggle)
	{
		m_TimelineSelection.clear();
	}

	const auto found = std::find(m_TimelineSelection.begin(), m_TimelineSelection.end(), key);

	// 판단 1. m_TimelineSelection의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 m_TimelineSelection에 결과를 추가한다.
	if (found == m_TimelineSelection.end())
	{
		m_TimelineSelection.push_back(key);
	}
	else if (bToggle)
	{
		m_TimelineSelection.erase(found);
	}

	// 판단 2. m_TimelineSelection에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (!m_TimelineSelection.empty())
	{
		const auto& focus = m_TimelineSelection.back();

		m_strSelectedStageId = focus.strStageId;
		m_strSelectedStableId = focus.strStableId;
		m_eDetailOwner = focus.eOwner;
	}
	else
	{
		m_strSelectedStableId.clear();
		m_eDetailOwner = DETAIL_OWNER::GAMEPLAY_STAGE;
	}
}

// 현재 문서에 존재하지 않게 된 타임라인 항목을 선택 목록에서 제거한다.
void CValtanActionWorkbench::Prune_TimelineSelection()
{
	std::erase_if(
		m_TimelineSelection,
		[&](const auto& key)
		{
			return key.strPatternId != m_strSelectedPatternId || std::none_of(
																	 m_TimelineItems.begin(),
																	 m_TimelineItems.end(),
																	 [&](const auto& item)
																	 {
																		 return Timeline_SelectionKey(item) == key;
																	 });
		});

	if (!m_TimelineSelection.empty() && std::none_of(
											m_TimelineSelection.begin(),
											m_TimelineSelection.end(),
											[&](const auto& key)
											{
												return key.strStageId == m_strSelectedStageId &&
													   key.strStableId == m_strSelectedStableId &&
													   key.eOwner == m_eDetailOwner;
											}))
	{
		m_TimelineSelection.clear();
	}
}
// CActionWorkbenchSessions::Ensure_Valtan이 CToolWorkspace의 애니메이션 도구와 자신이 소유한 밸런스·보스 도구를 넘긴다.
// 생성자는 주소만 보관하며 파일 로드나 preview 시작은 하지 않는다. 실제 준비는 선택된 세션의 frame 처리에서 수행한다.
// 생성 위치 · CActionWorkbenchSessions::Ensure_Valtan(ActionWorkbenchSessions.cpp)에서 이 형식의 소유 객체를 생성한다.
CValtanActionWorkbench::CValtanActionWorkbench(
	CAnimation_Tool* const pAnimationTool, CBalanceTool* const pBalanceTool, CValtanBossTool* const pValtanBossTool)
	: m_pAnimationTool(pAnimationTool), m_pBalanceTool(pBalanceTool), m_pValtanBossTool(pValtanBossTool)
{
}
NS_END

// Stage_TimelineGroupEdit가 묶음 편집 대상 행과 그 행의 실제 이펙트·음향 등의 내용을 준비한다. Apply_TimelineGroupEdit가 같은 항목에 변경을 적용한다.
struct Client::CValtanActionWorkbench::TIMELINE_GROUP_EDIT_ROW
{
	TIMELINE_ITEM item;
	optional<VALTAN_PRODUCT_EFFECT_CUE_VIEW> effect;
	optional<VALTAN_PATTERN_SOUND_CUE> sound;
	optional<EFFECT_V2_BINDING> v2;
	optional<CBalanceTool::PATTERN_STAGE_EDIT> collider;
	bool detached = false;
};

NS_BEGIN(Client)
// 편집 변경 전의 유효 패턴 조회 결과를 비워 다음 조회가 새 초안 기준으로 계산되게 한다.
void CValtanActionWorkbench::Invalidate_EffectivePatternCache()
{
	m_bCompositionResourceDraftReady = false;
	m_EffectivePatternCache = {};
	m_strEffectivePatternCachePatternId.clear();
	m_strEffectivePatternCacheCanonicalRevision.clear();
	m_iEffectivePatternCacheDraftGeneration = ~uint64_t{0u};
	m_bEffectivePatternCacheReady = false;
}

// pane들이 같은 Pattern을 그릴 때 owner generation/revision을 cache key와 비교한다.
// 일치하면 표시 행을 재사용하고 달라지면 Build_Timeline로 projection을 다시 만든다. cache는 원본 draft를 대체하지 않는다.
// 호출 위치 · CValtanActionWorkbench::Render_SessionWindow
bool_t CValtanActionWorkbench::Render_Toolbar(const VALTAN_PATTERN_VIEW* const pPattern, const bool_t bMutationAdmitted)
{
	string ServerPlayStatus;
	string SoundRuntimeStatus;
	LostArk::Shared::GameplayDataRevision ExpectedServerRevision{};

	/* widget 활성 여부는 메모리 상태만으로 판단한다.
	   실제 Product 종속 파일 묶음의 hash 검사는 명령 실행 시 Boss 소유 도구가 한 번 수행한다. */
	const bool_t bServerRevisionAdmitted =
		nullptr != m_pValtanBossTool &&
		m_pValtanBossTool->Observe_ServerActivePatternRevision(ExpectedServerRevision, ServerPlayStatus);
	bool_t bSoundRuntimeReady =
		nullptr != m_pAnimationTool && bServerRevisionAdmitted &&
		m_pAnimationTool->Is_ValtanCompositionPatternSoundRuntimeReady(ExpectedServerRevision, SoundRuntimeStatus);

	/* Server hot-reload는 Save 프레임 이후에 commit될 수 있다. 새 revision을 관측할 때마다 Sound를 한 번 다시 연결한다.
	   별도 Apply 버튼을 만들거나 매 ImGui 프레임마다 디스크 작업을 반복하지 않는다. */
	if (nullptr != m_pAnimationTool && bServerRevisionAdmitted && !bSoundRuntimeReady &&
		m_LastPatternSoundAutoApplyRevision != ExpectedServerRevision)
	{
		m_LastPatternSoundAutoApplyRevision = ExpectedServerRevision;
		(void)m_pAnimationTool->Retry_ValtanCompositionPatternSoundRuntimeApply(
			ExpectedServerRevision,
			SoundRuntimeStatus);
		bSoundRuntimeReady =
			m_pAnimationTool->Is_ValtanCompositionPatternSoundRuntimeReady(ExpectedServerRevision, SoundRuntimeStatus);
	}

	const bool_t bServerPlayAdmitted = bServerRevisionAdmitted && bSoundRuntimeReady;
	ImGui::SeparatorText("Server Playback");
	ImGui::TextColored(
		bServerPlayAdmitted ? ImVec4(0.35f, 0.86f, 0.45f, 1.f) : ImVec4(1.f, 0.76f, 0.25f, 1.f),
		"Server: %s",
		bServerPlayAdmitted ? "READY" : "NOT READY");

	if (!bServerPlayAdmitted)
	{
		if (nullptr == pPattern)
		{
			ImGui::TextWrapped("Select a Pattern to enable Server Replay.");
		}
		else if (
			!bServerRevisionAdmitted && (string::npos != ServerPlayStatus.find("presentation generation") ||
										 string::npos != ServerPlayStatus.find("physical canonical Product closure")))
		{
			ImGui::TextWrapped(
				"Saved data is newer than this Valtan arena. Re-enter Valtan to use it in Server Replay.");
		}
		else if (!bServerRevisionAdmitted)
		{
			ImGui::TextWrapped("Server Replay is not ready. Start Server and re-enter Valtan.");
		}
		else
		{
			ImGui::TextWrapped("Pattern Sound is not ready. Reopen the Workbench after saving the Sound edit.");
		}
	}

	// 판단 1. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable("##CompositionServerActions", 3, ImGuiTableFlags_SizingStretchSame))
	{
		ImGui::TableNextColumn();
		ImGui::BeginDisabled(nullptr == pPattern || !bMutationAdmitted || !bServerPlayAdmitted);

		// 판단 1-1. ‘Play on Server’에 선택 입력이 들어온 프레임에만 Play_ServerVerification을 호출한다.
		if (ImGui::Button("Play on Server", ImVec2(-1.f, 0.f)))
		{
			string Status;
			(void)Play_ServerVerification(*pPattern, Status);
			m_strStatus = std::move(Status);
		}

		// 판단 1-2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && !bServerPlayAdmitted)
		{
			ImGui::SetTooltip("Resolve the message above, then try Server Replay again.");
		}

		ImGui::TableNextColumn();

		if (ImGui::Button("Restart", ImVec2(-1.f, 0.f)))
		{
			string Status;

			if (nullptr == m_pValtanBossTool ||
				!m_pValtanBossTool->Restart_ServerPattern(pPattern->strPatternId, Status))
			{
				m_strStatus = Status;
			}
			else
			{
				m_strStatus = std::move(Status);
			}
		}

		ImGui::TableNextColumn();

		if (ImGui::Button("Queue Next", ImVec2(-1.f, 0.f)))
		{
			string Status;

			if (nullptr == m_pValtanBossTool ||
				!m_pValtanBossTool->Queue_NextServerPattern(pPattern->strPatternId, Status))
			{
				m_strStatus = std::move(Status);
			}
			else
			{
				m_strStatus = std::move(Status);
			}
		}

		ImGui::EndDisabled();
		ImGui::EndTable();
	}

	ImGui::SeparatorText("Tools");

	if (ImGui::BeginTable("##CompositionToolActions", 3, ImGuiTableFlags_SizingStretchSame))
	{
		ImGui::TableNextColumn();
		ImGui::BeginDisabled(!bMutationAdmitted || nullptr == m_pValtanBossTool);

		// 판단 2. ‘Restore Arena’에 선택 입력이 들어온 프레임에만 m_pValtanBossTool->Set_ServerArenaPreset을 호출한다.
		if (ImGui::Button("Restore Arena", ImVec2(-1.f, 0.f)))
		{
			string Status;
			(void)m_pValtanBossTool->Set_ServerArenaPreset(LostArk::Shared::VALTAN_ARENA_PRESET::FRESH, Status);
			m_strStatus = std::move(Status);
		}

		ImGui::EndDisabled();
		ImGui::TableNextColumn();

		if (ImGui::Button("Animation Clips", ImVec2(-1.f, 0.f)))
		{
			m_bOpenAnimationToolRequested = true;
		}

		ImGui::TableNextColumn();

		if (ImGui::Button("Pattern Flow", ImVec2(-1.f, 0.f)))
		{
			string Status;
			auto* const pApp = CClientDeveloperTools::Get().Find_PlaybackCommands();

			if (nullptr == pApp || !pApp->Debug_OpenValtanPatternFlow(Status))
			{
				m_strStatus = std::move(Status);
			}
			else
			{
				m_strStatus = std::move(Status);
			}
		}

		ImGui::EndTable();
	}

	return false;
}

// 호출 위치 · CValtanActionWorkbench::Delete_SelectedTimelineBox
bool_t CValtanActionWorkbench::Apply_TimelineGroupEdit(
	const VALTAN_PATTERN_VIEW& Pattern, const TIMELINE_GROUP_EDIT edit, const int64_t iWallDeltaMs, string& status)
{
	// 판단 1. m_pBalanceTool의 멤버 Get_ValtanStageDraft에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_pBalanceTool || !m_pAnimationTool || !Can_MutateValtanView(m_eAdmission) ||
		m_pBalanceTool->Is_ValtanSaveJobBlockingAuthoring() || m_pBalanceTool->Is_ServerRuntimeSetPublishRunning() ||
		m_pAnimationTool->Is_ValtanCompositionPatternTransactionActive())
	{
		status = "Group editing requires an admitted, idle source draft.";
		return false;
	}

	if (edit == TIMELINE_GROUP_EDIT::DUPLICATE_BOXES)
	{
		return Execute_CompositionEdit(COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION, status);
	}

	const bool hasStage = std::any_of(
		m_TimelineSelection.begin(),
		m_TimelineSelection.end(),
		[](const auto& key)
		{
			return key.eOwner == DETAIL_OWNER::GAMEPLAY_STAGE && key.strStableId == key.strStageId;
		});

	if (hasStage)
	{
		return edit == TIMELINE_GROUP_EDIT::DELETE_BOXES ? Delete_SelectedStages(Pattern, status)
														 : Move_SelectedStages(Pattern, iWallDeltaMs, status);
	}

	vector<TIMELINE_GROUP_EDIT_ROW> rows;
	set<string> animationIds;
	bool soundDirty = false;
	const auto* sounds = m_pAnimationTool->Get_ValtanCompositionPatternSoundDraft(soundDirty, status);
	const auto effects = CEffectV2Catalog::Get().Get_Snapshot();

	if (!sounds || !effects || !effects->Can_MutateBossValtanBindings())
	{
		status = "Group editing needs the admitted Sound and Effect binding drafts.";
		return false;
	}

	// 판단 2. m_TimelineSelection에서 key에 대응하는 항목을 찾기 위해 key를 하나씩 대조한다.
	for (const auto& key : m_TimelineSelection)
	{
		const auto item = std::find_if(
			m_TimelineItems.begin(),
			m_TimelineItems.end(),
			[&](const auto& value)
			{
				return Timeline_SelectionKey(value) == key;
			});
		const auto stage = std::find_if(
			Pattern.Stages.begin(),
			Pattern.Stages.end(),
			[&](const auto& value)
			{
				return value.strStageId == key.strStageId;
			});

		// 판단 2-1. m_TimelineItems의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (item == m_TimelineItems.end() || stage == Pattern.Stages.end() ||
			key.strPatternId != Pattern.strPatternId || (!item->bEditable && !item->bEffectV2Binding))
		{
			status = "A selected box is stale or read-only; the selection was preserved.";
			return false;
		}

		TIMELINE_GROUP_EDIT_ROW row;
		row.item = *item;

		// 판단 2-2. DETAIL_OWNER::ANIMATION 상태에 들어온 경우의 동작은 insert 호출로 처리한다.
		if (item->eOwner == DETAIL_OWNER::ANIMATION)
		{
			if (edit == TIMELINE_GROUP_EDIT::MOVE_BOXES && item->bLoopsToStageEnd)
			{
				status = "Move the whole Stage to retain an Animation loop's end clock.";
				return false;
			}

			animationIds.insert(item->strStableId);
		}
		else if (item->bEffectV2Binding)
		{
			const auto* binding =
				ResolveEffectV2Binding(*effects, item->strStableId, item->strEffectV2ClipOccurrenceId);

			if (!binding)
			{
				status = "A selected V2 binding no longer exists.";
				return false;
			}

			row.v2 = *binding;
		}
		else if (item->eOwner == DETAIL_OWNER::EFFECT)
		{
			for (const auto& cue : stage->ProductCues)
			{
				if (cue.strOccurrenceId == item->strStableId)
				{
					row.effect = cue;
				}
			}

			if (!row.effect)
			{
				status = "A selected Effect no longer exists.";
				return false;
			}
		}
		else if (item->eOwner == DETAIL_OWNER::SOUND)
		{
			for (const auto& cue : sounds->Cues)
			{
				if (cue.strPatternId == Pattern.strPatternId && cue.strStageId == stage->strStageId &&
					cue.strOccurrenceId == item->strStableId)
				{
					row.sound = cue;
				}
			}

			if (!row.sound)
			{
				status = "A selected Sound no longer exists.";
				return false;
			}
		}
		else if (item->eLane == TIMELINE_LANE::COLLIDER && item->strStableId == stage->strStageId + "/collider")
		{
			CBalanceTool::PATTERN_STAGE_EDIT draft;

			if (!m_pBalanceTool->Get_ValtanStageDraft(Pattern.strPatternId, stage->strStageId, draft, status))
			{
				return false;
			}

			if (!draft.attackContacts.empty() || draft.playerResponse != "DAMAGE")
			{
				status = "Per-contact and Grab colliders retain their typed owner editor.";
				return false;
			}

			row.collider = std::move(draft);
		}
		else
		{
			status = "Select Animation, Effect, Sound or ordinary Collider boxes for this group operation.";
			return false;
		}

		rows.push_back(std::move(row));
	}

	if (rows.empty())
	{
		status = "Select timeline boxes first.";
		return false;
	}

	if (edit == TIMELINE_GROUP_EDIT::MOVE_BOXES && iWallDeltaMs == 0)
	{
		status = "The selected boxes are already at that time.";
		return true;
	}

	const auto previousSelection = m_TimelineSelection;
	const auto previousStage = m_strSelectedStageId, previousId = m_strSelectedStableId;
	const auto previousOwner = m_eDetailOwner;
	const auto previousShakes = m_PatternShakes;
	const auto previousEffectIdentity = m_strEffectEditIdentity, previousV2Identity = m_strEffectV2BindingEditId;
	const auto previousV2Revision = m_iEffectV2CatalogRevision;
	const bool_t previousDraftDirty = m_bAuthoringDraftDirty;
	vector<TIMELINE_SELECTION> nextSelection;
	int64_t delta = iWallDeltaMs;
	const auto applied = CEffectV2Catalog::Get().Apply_BossValtanBindingDraftTransaction(
		[&](string& v2Status)
		{
			// 람다 사유: (1) 현재 읽기 사본에서 해당 행의 식별자 또는 표시 조건을 검사한다.
			return m_pAnimationTool->Apply_ValtanCompositionPatternSoundDraftTransaction(
				[&](string& soundStatus)
				{
					// 람다 사유: (1) 현재 읽기 사본에서 해당 행의 식별자 또는 표시 조건을 검사한다.
					return m_pBalanceTool->Apply_ValtanCompositionDraftTransaction(
						[&](string& message)
						{
							return Stage_TimelineGroupEdit(
								Pattern,
								edit,
								rows,
								animationIds,
								delta,
								nextSelection,
								message);
						},
						soundStatus);
				},
				v2Status);
		},
		status);

	if (!applied)
	{
		m_TimelineSelection = previousSelection;
		m_strSelectedStageId = previousStage;
		m_strSelectedStableId = previousId;
		m_eDetailOwner = previousOwner;
		m_PatternShakes = previousShakes;
		m_strEffectEditIdentity = previousEffectIdentity;
		m_strEffectV2BindingEditId = previousV2Identity;
		m_iEffectV2CatalogRevision = previousV2Revision;
		m_bAuthoringDraftDirty = previousDraftDirty;
		Invalidate_EffectivePatternCache();
		Invalidate_TimelineCache();
		status = "Group edit rejected; all selected boxes were preserved. " + status;
		return false;
	}

	m_TimelineSelection = std::move(nextSelection);

	// 판단 3. m_TimelineSelection에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (!m_TimelineSelection.empty())
	{
		const auto& focus = m_TimelineSelection.back();

		m_strSelectedStageId = focus.strStageId;
		m_strSelectedStableId = focus.strStableId;
		m_eDetailOwner = focus.eOwner;
	}
	else
	{
		m_strSelectedStageId = previousStage;
		m_strSelectedStableId = previousStage;
		m_eDetailOwner = DETAIL_OWNER::GAMEPLAY_STAGE;
	}

	m_strEffectEditIdentity.clear();
	m_strEffectV2BindingEditId.clear();
	m_iEffectV2CatalogRevision = CEffectV2Catalog::Get().Get_Revision();
	m_bAuthoringDraftDirty = m_pBalanceTool->Is_ValtanDraftDirty();
	status = string(edit == TIMELINE_GROUP_EDIT::MOVE_BOXES ? "Moved " : "Deleted ") + std::to_string(rows.size()) +
			 " selected boxes together" +
			 (edit == TIMELINE_GROUP_EDIT::MOVE_BOXES ? " by " + std::to_string(delta) + " ms" : string{}) +
			 ". Save commits the staged values.";
	Refresh_PatternLocalPreviewAfterMutation(&Pattern, status);

	return true;
}

bool CValtanActionWorkbench::Stage_TimelineGroupEdit(
	const VALTAN_PATTERN_VIEW& Pattern,
	TIMELINE_GROUP_EDIT edit,
	vector<TIMELINE_GROUP_EDIT_ROW>& rows,
	const set<string>& animationIds,
	int64_t& delta,
	vector<TIMELINE_SELECTION>& nextSelection,
	string& message)
{
	// 판단 1. 선택 Animation을 이동·삭제하기 전에 함께 선택한 종속 cue를 분리한다.
	// 아래 선택 변경까지 세 소유 도구가 같은 rollback 범위에 들어간다.
	for (auto& row : rows)
	{
		const string linked = row.effect && !row.effect->bUsesStageClock ? row.effect->strClipOccurrenceId
							  : row.sound                                ? row.sound->strClipOccurrenceId
							  : row.v2 && row.v2->eClockBasis == EFFECT_V2_CLOCK_BASIS::CLIP_OCCURRENCE
								  ? row.v2->strClipOccurrenceId
								  : string{};

		row.detached = edit == TIMELINE_GROUP_EDIT::MOVE_BOXES && !linked.empty() && animationIds.contains(linked);

		if (edit != TIMELINE_GROUP_EDIT::DELETE_BOXES && !row.detached)
		{
			continue;
		}

		VALTAN_PATTERN_VIEW current;

		if (!m_pBalanceTool->Get_ValtanPatternDraft(Pattern.strPatternId, current, message))
		{
			return false;
		}

		// 람다 사유: (1) 현재 읽기 사본에서 해당 행의 식별자 또는 표시 조건을 검사한다.
		const auto stage = std::find_if(
			current.Stages.begin(),
			current.Stages.end(),
			[&](const auto& value)
			{
				return value.strStageId == row.item.strStageId;
			});

		// 판단 1-1. current.Stages의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (stage == current.Stages.end())
		{
			return false;
		}

		if (row.effect && !m_pBalanceTool->Remove_ValtanStageEffectCue(
							  current.strPatternId,
							  stage->strStageId,
							  stage->strActionId,
							  row.effect->strBindingId,
							  row.effect->strOccurrenceId,
							  row.effect->strEffectAssetId,
							  row.effect->strClipOccurrenceId,
							  message))
		{
			return false;
		}

		if (row.sound)
		{
			VALTAN_PATTERN_SOUND_CUE_ROW_ID id;
			id.strBindingId = row.sound->strBindingId;
			id.strOccurrenceId = row.sound->strOccurrenceId;

			if (!m_pAnimationTool->Remove_ValtanCompositionPatternSound(current, *stage, id, message))
			{
				return false;
			}
		}

		if (row.v2 && !CEffectV2Catalog::Get().Stage_RemoveBossValtanStageBinding(
						  EFFECT_V2_STAGE_BINDING_KEY::From_Binding(*row.v2),
						  message))
		{
			return false;
		}

		if (row.collider && !Clear_EditableCollider(Pattern, stage->strStageId, message))
		{
			return false;
		}
	}

	vector<const TIMELINE_GROUP_EDIT_ROW*> animations;

	// 판단 2. animations에 넣을 값은 rows의 각 항목에서 가져온다.
	for (const auto& row : rows)
	{
		if (row.item.eOwner == DETAIL_OWNER::ANIMATION)
		{
			animations.push_back(&row);
		}
	}

	// 람다 사유: (1) 이동 방향에 맞는 원본 시간순으로 먼저 처리할 행을 정한다.
	std::stable_sort(
		animations.begin(),
		animations.end(),
		[&](const auto* left, const auto* right)
		{
			return delta > 0 ? left->item.iStartMs > right->item.iStartMs : left->item.iStartMs < right->item.iStartMs;
		});

	for (const auto* row : animations)
	{
		VALTAN_PATTERN_VIEW current;

		if (!m_pBalanceTool->Get_ValtanPatternDraft(Pattern.strPatternId, current, message))
		{
			return false;
		}

		// 람다 사유: (1) 현재 읽기 사본에서 해당 행의 식별자 또는 표시 조건을 검사한다.
		const auto source = std::find_if(
			current.Stages.begin(),
			current.Stages.end(),
			[&](const auto& value)
			{
				// 람다 사유: (1) 현재 읽기 사본에서 해당 행의 식별자 또는 표시 조건을 검사한다.
				return std::any_of(
					value.ClipOccurrences.begin(),
					value.ClipOccurrences.end(),
					[&](const auto& clip)
					{
						return clip.strClipOccurrenceId == row->item.strStableId;
					});
			});

		// 판단 3. current.Stages의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (source == current.Stages.end())
		{
			message = "A selected Animation lost its exact occurrence.";
			return false;
		}

		if (edit == TIMELINE_GROUP_EDIT::DELETE_BOXES)
		{
			if (!Remove_AnimationOccurrence(current, *source, row->item.strStableId, message))
			{
				return false;
			}

			continue;
		}

		Invalidate_TimelineCache();
		Ensure_TimelineCache(&current);

		const int64_t center = int64_t(row->item.iStartMs) + delta + (row->item.iEndMs - row->item.iStartMs) / 2u;
		const TIMELINE_ITEM* targetBox = nullptr;

		for (const auto& box : m_TimelineItems)
		{
			if (box.eLane == TIMELINE_LANE::STAGE && center >= box.iStartMs && center < box.iEndMs)
			{
				targetBox = &box;
			}
		}

		// 판단 4. targetBox의 멤버 strStageId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!targetBox)
		{
			message = "Move the complete Animation selection onto an existing Stage.";
			return false;
		}

		// 람다 사유: (1) 현재 읽기 사본에서 해당 행의 식별자 또는 표시 조건을 검사한다.
		const auto target = std::find_if(
			current.Stages.begin(),
			current.Stages.end(),
			[&](const auto& value)
			{
				return value.strStageId == targetBox->strStageId;
			});

		if (target == current.Stages.end())
		{
			return false;
		}

		size_t index = 0u;

		for (const auto& box : m_TimelineItems)
		{
			if (box.eLane == TIMELINE_LANE::ANIMATION && box.strStageId == target->strStageId &&
				box.strStableId != row->item.strStableId &&
				center >= int64_t(box.iStartMs) + (box.iEndMs - box.iStartMs) / 2u)
			{
				++index;
			}
		}

		if (!Transfer_AnimationOccurrence(current, *source, *target, row->item.strStableId, index, message))
		{
			return false;
		}
	}

	if (edit == TIMELINE_GROUP_EDIT::DELETE_BOXES)
	{
		return true;
	}

	VALTAN_PATTERN_VIEW current;

	if (!m_pBalanceTool->Get_ValtanPatternDraft(Pattern.strPatternId, current, message))
	{
		return false;
	}

	Invalidate_TimelineCache();
	Ensure_TimelineCache(&current);
	bool hasSnappedDelta = false;

	for (const auto* row : animations)
	{
		// 람다 사유: (1) 현재 읽기 사본에서 해당 행의 식별자 또는 표시 조건을 검사한다.
		const auto moved = std::find_if(
			m_TimelineItems.begin(),
			m_TimelineItems.end(),
			[&](const auto& box)
			{
				return box.eOwner == DETAIL_OWNER::ANIMATION && box.strStableId == row->item.strStableId;
			});

		if (moved == m_TimelineItems.end())
		{
			return false;
		}

		const int64_t actual = int64_t(moved->iStartMs) - row->item.iStartMs;

		if (hasSnappedDelta && actual != delta)
		{
			message =
				"Animation boxes snap to Sequence boundaries; this destination changes the selected spacing. Move a contiguous block or its whole Stage.";
			return false;
		}

		delta = actual;
		hasSnappedDelta = true;
		nextSelection.push_back(Timeline_SelectionKey(*moved));
	}

	for (const auto& row : rows)
	{
		if (row.item.eOwner == DETAIL_OWNER::ANIMATION)
		{
			continue;
		}

		if (!m_pBalanceTool->Get_ValtanPatternDraft(Pattern.strPatternId, current, message))
		{
			return false;
		}

		Invalidate_TimelineCache();
		Ensure_TimelineCache(&current);

		// 람다 사유: (1) 현재 읽기 사본에서 해당 행의 식별자 또는 표시 조건을 검사한다.
		const auto source = std::find_if(
			current.Stages.begin(),
			current.Stages.end(),
			[&](const auto& value)
			{
				return value.strStageId == row.item.strStageId;
			});

		if (source == current.Stages.end())
		{
			return false;
		}

		const int64_t requested = int64_t(row.item.iStartMs) + delta;

		if (requested < 0 || requested > 600000)
		{
			message = "The selected boxes exceed the Pattern clock.";
			return false;
		}

		const TIMELINE_ITEM* targetBox = nullptr;

		for (const auto& box : m_TimelineItems)
		{
			if (box.eLane == TIMELINE_LANE::STAGE && requested >= box.iStartMs && requested < box.iEndMs)
			{
				targetBox = &box;
			}
		}

		if (!targetBox)
		{
			message = "Every moved box must start inside a destination Stage.";
			return false;
		}

		// 람다 사유: (1) 현재 읽기 사본에서 해당 행의 식별자 또는 표시 조건을 검사한다.
		const auto target = std::find_if(
			current.Stages.begin(),
			current.Stages.end(),
			[&](const auto& value)
			{
				return value.strStageId == targetBox->strStageId;
			});

		if (target == current.Stages.end())
		{
			return false;
		}

		TIMELINE_SELECTION next = Timeline_SelectionKey(row.item);
		next.strStageId = target->strStageId;

		const uint32_t local = static_cast<uint32_t>(requested - targetBox->iStartMs);

		if (row.detached)
		{
			const string clipId = row.effect  ? row.effect->strClipOccurrenceId
								  : row.sound ? row.sound->strClipOccurrenceId
											  : row.v2->strClipOccurrenceId;

			// 람다 사유: (1) 현재 읽기 사본에서 해당 행의 식별자 또는 표시 조건을 검사한다.
			const auto clip = std::find_if(
				target->ClipOccurrences.begin(),
				target->ClipOccurrences.end(),
				[&](const auto& value)
				{
					return value.strClipOccurrenceId == clipId;
				});

			if (clip == target->ClipOccurrences.end())
			{
				message = "A selected cue did not land beside its moved Animation.";
				return false;
			}

			if (row.effect)
			{
				auto cue = *row.effect;
				cue.iPlaybackOffsetMs = ResolveEffectPlaybackOffsetMs(cue);
				cue.bHasPlaybackOffset = true;
				cue.strStageId = target->strStageId;
				cue.strActionId = target->strActionId;
				cue.iStageDurationMs = target->iDurationMs;
				cue.strBindingId = BuildNextCompositionEffectCueId(current, *target);
				cue.strOccurrenceId = cue.strBindingId + ".occurrence.01";

				if (!ValidateValtanEffectInvocationClock(m_pAnimationTool, *target, cue, message) ||
					!m_pBalanceTool->Add_ValtanStageEffectCue(
						current.strPatternId,
						target->strStageId,
						target->strActionId,
						cue,
						message))
				{
					return false;
				}

				next.strStableId = cue.strOccurrenceId;
			}
			else if (row.sound)
			{
				const auto& cue = *row.sound;
				VALTAN_PATTERN_SOUND_CUE_ROW_ID id;

				if (!m_pAnimationTool->Add_ValtanCompositionPatternSound(
						current,
						*target,
						clipId,
						cue.strSoundEvent,
						cue.iStartMs,
						cue.eRepeatPolicy,
						id,
						message,
						cue.bHasPlaybackOffset ? optional<uint32_t>{cue.iPlaybackOffsetMs} : nullopt,
						cue.bHasPlaybackDuration ? optional<uint32_t>{cue.iPlaybackDurationMs} : nullopt))
				{
					return false;
				}

				next.strStableId = id.strOccurrenceId;
			}
			else
			{
				auto cue = *row.v2;
				cue.strStageId = target->strStageId;
				cue.strActionId = target->strActionId;
				vector<string> ids;

				// 판단 5. BuildEffectV2BindingStableId도 cue를 사용하므로 먼저 Validate_EffectV2BindingClock의 결과를 확인한다. 이 경우에는
				// false를 반환한다.
				if (!Validate_EffectV2BindingClock(*target, cue, message) ||
					!CEffectV2Catalog::Get().Stage_AppendBossValtanBindings({cue}, ids, message))
				{
					return false;
				}

				cue.strBindingId = ids.front();
				next.strStableId = BuildEffectV2BindingStableId(cue, cue.strClipOccurrenceId);
			}
		}
		else if (row.effect)
		{
			const int64_t end = int64_t(row.item.iEndMs) + delta;

			if (row.effect->bHasSourceEnd && (end <= requested || end > 600000))
			{
				message = "The selected Effect end exceeds its clock.";
				return false;
			}

			if (!MoveValtanEffectInvocation(
					m_pAnimationTool,
					m_pBalanceTool,
					current,
					*source,
					*row.effect,
					m_TimelineItems,
					static_cast<uint32_t>(requested),
					next.strStageId,
					next.strStableId,
					message,
					row.effect->bHasSourceEnd ? optional<uint32_t>{static_cast<uint32_t>(end)} : nullopt))
			{
				return false;
			}
		}
		else if (row.sound)
		{
			if (!Apply_SoundTimelinePlacement(
					current,
					*source,
					*row.sound,
					static_cast<uint32_t>(requested),
					row.sound->bHasPlaybackOffset ? row.sound->iPlaybackOffsetMs : 0u,
					row.sound->bHasPlaybackDuration ? optional<uint32_t>{row.sound->iPlaybackDurationMs} : nullopt,
					message,
					false))
			{
				return false;
			}

			next.strStageId = m_strSelectedStageId;
		}
		else if (row.v2)
		{
			auto cue = *row.v2;
			cue.strStageId = target->strStageId;
			cue.strActionId = target->strActionId;
			cue.iStartMs = local;

			if (cue.eClockBasis == EFFECT_V2_CLOCK_BASIS::CLIP_OCCURRENCE)
			{
				const TIMELINE_ITEM* clipBox = nullptr;

				for (const auto& box : m_TimelineItems)
				{
					if (box.eLane == TIMELINE_LANE::ANIMATION && box.strStageId == target->strStageId &&
						requested >= box.iStartMs && requested < box.iEndMs)
					{
						clipBox = &box;
					}
				}

				if (!clipBox)
				{
					message = "A moved linked V2 Effect needs an Animation at its start.";
					return false;
				}

				// 람다 사유: (1) 현재 읽기 사본에서 해당 행의 식별자 또는 표시 조건을 검사한다.
				const auto clip = std::find_if(
					target->ClipOccurrences.begin(),
					target->ClipOccurrences.end(),
					[&](const auto& value)
					{
						return value.strClipOccurrenceId == clipBox->strStableId;
					});

				// 판단 6. clip->fPlayRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
				if (clip == target->ClipOccurrences.end() || !std::isfinite(clip->fPlayRate) || clip->fPlayRate <= 0.f)
				{
					return false;
				}

				cue.strClipOccurrenceId = clip->strClipOccurrenceId;
				cue.iStartMs =
					clip->iSourceStartMs +
					static_cast<uint32_t>(std::llround((requested - clipBox->iStartMs) * double(clip->fPlayRate)));
			}

			if (!Validate_EffectV2BindingClock(*target, cue, message) ||
				!CEffectV2Catalog::Get().Stage_MoveBossValtanBinding(
					EFFECT_V2_STAGE_BINDING_KEY::From_Binding(*row.v2),
					cue.strStageId,
					cue.strActionId,
					cue.strClipOccurrenceId,
					cue.iStartMs,
					message))
			{
				return false;
			}

			next.strStableId = BuildEffectV2BindingStableId(cue, cue.strClipOccurrenceId);
		}
		else if (row.collider)
		{
			CBalanceTool::PATTERN_STAGE_EDIT candidate;

			if (!m_pBalanceTool->Get_ValtanStageDraft(current.strPatternId, target->strStageId, candidate, message))
			{
				return false;
			}

			uint32_t first = 0u, last = 0u;

			if (!ResolveValtanColliderScheduleEndpoints(*row.collider, first, last, message))
			{
				return false;
			}

			const uint64_t end = uint64_t(local) + last - first;

			if (local >= candidate.durationMs || end > candidate.durationMs ||
				(!row.collider->hasHitActivation && end == candidate.durationMs))
			{
				message = "The entire moved Collider schedule must fit its destination Stage.";
				return false;
			}

			if (source->strStageId == target->strStageId)
			{
				if (!TranslateValtanColliderSchedule(candidate, int64_t(local) - first, message))
				{
					return false;
				}
			}
			else
			{
				if (!Clear_EditableCollider(Pattern, source->strStageId, message) ||
					!BuildValtanColliderPasteDraft(*row.collider, local, candidate, message))
				{
					return false;
				}
			}

			if (!m_pBalanceTool->Set_ValtanStageDraft(current.strPatternId, target->strStageId, candidate, message))
			{
				return false;
			}

			next.strStableId = target->strStageId + "/collider";
		}

		nextSelection.push_back(std::move(next));
	}

	return true;
}

bool CValtanActionWorkbench::Clear_EditableCollider(
	const VALTAN_PATTERN_VIEW& Pattern, const string& stageId, string& message)
{
	CBalanceTool::PATTERN_STAGE_EDIT candidate, empty;

	if (!m_pBalanceTool->Get_ValtanStageDraft(Pattern.strPatternId, stageId, candidate, message))
	{
		return false;
	}

	// 판단 1. 콜라이더가 보이는 것과 이 도구에서 제거할 수 있는 것은 별개다. 현재 단계의 원본 초안에 삭제 권한이
	// 확인되어야 제거를 진행한다.
	if (!candidate.colliderRemoveAdmitted)
	{
		message = "The selected Collider is a required gameplay owner and cannot be removed or transferred.";
		return false;
	}

	empty.hitShape = "NONE";
	CopyValtanColliderFields(empty, candidate);

	return m_pBalanceTool->Set_ValtanStageDraft(Pattern.strPatternId, stageId, candidate, message);
}

bool_t CValtanActionWorkbench::Duplicate_SelectedTimelineBox(
	const VALTAN_PATTERN_VIEW& Pattern, const VALTAN_STAGE_VIEW& Stage, string& strOutStatus)
{
	if (m_TimelineSelection.size() > 1u)
	{
		return Execute_CompositionEdit(COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION, strOutStatus);
	}

	if (m_eDetailOwner == DETAIL_OWNER::GAMEPLAY_STAGE && m_strSelectedStableId == Stage.strStageId + "/collider")
	{
		return Execute_CompositionEdit(COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION, strOutStatus);
	}

	const auto SelectedV2 = std::find_if(
		m_TimelineItems.begin(),
		m_TimelineItems.end(),
		[this, &Pattern, &Stage](const TIMELINE_ITEM& Item)
		{
			return Item.bEffectV2Binding && Item.strPatternId == Pattern.strPatternId &&
				   Item.strStageId == Stage.strStageId && Item.strStableId == m_strSelectedStableId;
		});

	if (m_TimelineItems.end() != SelectedV2)
	{
		const shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> pSnapshot = CEffectV2Catalog::Get().Get_Snapshot();

		const EFFECT_V2_BINDING* const pSourceBinding =
			nullptr == pSnapshot
				? nullptr
				: ResolveEffectV2Binding(*pSnapshot, SelectedV2->strStableId, SelectedV2->strEffectV2ClipOccurrenceId);

		// 판단 1. pSourceBinding의 멤버 eClockBasis에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == pSourceBinding)
		{
			strOutStatus =
				"V2 Duplicate lost its exact saved binding row. Refresh Effect Resources and select the box again.";
			return false;
		}

		if (0u == Stage.iDurationMs)
		{
			strOutStatus = "V2 Duplicate requires a non-empty Stage clock.";
			return false;
		}

		const uint32_t iMaximumClockMs =
			EFFECT_V2_CLOCK_BASIS::STAGE == pSourceBinding->eClockBasis ? Stage.iDurationMs - 1u : 600000u;
		const uint32_t iSourceClockMs = (std::min)(SelectedV2->iEffectV2BindingStartMs, iMaximumClockMs);
		const uint32_t iDuplicateStartMs = iSourceClockMs < iMaximumClockMs ? iSourceClockMs + 1u : iSourceClockMs - 1u;
		EFFECT_V2_BINDING Candidate = *pSourceBinding;
		Candidate.iStartMs = iDuplicateStartMs;

		if (!Validate_EffectV2BindingClock(Stage, Candidate, strOutStatus))
		{
			return false;
		}

		const EFFECT_V2_STAGE_BINDING_KEY Key = EFFECT_V2_STAGE_BINDING_KEY::From_StageBinding(*pSourceBinding);

		if (!CEffectV2Catalog::Get().Stage_DuplicateBossValtanStageBinding(Key, iDuplicateStartMs, strOutStatus))
		{
			return false;
		}

		m_iEffectV2CatalogRevision = CEffectV2Catalog::Get().Get_Revision();
		m_eDetailOwner = DETAIL_OWNER::EFFECT;

		const auto UpdatedSnapshot = CEffectV2Catalog::Get().Get_Snapshot();

		if (UpdatedSnapshot)
		{
			for (const EFFECT_V2_BINDING& Binding : UpdatedSnapshot->Get_BossValtanBindings())
			{
				const bool Existed = std::any_of(
					pSnapshot->Get_BossValtanBindings().begin(),
					pSnapshot->Get_BossValtanBindings().end(),
					[&Binding](const EFFECT_V2_BINDING& Previous)
					{
						return Previous.strBindingId == Binding.strBindingId;
					});

				if (!Existed)
				{
					m_strSelectedStableId =
						BuildEffectV2BindingStableId(Binding, SelectedV2->strEffectV2ClipOccurrenceId);
					break;
				}
			}
		}

		Refresh_EffectV2LocalPreviewAfterMutation(&Pattern, strOutStatus);
		return true;
	}

	switch (m_eDetailOwner)
	{
	case DETAIL_OWNER::ANIMATION:
		return Duplicate_AnimationOccurrence(Pattern, Stage, m_strSelectedStableId, strOutStatus);
	case DETAIL_OWNER::EFFECT:
	{
		// 판단 2. m_pBalanceTool의 멤버 Add_ValtanStageEffectCue에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == m_pBalanceTool)
		{
			strOutStatus = "Effect Duplicate requires the typed Pattern owner.";
			return false;
		}

		const size_t iMatchCount = static_cast<size_t>(std::count_if(
			Stage.ProductCues.begin(),
			Stage.ProductCues.end(),
			[this](const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue)
			{
				return Cue.strOccurrenceId == m_strSelectedStableId;
			}));
		const auto Found = std::find_if(
			Stage.ProductCues.begin(),
			Stage.ProductCues.end(),
			[this](const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue)
			{
				return Cue.strOccurrenceId == m_strSelectedStableId;
			});

		// 판단 3. Stage.ProductCues의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (1u != iMatchCount || Stage.ProductCues.end() == Found)
		{
			strOutStatus = "Effect Duplicate requires one exact selected invocation box.";
			return false;
		}

		VALTAN_PRODUCT_EFFECT_CUE_VIEW Duplicate = *Found;
		Duplicate.iPlaybackOffsetMs = ResolveEffectPlaybackOffsetMs(*Found);
		Duplicate.bHasPlaybackOffset = true;
		Duplicate.strBindingId = BuildNextCompositionEffectCueId(Pattern, Stage);

		// 판단 4. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
		if (Duplicate.strBindingId.empty())
		{
			strOutStatus = "Effect Duplicate rejected: no free stable invocation ID is available.";
			return false;
		}

		Duplicate.strOccurrenceId = Duplicate.strBindingId + ".occurrence.01";

		if (!m_pBalanceTool->Add_ValtanStageEffectCue(
				Pattern.strPatternId,
				Stage.strStageId,
				Stage.strActionId,
				Duplicate,
				strOutStatus))
		{
			return false;
		}

		m_eDetailOwner = DETAIL_OWNER::EFFECT;
		m_strSelectedStableId = Duplicate.strOccurrenceId;
		m_strEffectEditIdentity.clear();
		Invalidate_TimelineCache();
		strOutStatus =
			"Duplicated the selected Effect box at the same exact occurrence time; drag or trim the copy, then Save.";
		Refresh_PatternLocalPreviewAfterMutation(&Pattern, strOutStatus);
		return true;
	}
	case DETAIL_OWNER::SOUND:
	{
		if (nullptr == m_pAnimationTool)
		{
			strOutStatus = "Sound Duplicate requires the typed Sound owner.";
			return false;
		}

		bool_t bDirty = false;
		string DraftStatus;
		const VALTAN_PATTERN_SOUND_CUE_DOCUMENT* const pSounds =
			m_pAnimationTool->Get_ValtanCompositionPatternSoundDraft(bDirty, DraftStatus);

		if (nullptr == pSounds)
		{
			strOutStatus = std::move(DraftStatus);
			return false;
		}

		const auto Found = std::find_if(
			pSounds->Cues.begin(),
			pSounds->Cues.end(),
			[this, &Pattern, &Stage](const VALTAN_PATTERN_SOUND_CUE& Cue)
			{
				return Cue.strOccurrenceId == m_strSelectedStableId && Cue.strPatternId == Pattern.strPatternId &&
					   Cue.strStageId == Stage.strStageId && Cue.strActionId == Stage.strActionId;
			});

		if (pSounds->Cues.end() == Found)
		{
			strOutStatus = "Sound Duplicate requires one exact selected Sound box.";
			return false;
		}

		VALTAN_PATTERN_SOUND_CUE_ROW_ID Created;

		if (!m_pAnimationTool->Add_ValtanCompositionPatternSound(
				Pattern,
				Stage,
				Found->strClipOccurrenceId,
				Found->strSoundEvent,
				Found->iStartMs,
				Found->eRepeatPolicy,
				Created,
				strOutStatus,
				Found->bHasPlaybackOffset ? optional<uint32_t>{Found->iPlaybackOffsetMs} : nullopt,
				Found->bHasPlaybackDuration ? optional<uint32_t>{Found->iPlaybackDurationMs} : nullopt))
		{
			return false;
		}

		m_eDetailOwner = DETAIL_OWNER::SOUND;
		m_strSelectedStableId = Created.strOccurrenceId;
		Refresh_PatternLocalPreviewAfterMutation(&Pattern, strOutStatus);
		m_strSoundStatus = strOutStatus;
		return true;
	}
	default:
		strOutStatus = "Duplicate is available for a selected Animation, Effect, or Sound box.";
		return false;
	}
}

// 호출 위치 · CValtanActionWorkbench::Apply_TimelineGroupEdit
// 다중 선택한 단계들의 순서를 편집 문서에서 이동한다.
bool_t CValtanActionWorkbench::Move_SelectedStages(
	const VALTAN_PATTERN_VIEW& Pattern, const int64_t deltaMs, string& status)
{
	// 판단 1. m_pBalanceTool의 멤버 Apply_ValtanCompositionDraftTransaction에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_pBalanceTool || !Can_MutateValtanView(m_eAdmission) || !Pattern.bManualServerTest)
	{
		status = "Stage drag requires an admitted manual Pattern.";
		return false;
	}

	set<string> selected;

	for (const auto& key : m_TimelineSelection)
	{
		if (key.strPatternId == Pattern.strPatternId && key.eOwner == DETAIL_OWNER::GAMEPLAY_STAGE &&
			key.strStableId == key.strStageId)
		{
			selected.insert(key.strStageId);
		}
	}

	if (selected.empty() && m_eDetailOwner == DETAIL_OWNER::GAMEPLAY_STAGE &&
		m_strSelectedStableId == m_strSelectedStageId)
	{
		selected.insert(m_strSelectedStageId);
	}

	// 판단 2. selected에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (selected.empty())
	{
		status = "Select a Stage box to reorder it.";
		return false;
	}

	for (const auto& key : m_TimelineSelection)
	{
		if (key.strPatternId != Pattern.strPatternId || !selected.contains(key.strStageId))
		{
			status =
				"Stage drag reorders whole Stages and their owned boxes. Deselect boxes belonging to other Stages, or select their Stage too; draft preserved.";
			return false;
		}
	}

	const VALTAN_PATTERN_VIEW original = Pattern;
	vector<string> moved, remaining, before;
	vector<int64_t> remainingMidpoints;
	int64_t cursor = 0, firstMidpoint = -1;

	// 판단 3. before에 넣을 값은 original.Stages의 각 항목에서 가져온다.
	for (const auto& row : original.Stages)
	{
		before.push_back(row.strStageId);

		if (selected.contains(row.strStageId))
		{
			moved.push_back(row.strStageId);

			if (firstMidpoint < 0)
			{
				firstMidpoint = cursor + row.iDurationMs / 2u;
			}
		}
		else
		{
			remaining.push_back(row.strStageId);
			remainingMidpoints.push_back(cursor + row.iDurationMs / 2u);
		}

		cursor += row.iDurationMs;
	}

	if (moved.size() != selected.size())
	{
		status = "A selected Stage changed before the drag completed; draft preserved.";
		return false;
	}

	// 판단 4. remaining에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
	if (!deltaMs || remaining.empty())
	{
		status = "Stage order is unchanged.";
		return false;
	}

	const int64_t dropMidpoint = firstMidpoint + deltaMs;
	size_t insertion = 0u;

	while (insertion < remainingMidpoints.size() && dropMidpoint >= remainingMidpoints[insertion])
	{
		++insertion;
	}

	auto after = remaining;
	after.insert(after.begin() + static_cast<ptrdiff_t>(insertion), moved.begin(), moved.end());

	if (after == before)
	{
		status = "Stage order is unchanged; drag across another Stage to reorder.";
		return false;
	}

	VALTAN_PATTERN_VIEW candidate;
	const bool applied = m_pBalanceTool->Apply_ValtanCompositionDraftTransaction(
		[&](string& diagnostic)
		{
			string anchor = insertion < remaining.size() ? remaining[insertion] : remaining.back();
			const bool beforeAnchor = insertion < remaining.size();

			for (const auto& id : moved)
			{
				if (!m_pBalanceTool
						 ->Move_ValtanManualStage(original.strPatternId, id, anchor, beforeAnchor, diagnostic))
				{
					return false;
				}

				if (!beforeAnchor)
				{
					anchor = id;
				}
			}

			return m_pBalanceTool->Get_ValtanPatternDraft(original.strPatternId, candidate, diagnostic);
		},
		status);

	if (!applied)
	{
		status = "Stage drag rejected; the entire draft was preserved. " + status;
		return false;
	}

	m_BossPatternOutcomeOverrides.clear();
	++m_iBossPatternRouteGeneration;
	m_strEffectEditIdentity.clear();
	m_bAuthoringDraftDirty = m_pBalanceTool->Is_ValtanDraftDirty();
	Invalidate_EffectivePatternCache();
	Invalidate_TimelineCache();
	status =
		"Reordered " + std::to_string(moved.size()) +
		" Stage(s) with their Animation, Effect, Sound and Collider; IDs and local timing are preserved. Save when ready.";
	Refresh_PatternLocalPreviewAfterMutation(&candidate, status);

	return true;
}

// 직접 호출 · CValtanActionWorkbench::Apply_CompositionSequencerEdits(ValtanActionWorkbench_Composition.cpp)
bool_t CValtanActionWorkbench::Reorder_SelectedStages(
	const VALTAN_PATTERN_VIEW& Pattern, const int32_t direction, string& status)
{
	// 판단 1. m_pBalanceTool의 멤버 Apply_ValtanCompositionDraftTransaction에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_pBalanceTool || !m_pAnimationTool || !Can_MutateValtanView(m_eAdmission) || !Pattern.bManualServerTest ||
		m_pBalanceTool->Is_ValtanSaveJobBlockingAuthoring() || m_pBalanceTool->Is_ServerRuntimeSetPublishRunning() ||
		m_pAnimationTool->Is_ValtanCompositionPatternTransactionActive())
	{
		status = "Earlier/Later requires an admitted, idle manual Pattern.";
		return false;
	}

	if (!direction || Pattern.Stages.empty())
	{
		status = "Select Stage or Animation boxes and a move direction.";
		return false;
	}

	const VALTAN_PATTERN_VIEW original = Pattern;
	set<string> selected;
	const auto selectOwner =
		[&](const string& patternId, const string& stageId, const DETAIL_OWNER owner, const string& stableId)
	{
		const auto stage = std::find_if(
			original.Stages.begin(),
			original.Stages.end(),
			[&](const auto& row)
			{
				return row.strStageId == stageId;
			});

		if (patternId != original.strPatternId || stage == original.Stages.end())
		{
			return false;
		}

		const bool stageBox = owner == DETAIL_OWNER::GAMEPLAY_STAGE && stableId == stageId;
		const bool animationBox =
			owner == DETAIL_OWNER::ANIMATION && std::any_of(
													stage->ClipOccurrences.begin(),
													stage->ClipOccurrences.end(),
													[&](const auto& clip)
													{
														return clip.strClipOccurrenceId == stableId;
													});

		if (!stageBox && !animationBox)
		{
			return false;
		}

		selected.insert(stageId);
		return true;
	};

	if (m_TimelineSelection.empty())
	{
		if (!selectOwner(m_strSelectedPatternId, m_strSelectedStageId, m_eDetailOwner, m_strSelectedStableId))
		{
			status = "Select Stage or Animation boxes for Earlier/Later.";
			return false;
		}
	}
	else
	{
		for (const auto& key : m_TimelineSelection)
		{
			if (!selectOwner(key.strPatternId, key.strStageId, key.eOwner, key.strStableId))
			{
				status =
					"Earlier/Later reorders Stage and Animation selections. Select only those boxes; draft and selection preserved.";
				return false;
			}
		}
	}

	if (selected.contains(direction < 0 ? original.Stages.front().strStageId : original.Stages.back().strStageId))
	{
		status = "Selected Stages are already at that edge; draft and selection preserved.";
		return false;
	}

	VALTAN_PATTERN_VIEW candidate;

	// 람다 사유: (1) 현재 읽기 사본에서 해당 행의 식별자 또는 표시 조건을 검사한다.
	const bool applied = m_pBalanceTool->Apply_ValtanCompositionDraftTransaction(
		[&](string& diagnostic)
		{
			return Stage_ReorderedTimelineStages(original, selected, direction, candidate, diagnostic);
		},
		status);

	if (!applied)
	{
		status = "Earlier/Later rejected; the entire draft and selection were preserved. " + status;
		return false;
	}

	m_BossPatternOutcomeOverrides.clear();
	++m_iBossPatternRouteGeneration;
	m_strEffectEditIdentity.clear();
	m_bAuthoringDraftDirty = m_pBalanceTool->Is_ValtanDraftDirty();
	Invalidate_EffectivePatternCache();
	Invalidate_TimelineCache();
	status =
		"Moved " + std::to_string(selected.size()) +
		(direction < 0 ? " Stage(s) one slot earlier" : " Stage(s) one slot later") +
		" with their Animation, Effect, Sound and Collider. Selection and local timing are preserved. Save when ready.";
	Refresh_PatternLocalPreviewAfterMutation(&candidate, status);

	return true;
}

bool CValtanActionWorkbench::Stage_ReorderedTimelineStages(
	const VALTAN_PATTERN_VIEW& original,
	const set<string>& selected,
	int32_t direction,
	VALTAN_PATTERN_VIEW& candidate,
	string& diagnostic)
{
	// 이동 방향 쪽부터 방문해 연속 선택 묶음마다 이웃 하나만 넘도록 한다.
	vector<string> order;

	// 판단 1. order에 넣을 값은 original.Stages의 각 항목에서 가져온다.
	for (const auto& row : original.Stages)
	{
		order.push_back(row.strStageId);
	}

	if (direction < 0)
	{
		for (size_t index = 1u; index < order.size(); ++index)
		{
			if (selected.contains(order[index]) && !selected.contains(order[index - 1u]))
			{
				if (!m_pBalanceTool->Move_ValtanManualStage(
						original.strPatternId,
						order[index],
						order[index - 1u],
						true,
						diagnostic))
				{
					return false;
				}

				std::swap(order[index], order[index - 1u]);
			}
		}
	}
	else
	{
		for (size_t index = order.size() - 1u; index > 0u; --index)
		{
			if (selected.contains(order[index - 1u]) && !selected.contains(order[index]))
			{
				if (!m_pBalanceTool->Move_ValtanManualStage(
						original.strPatternId,
						order[index - 1u],
						order[index],
						false,
						diagnostic))
				{
					return false;
				}

				std::swap(order[index - 1u], order[index]);
			}
		}
	}

	return m_pBalanceTool->Get_ValtanPatternDraft(original.strPatternId, candidate, diagnostic);
}

// 다중 선택한 단계와 해당 선택 상태를 문서에서 제거한다.
bool_t CValtanActionWorkbench::Delete_SelectedStages(const VALTAN_PATTERN_VIEW& Pattern, string& strOutStatus)
{
	// 판단 1. m_pBalanceTool의 멤버 Apply_ValtanCompositionDraftTransaction에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_pBalanceTool || !m_pAnimationTool)
	{
		return false;
	}

	const auto savedSelection = m_TimelineSelection;
	const auto savedShakes = m_PatternShakes;
	set<string> stageIds;

	for (const auto& key : savedSelection)
	{
		if (key.strPatternId == Pattern.strPatternId && key.eOwner == DETAIL_OWNER::GAMEPLAY_STAGE &&
			key.strStableId == key.strStageId)
		{
			stageIds.insert(key.strStageId);
		}
	}

	for (const auto& key : savedSelection)
	{
		if (!stageIds.contains(key.strStageId))
		{
			strOutStatus =
				"Stage group Delete requires whole Stages and their owned boxes; remove unrelated box selections or select their Stage. Draft preserved.";
			return false;
		}
	}

	// 판단 2. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (stageIds.empty())
	{
		return false;
	}

	const VALTAN_PATTERN_VIEW original = Pattern;
	const auto savedPattern = m_strSelectedPatternId, savedStage = m_strSelectedStageId,
			   savedStable = m_strSelectedStableId;
	const auto savedOwner = m_eDetailOwner;
	const auto savedEffectIdentity = m_strEffectEditIdentity;
	const auto savedOverrides = m_BossPatternOutcomeOverrides;
	const auto savedRouteGeneration = m_iBossPatternRouteGeneration;
	const auto savedEffectRevision = m_iEffectV2CatalogRevision;
	const auto savedDirty = m_bAuthoringDraftDirty;
	VALTAN_PATTERN_VIEW candidate;
	const bool applied = CEffectV2Catalog::Get().Apply_BossValtanBindingDraftTransaction(
		[&](string& effectStatus)
		{
			return m_pAnimationTool->Apply_ValtanCompositionPatternSoundDraftTransaction(
				[&](string& soundStatus)
				{
					return m_pBalanceTool->Apply_ValtanCompositionDraftTransaction(
						[&](string& status)
						{
							for (const auto& source : original.Stages)
							{
								if (!stageIds.contains(source.strStageId))
								{
									continue;
								}

								if (!m_pBalanceTool->Get_ValtanPatternDraft(original.strPatternId, candidate, status))
								{
									return false;
								}

								const auto stage = std::find_if(
									candidate.Stages.begin(),
									candidate.Stages.end(),
									[&](const auto& row)
									{
										return row.strStageId == source.strStageId;
									});

								if (stage == candidate.Stages.end() ||
									!Delete_SelectedStage(candidate, *stage, status, false))
								{
									return false;
								}
							}

							return m_pBalanceTool->Get_ValtanPatternDraft(original.strPatternId, candidate, status);
						},
						soundStatus);
				},
				effectStatus);
		},
		strOutStatus);

	if (!applied)
	{
		m_PatternShakes = savedShakes;
		m_TimelineSelection = savedSelection;
		m_strSelectedPatternId = savedPattern;
		m_strSelectedStageId = savedStage;
		m_strSelectedStableId = savedStable;
		m_eDetailOwner = savedOwner;
		m_strEffectEditIdentity = savedEffectIdentity;
		m_BossPatternOutcomeOverrides = savedOverrides;
		m_iBossPatternRouteGeneration = savedRouteGeneration;
		m_iEffectV2CatalogRevision = savedEffectRevision;
		m_bAuthoringDraftDirty = savedDirty;
		Invalidate_EffectivePatternCache();
		Invalidate_TimelineCache();
		strOutStatus = "Stage group Delete rejected; all drafts were preserved. " + strOutStatus;
		return false;
	}

	strOutStatus =
		"Deleted " + std::to_string(stageIds.size()) +
		" selected Stage(s) and their owned resources. If all were selected, the final Stage remains empty. Save when ready.";
	Refresh_PatternLocalPreviewAfterMutation(&candidate, strOutStatus);

	return true;
}

// 호출 위치 · CValtanActionWorkbench::Delete_SelectedStages
bool_t CValtanActionWorkbench::Delete_SelectedStage(
	const VALTAN_PATTERN_VIEW& Pattern,
	const VALTAN_STAGE_VIEW& Stage,
	string& strOutStatus,
	const bool_t bRefreshPreview)
{
	// 판단 1. m_pBalanceTool의 멤버 Apply_ValtanCompositionDraftTransaction에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_pBalanceTool || !m_pAnimationTool || !Can_MutateValtanView(m_eAdmission) ||
		m_pBalanceTool->Is_ValtanSaveJobBlockingAuthoring() || m_pBalanceTool->Is_ServerRuntimeSetPublishRunning() ||
		m_pAnimationTool->Is_ValtanCompositionPatternTransactionActive())
	{
		strOutStatus = "Stage Delete requires an admitted, idle draft.";
		return false;
	}

	// 값 복사본은 Balance transaction과 cache/preview 갱신 뒤에도 살아 있다.
	const VALTAN_PATTERN_VIEW original = Pattern;
	const VALTAN_STAGE_VIEW removed = Stage;

	if (!m_bPatternShakesReady)
	{
		strOutStatus = "Stage Delete requires the Camera Shake dependency source; draft preserved. " + m_strShakeStatus;
		return false;
	}

	auto candidateShakes = m_PatternShakes;

	if (!CValtanPatternShakeCueDocument::Remove_StageDraft(
			candidateShakes,
			original.strPatternId,
			removed.strStageId,
			strOutStatus))
	{
		return false;
	}

	bool_t soundDirty = false;
	const auto* sounds = m_pAnimationTool->Get_ValtanCompositionPatternSoundDraft(soundDirty, strOutStatus);
	const auto effects = CEffectV2Catalog::Get().Get_Snapshot();

	if (!sounds || !effects || !effects->Is_Ready() || !effects->Can_MutateBossValtanBindings())
	{
		strOutStatus =
			"Stage Delete requires the complete Sound and Effect resource views; draft preserved. " + strOutStatus;
		return false;
	}

	vector<VALTAN_PATTERN_SOUND_CUE_ROW_ID> soundRows;
	vector<EFFECT_V2_STAGE_BINDING_KEY> effectRows;

	// 판단 2. soundRows에 넣을 값은 sounds->Cues의 각 항목에서 가져온다.
	for (const auto& cue : sounds->Cues)
	{
		if (cue.strPatternId == original.strPatternId && cue.strStageId == removed.strStageId)
		{
			if (cue.strActionId != removed.strActionId)
			{
				strOutStatus = "Stage Delete found a stale Sound owner; draft preserved.";
				return false;
			}

			soundRows.push_back({cue.strBindingId, cue.strOccurrenceId});
		}
	}

	for (const auto& binding : effects->Get_BossValtanBindings())
	{
		if (binding.strPatternId == original.strPatternId && binding.strStageId == removed.strStageId)
		{
			if (binding.strActionId != removed.strActionId)
			{
				strOutStatus = "Stage Delete found a stale Effect owner; draft preserved.";
				return false;
			}

			effectRows.push_back(EFFECT_V2_STAGE_BINDING_KEY::From_Binding(binding));
		}
	}

	VALTAN_PATTERN_VIEW candidate;
	const bool applied = m_pAnimationTool->Apply_ValtanCompositionPatternSoundDraftTransaction(
		[&](string& diagnostic)
		{
			return m_pBalanceTool->Apply_ValtanCompositionDraftTransaction(
				[&](string& message)
				{
					if (!m_pBalanceTool->Remove_ValtanManualStage(original.strPatternId, removed.strStageId, message))
					{
						return false;
					}

					for (const auto& row : soundRows)
					{
						if (!m_pAnimationTool->Remove_ValtanCompositionPatternSound(original, removed, row, message))
						{
							return false;
						}
					}

					if (!m_pBalanceTool->Get_ValtanPatternDraft(original.strPatternId, candidate, message))
					{
						return false;
					}

					// 마지막에 V2 후보 하나를 commit한다. 어느 단계든 실패하면 Balance와 Sound는
					// 무관한 편집을 포함한 직전 전체 draft로 rollback한다.
					return CEffectV2Catalog::Get().Stage_RemoveBossValtanBindings(effectRows, message);
				},
				diagnostic);
		},
		strOutStatus);

	if (!applied)
	{
		return false;
	}

	m_PatternShakes = std::move(candidateShakes);

	const auto previous = std::find_if(
		original.Stages.begin(),
		original.Stages.end(),
		[&](const auto& row)
		{
			return row.strStageId == removed.strStageId;
		});
	const size_t next =
		(std::min)(static_cast<size_t>(previous - original.Stages.begin()), candidate.Stages.size() - 1u);

	m_strSelectedPatternId = original.strPatternId;
	m_strSelectedStageId = candidate.Stages[next].strStageId;
	m_strSelectedStableId = m_strSelectedStageId;
	m_eDetailOwner = DETAIL_OWNER::GAMEPLAY_STAGE;
	m_TimelineSelection.clear();
	m_strEffectEditIdentity.clear();
	m_BossPatternOutcomeOverrides.clear();
	++m_iBossPatternRouteGeneration;
	m_iEffectV2CatalogRevision = CEffectV2Catalog::Get().Get_Revision();
	Invalidate_EffectivePatternCache();
	Invalidate_TimelineCache();
	m_bAuthoringDraftDirty = m_pBalanceTool->Is_ValtanDraftDirty();
	strOutStatus =
		(original.Stages.size() == 1u ? "Cleared the final Stage; an empty 1000 ms Stage remains. "
									  : "Deleted Stage " + removed.strStageId + "; following Stages close the gap. ") +
		string("Its Animation, Collider, Effect, Sound and Camera resources were removed together. Save when ready.");

	if (bRefreshPreview)
	{
		Refresh_PatternLocalPreviewAfterMutation(&candidate, strOutStatus);
	}

	return true;
}

bool_t CValtanActionWorkbench::Delete_SelectedTimelineBox(
	const VALTAN_PATTERN_VIEW& Pattern, const VALTAN_STAGE_VIEW& Stage, string& strOutStatus)
{
	if (m_TimelineSelection.size() > 1u)
	{
		return Apply_TimelineGroupEdit(Pattern, TIMELINE_GROUP_EDIT::DELETE_BOXES, 0, strOutStatus);
	}

	if (m_eDetailOwner == DETAIL_OWNER::GAMEPLAY_STAGE && m_strSelectedStableId == Stage.strStageId + "/collider")
	{
		const auto previous = m_TimelineSelection;

		m_TimelineSelection = {
			{Pattern.strPatternId, Stage.strStageId, m_strSelectedStableId, DETAIL_OWNER::GAMEPLAY_STAGE}};

		const bool applied = Apply_TimelineGroupEdit(Pattern, TIMELINE_GROUP_EDIT::DELETE_BOXES, 0, strOutStatus);

		if (!applied)
		{
			m_TimelineSelection = previous;
		}

		return applied;
	}

	const auto SelectedV2 = std::find_if(
		m_TimelineItems.begin(),
		m_TimelineItems.end(),
		[this, &Pattern, &Stage](const TIMELINE_ITEM& Item)
		{
			return Item.bEffectV2Binding && Item.strPatternId == Pattern.strPatternId &&
				   Item.strStageId == Stage.strStageId && Item.strStableId == m_strSelectedStableId;
		});

	if (m_TimelineItems.end() != SelectedV2)
	{
		const shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> pSnapshot = CEffectV2Catalog::Get().Get_Snapshot();

		const EFFECT_V2_BINDING* const pSourceBinding =
			nullptr == pSnapshot
				? nullptr
				: ResolveEffectV2Binding(*pSnapshot, SelectedV2->strStableId, SelectedV2->strEffectV2ClipOccurrenceId);

		if (nullptr == pSourceBinding)
		{
			strOutStatus =
				"V2 Delete lost its exact saved binding row. Refresh Effect Resources and select the box again.";
			return false;
		}

		const EFFECT_V2_STAGE_BINDING_KEY Key = EFFECT_V2_STAGE_BINDING_KEY::From_StageBinding(*pSourceBinding);

		if (!CEffectV2Catalog::Get().Stage_RemoveBossValtanStageBinding(Key, strOutStatus))
		{
			return false;
		}

		m_iEffectV2CatalogRevision = CEffectV2Catalog::Get().Get_Revision();
		m_strSelectedStableId = Stage.strStageId;
		m_strEffectEditIdentity.clear();
		Refresh_EffectV2LocalPreviewAfterMutation(&Pattern, strOutStatus);
		return true;
	}

	switch (m_eDetailOwner)
	{
	case DETAIL_OWNER::ANIMATION:
	{
		const string patternId = Pattern.strPatternId;

		if (!Remove_AnimationOccurrence(Pattern, Stage, m_strSelectedStableId, strOutStatus))
		{
			return false;
		}

		VALTAN_PATTERN_VIEW candidate;
		string draftStatus;

		if (m_pBalanceTool->Get_ValtanPatternDraft(patternId, candidate, draftStatus))
		{
			Refresh_PatternLocalPreviewAfterMutation(&candidate, strOutStatus);
		}

		return true;
	}
	case DETAIL_OWNER::EFFECT:
	{
		// 판단 1. m_pBalanceTool의 멤버 Remove_ValtanStageEffectCue에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == m_pBalanceTool)
		{
			strOutStatus = "Effect Delete requires the typed Pattern owner.";
			return false;
		}

		const auto Found = std::find_if(
			Stage.ProductCues.begin(),
			Stage.ProductCues.end(),
			[this](const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue)
			{
				return Cue.strOccurrenceId == m_strSelectedStableId;
			});

		if (Stage.ProductCues.end() == Found)
		{
			strOutStatus = "Effect Delete requires one exact invocation box.";
			return false;
		}

		if (!m_pBalanceTool->Remove_ValtanStageEffectCue(
				Pattern.strPatternId,
				Stage.strStageId,
				Stage.strActionId,
				Found->strBindingId,
				Found->strOccurrenceId,
				Found->strEffectAssetId,
				Found->strClipOccurrenceId,
				strOutStatus))
		{
			return false;
		}

		m_strSelectedStableId = Stage.strStageId;
		m_strEffectEditIdentity.clear();
		Refresh_PatternLocalPreviewAfterMutation(&Pattern, strOutStatus);
		return true;
	}
	case DETAIL_OWNER::SOUND:
	{
		if (nullptr == m_pAnimationTool)
		{
			strOutStatus = "Sound Delete requires the typed Sound owner.";
			return false;
		}

		bool_t bDirty = false;
		string DraftStatus;
		const VALTAN_PATTERN_SOUND_CUE_DOCUMENT* const pSounds =
			m_pAnimationTool->Get_ValtanCompositionPatternSoundDraft(bDirty, DraftStatus);

		if (nullptr == pSounds)
		{
			strOutStatus = std::move(DraftStatus);
			return false;
		}

		const auto Found = std::find_if(
			pSounds->Cues.begin(),
			pSounds->Cues.end(),
			[this, &Pattern, &Stage](const VALTAN_PATTERN_SOUND_CUE& Cue)
			{
				return Cue.strOccurrenceId == m_strSelectedStableId && Cue.strPatternId == Pattern.strPatternId &&
					   Cue.strStageId == Stage.strStageId && Cue.strActionId == Stage.strActionId;
			});

		if (pSounds->Cues.end() == Found)
		{
			strOutStatus = "Sound Delete requires one exact Sound box.";
			return false;
		}

		VALTAN_PATTERN_SOUND_CUE_ROW_ID RowId;
		RowId.strBindingId = Found->strBindingId;
		RowId.strOccurrenceId = Found->strOccurrenceId;

		if (!m_pAnimationTool->Remove_ValtanCompositionPatternSound(Pattern, Stage, RowId, strOutStatus))
		{
			return false;
		}

		m_strSelectedStableId = Stage.strStageId;
		Refresh_PatternLocalPreviewAfterMutation(&Pattern, strOutStatus);
		m_strSoundStatus = strOutStatus;
		return true;
	}
	case DETAIL_OWNER::GAMEPLAY_STAGE:
	{
		const string CounterStableId = BuildBranchStableId(Stage.strStageId, "COUNTER_HIT");

		// 판단 2. m_pBalanceTool의 멤버 Get_ValtanCounterWindowDraft에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (m_strSelectedStableId != CounterStableId || nullptr == m_pBalanceTool)
		{
			strOutStatus = "Delete requires one selected Counter box in the Logic lane.";
			return false;
		}

		CBalanceTool::VALTAN_COUNTER_WINDOW_EDIT Counter;

		if (!m_pBalanceTool
				 ->Get_ValtanCounterWindowDraft(Pattern.strPatternId, Stage.strStageId, Counter, strOutStatus) ||
			!Counter.enabled)
		{
			if (strOutStatus.empty())
			{
				strOutStatus = "The selected Counter box no longer exists.";
			}

			return false;
		}

		Counter.enabled = false;

		if (!m_pBalanceTool
				 ->Set_ValtanCounterWindowDraft(Pattern.strPatternId, Stage.strStageId, Counter, strOutStatus))
		{
			return false;
		}

		m_strSelectedStableId = Stage.strStageId;
		Invalidate_TimelineCache();
		return true;
	}
	default:
		strOutStatus = "Delete is available for a selected Animation, Effect, Sound, or Counter box.";
		return false;
	}
}

// 패턴 선택을 바꾸기 전에 처리해야 할 편집 상태와 선택 명령을 모달로 표시한다.
void CValtanActionWorkbench::Render_PendingPatternSelectionModal()
{
	if (m_bPendingPatternSelectionModalRequested && m_PendingPatternSelection.has_value())
	{
		ImGui::OpenPopup("Unsaved Pattern Changes###CompositionPatternSelectionUnsaved");
		m_bPendingPatternSelectionModalRequested = false;
	}

	if (!ImGui::BeginPopupModal(
			"Unsaved Pattern Changes###CompositionPatternSelectionUnsaved",
			nullptr,
			ImGuiWindowFlags_AlwaysAutoResize))
	{
		return;
	}

	if (!m_PendingPatternSelection.has_value())
	{
		ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
		return;
	}

	const PENDING_PATTERN_SELECTION& Pending = *m_PendingPatternSelection;
	ImGui::TextUnformatted("The current Composition has unsaved owner drafts.");
	ImGui::Separator();
	ImGui::Text("Current: %s", m_strSelectedPatternId.empty() ? "(none)" : m_strSelectedPatternId.c_str());
	ImGui::Text("Load:    %s", Pending.strPatternId.c_str());

	if (!Pending.strStageId.empty())
	{
		ImGui::Text("Stage:   %s", Pending.strStageId.c_str());
	}

	ImGui::SeparatorText("Drafts that will be resolved");
	bool_t bListedDraft = false;

	if (nullptr != m_pBalanceTool && m_pBalanceTool->Is_ValtanDraftDirty())
	{
		ImGui::BulletText("Pattern / Balance owner");
		bListedDraft = true;
	}

	string SoundStatus;

	if (Is_PatternSoundDraftDirty(SoundStatus))
	{
		ImGui::BulletText("Pattern Sound owner");
		bListedDraft = true;
	}

	if (m_CombatObjectSounds.bDraftDirty)
	{
		ImGui::BulletText("Object Sound owner");
		bListedDraft = true;
	}

	if (CEffectV2Catalog::Get().Has_BossValtanBindingDraft())
	{
		ImGui::BulletText("Effect V2 BOSS_VALTAN binding owner");
		bListedDraft = true;
	}

	if (!bListedDraft)
	{
		ImGui::TextDisabled("No owner currently reports dirty; retry the requested switch or Cancel.");
	}

	const bool_t bTransactionBlocked =
		nullptr != m_pBalanceTool &&
		(m_pBalanceTool->Is_ValtanSaveJobBlockingAuthoring() || m_pBalanceTool->Is_ServerRuntimeSetPublishRunning());

	ImGui::BeginDisabled(bTransactionBlocked);

	if (ImGui::Button("Save All & Switch"))
	{
		m_ePendingPatternSelectionDecision = PENDING_PATTERN_SELECTION_DECISION::SAVE_AND_SELECT;
		ImGui::CloseCurrentPopup();
	}

	ImGui::SameLine();

	if (ImGui::Button("Discard Listed Drafts & Switch"))
	{
		m_ePendingPatternSelectionDecision = PENDING_PATTERN_SELECTION_DECISION::DISCARD_AND_SELECT;
		ImGui::CloseCurrentPopup();
	}

	ImGui::EndDisabled();
	ImGui::SameLine();

	// 판단 1. ‘Cancel’에 선택 입력이 들어온 프레임에만 m_PendingPatternSelection의 소유 참조를 해제한다.
	if (ImGui::Button("Cancel"))
	{
		const string strCancelledTarget = Pending.strPatternId;

		m_PendingPatternSelection.reset();
		m_ePendingPatternSelectionDecision = PENDING_PATTERN_SELECTION_DECISION::NONE;
		m_bPendingPatternSelectionModalRequested = false;
		m_strStatus = "Cancelled Pattern switch to " + strCancelledTarget +
					  "; the current selection and every listed draft were preserved.";
		ImGui::CloseCurrentPopup();
	}

	ImGui::EndPopup();
}

// 호출 위치 · CValtanActionWorkbench::Render_PatternsPane
// 워크벤치에서 탐색 가능한 발탄 패턴·저작 자원 목록을 그린다.
void CValtanActionWorkbench::Render_Browser(const VALTAN_PATTERN_VIEW* const pEffectiveSelectedPattern)
{
	ImGui::SeparatorText("Pattern / Stage Browser");
	ImGui::BeginDisabled(nullptr == pEffectiveSelectedPattern);

	// 판단 1. ‘Open Boss Pattern’에 선택 입력이 들어온 프레임에만 m_bBossPatternWindowVisible에 true 값을 저장한다.
	if (ImGui::Button("Open Boss Pattern"))
	{
		m_bBossPatternWindowVisible = true;
		m_bBossPatternFocusRequested = true;
		m_bBossPatternFitRequested = true;
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::TextDisabled("Logic branches + Stage structure");
	ImGui::SetNextItemWidth(-1.f);
	ImGui::InputTextWithHint(
		"##CompositionPatternSearch",
		"Search Pattern ID or display name...",
		m_PatternSearch.data(),
		m_PatternSearch.size());

	if (m_bProductFallbackReady && 0u == m_CanonicalView.Get_PatternCount())
	{
		Render_ProductFallbackBrowser();
		return;
	}

	const string Query = m_PatternSearch.data();
	const vector<const VALTAN_PATTERN_VIEW*> Patterns = Collect_CanonicalPatternsForDependencyValidation();
	const size_t iEditablePatternCount = static_cast<size_t>(std::count_if(
		Patterns.begin(),
		Patterns.end(),
		[](const VALTAN_PATTERN_VIEW* const Pattern)
		{
			return nullptr != Pattern && Pattern->bAuthoringMasterManaged;
		}));

	ImGui::TextDisabled(
		"%zu saved patterns | %zu editable | %zu Server playable | %zu compatibility references",
		Patterns.size(),
		iEditablePatternCount,
		m_PlayableInventory.Get_PatternCount(),
		Patterns.size() - iEditablePatternCount);

	for (const VALTAN_PATTERN_VIEW* const pPattern : Patterns)
	{
		// 판단 2. pPattern의 멤버 strPatternId에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == pPattern || (!ContainsInsensitive(pPattern->strPatternId, Query) &&
									!ContainsInsensitive(pPattern->strDisplayName, Query)))
		{
			continue;
		}

		ImGui::PushID(pPattern->strPatternId.c_str());

		const bool_t bSelected = pPattern->strPatternId == m_strSelectedPatternId;
		const VALTAN_PATTERN_VIEW* const pDisplayPattern =
			bSelected && nullptr != pEffectiveSelectedPattern &&
					pEffectiveSelectedPattern->strPatternId == pPattern->strPatternId
				? pEffectiveSelectedPattern
				: pPattern;
		const string Label =
			pDisplayPattern->strDisplayName +
			(!pDisplayPattern->bAuthoringMasterManaged                     ? " [compatibility reference]##pattern"
			 : m_PlayableInventory.Contains(pDisplayPattern->strPatternId) ? "##pattern"
																		   : " [authoring draft]##pattern");
		const ImGuiTreeNodeFlags Flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth |
										 (bSelected ? ImGuiTreeNodeFlags_Selected : 0);
		const bool_t bOpen = ImGui::TreeNodeEx(Label.c_str(), Flags);

		// 판단 3. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 Request_PatternSelection을 호출한다.
		if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
		{
			Request_PatternSelection(*pDisplayPattern);
		}

		// 판단 4. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("%s", pDisplayPattern->strPatternId.c_str());
		}

		if (bOpen)
		{
			if (!pDisplayPattern->bAuthoringMasterManaged)
			{
				ImGui::TextWrapped(
					"Saved compatibility definition: inspect tracks and Preview here. "
					"Editing and Server Play belong to the current split-owned Patterns.");
			}

			ImGui::TextDisabled(
				"%s | phase %u..%u | %zu stages",
				pDisplayPattern->strPatternId.c_str(),
				pDisplayPattern->iMinimumPhase,
				pDisplayPattern->iMaximumPhase,
				pDisplayPattern->Stages.size());

			for (const VALTAN_STAGE_VIEW& Stage : pDisplayPattern->Stages)
			{
				ImGui::PushID(Stage.strStageId.c_str());

				const bool_t bStageSelected = bSelected && Stage.strStageId == m_strSelectedStageId;
				const string StageLabel = Stage.strStageId + " | " + StageSequenceRoleLabel(Stage) + " | " +
										  std::to_string(Stage.iDurationMs) + " ms";

				if (ImGui::Selectable(StageLabel.c_str(), bStageSelected, 0))
				{
					if (bSelected)
					{
						Select_Stage(*pDisplayPattern, Stage);
					}
					else
					{
						Request_PatternSelection(*pDisplayPattern, Stage.strStageId);
					}
				}

				ImGui::PopID();
			}

			ImGui::TreePop();
		}

		ImGui::PopID();
	}
}

// 저작 자료가 없는 경우 확인할 수 있는 제품 패턴의 탐색 화면을 표시한다.
void CValtanActionWorkbench::Render_ProductFallbackBrowser()
{
	const string Query = m_PatternSearch.data();
	const auto& Patterns = m_ProductFallbackEncounter.Get_Patterns();
	ImGui::TextColored(ImVec4(1.f, 0.72f, 0.18f, 1.f), "READ-ONLY PRODUCT FALLBACK");
	ImGui::TextDisabled("%zu generated Product patterns", Patterns.size());
	ImGui::TextWrapped(
		"Pattern and Stage identities remain visible, but Logic branch authoring, preview, Save, and Server playback require the strict canonical join.");

	for (const ENCOUNTER_PATTERN_REFERENCE& Pattern : Patterns)
	{
		if (!Query.empty() && !ContainsInsensitive(Pattern.patternId, Query) &&
			!ContainsInsensitive(Pattern.displayName, Query) && !ContainsInsensitive(Pattern.actionId, Query))
		{
			continue;
		}

		ImGui::PushID(Pattern.patternId.c_str());

		const bool_t bSelected = Pattern.patternId == m_strSelectedPatternId;
		const string Label =
			(Pattern.displayName.empty() ? Pattern.patternId : Pattern.displayName) + "##productFallbackPattern";
		const bool_t bOpen = ImGui::TreeNodeEx(
			Label.c_str(),
			ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth |
				(bSelected ? ImGuiTreeNodeFlags_Selected : 0));

		// 판단 1. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 m_strSelectedPatternId에 Pattern.patternId 값을 저장한다.
		if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
		{
			m_strSelectedPatternId = Pattern.patternId;
			m_strSelectedStageId = Pattern.stages.empty() ? string{} : Pattern.stages.front().stageId;
			m_strSelectedStableId = Pattern.patternId;
			m_eDetailOwner = DETAIL_OWNER::PATTERN;
		}

		// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("Product Pattern ID: %s", Pattern.patternId.c_str());
		}

		if (bOpen)
		{
			ImGui::TextDisabled(
				"%s | %zu stages | %u ms",
				Pattern.patternId.c_str(),
				Pattern.stages.size(),
				Pattern.iTotalDurationMs);

			for (const ENCOUNTER_STAGE_REFERENCE& Stage : Pattern.stages)
			{
				const bool_t bStageSelected = bSelected && Stage.stageId == m_strSelectedStageId;
				const string StageLabel = Stage.stageId + " | " + Stage.stageKind + " | " +
										  std::to_string(Stage.iDurationMs) + " ms" +
										  (Stage.bHasCounterHitBranch ? " | COUNTER" : "");

				if (ImGui::Selectable(StageLabel.c_str(), bStageSelected))
				{
					m_strSelectedPatternId = Pattern.patternId;
					m_strSelectedStageId = Stage.stageId;
					m_strSelectedStableId = Stage.stageId;
					m_eDetailOwner = DETAIL_OWNER::GAMEPLAY_STAGE;
				}

				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("Product action: %s", Stage.actionId.c_str());
				}
			}

			ImGui::TreePop();
		}

		ImGui::PopID();
	}
}

// 전투 월드 오브젝트를 추가·편집할 수 있는 자원 목록을 표시한다.
void CValtanActionWorkbench::Render_WorldObjectResources()
{
	ImGui::TextWrapped(
		"Select a saved World Object to open its owning Pattern and Stage. "
		"Play on Server replays its spawn, Effect and hit clocks. Local Play previews the supported Animation and Effect tracks.");
	ImGui::SetNextItemWidth(-1.f);
	ImGui::InputTextWithHint(
		"##ValtanWorldObjectSearch",
		"Search object, Pattern or World event...",
		m_WorldObjectSearch.data(),
		m_WorldObjectSearch.size());

	const string Query = m_WorldObjectSearch.data();

	for (const VALTAN_PATTERN_VIEW* const SavedPattern : Collect_Patterns())
	{
		const VALTAN_PATTERN_VIEW& Pattern =
			SavedPattern->strPatternId == m_strSelectedPatternId && m_pWorkbenchFramePattern ? *m_pWorkbenchFramePattern
																							 : *SavedPattern;

		ImGui::PushID(Pattern.strPatternId.c_str());

		for (const VALTAN_STAGE_VIEW& Stage : Pattern.Stages)
		{
			ImGui::PushID(Stage.strStageId.c_str());

			for (const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& Object : Stage.CombatObjectEffects)
			{
				if (!ContainsInsensitive(Object.strCombatObjectArchetypeId, Query) &&
					!ContainsInsensitive(Pattern.strPatternId, Query) &&
					!ContainsInsensitive(Pattern.strDisplayName, Query))
				{
					continue;
				}

				ImGui::PushID(Object.strCombatObjectArchetypeId.c_str());

				const string Label =
					Object.strCombatObjectArchetypeId + " | " + Pattern.strDisplayName + " / " + Stage.strStageId;
				const bool Selected = Pattern.strPatternId == m_strSelectedPatternId &&
									  Stage.strStageId == m_strSelectedStageId &&
									  DETAIL_OWNER::COMBAT_OBJECT == m_eDetailOwner &&
									  Object.strCombatObjectArchetypeId == m_strSelectedStableId;

				if (ImGui::Selectable(Label.c_str(), Selected))
				{
					if (Pattern.strPatternId == m_strSelectedPatternId)
					{
						Select_Stage(Pattern, Stage, DETAIL_OWNER::COMBAT_OBJECT, Object.strCombatObjectArchetypeId);
					}
					else
					{
						Request_PatternSelection(
							Pattern,
							Stage.strStageId,
							DETAIL_OWNER::COMBAT_OBJECT,
							Object.strCombatObjectArchetypeId);
					}

					m_bDetailsWindowVisible = true;
				}

				// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip(
						"%s | origin %s | life %u ms | spawn +%u ms",
						Object.strEffectV2GroupId.empty() ? Object.strEffectAssetId.c_str()
														  : Object.strEffectV2GroupId.c_str(),
						Object.strOriginPolicy.c_str(),
						Object.iLifetimeMs,
						Object.iFirstSpawnOffsetMs);
				}

				ImGui::PopID();
			}

			for (const VALTAN_WORLD_EVENT_TRIGGER_REF_VIEW& Event : Pattern.WorldEventTriggerRefs)
			{
				// 판단 2. 이번 순회의 ID 기준은 Stage이다. Event.strStageId 값이 다르면 이 항목을 건너뛴다.
				if (Event.strStageId != Stage.strStageId || (!ContainsInsensitive(Event.strTriggerKind, Query) &&
															 !ContainsInsensitive(Pattern.strPatternId, Query)))
				{
					continue;
				}

				const string Label =
					"World event " + Event.strTriggerKind + " | " + Pattern.strDisplayName + " / " + Stage.strStageId;

				if (ImGui::Selectable(Label.c_str(), false))
				{
					if (Pattern.strPatternId == m_strSelectedPatternId)
					{
						Select_Stage(Pattern, Stage, DETAIL_OWNER::WORLD, Event.strTriggerKind);
					}
					else
					{
						Request_PatternSelection(Pattern, Stage.strStageId, DETAIL_OWNER::WORLD, Event.strTriggerKind);
					}

					m_bDetailsWindowVisible = true;
				}
			}

			ImGui::PopID();
		}

		ImGui::PopID();
	}
}

// 호출 위치 · CValtanActionWorkbench::Apply_EffectOccurrenceTiming
// 타임라인의 종속 항목들이 참조하는 클립·단계 시간 창을 벗어나지 않는지 검사한다.
bool_t CValtanActionWorkbench::Validate_TimelineDependencyWindows(
	const VALTAN_PATTERN_VIEW& Pattern,
	const VALTAN_STAGE_VIEW& Stage,
	const VALTAN_PRODUCT_EFFECT_CUE_VIEW* const pEffectOverride,
	const VALTAN_PATTERN_SOUND_CUE* const pSoundOverride,
	string& strOutStatus) const
{
	// 판단 1. m_pAnimationTool의 멤버 Get_ValtanCompositionPatternSoundDraft에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (VALTAN_VIEW_ADMISSION::ADMITTED != m_eAdmission || nullptr == m_pAnimationTool)
	{
		strOutStatus =
			"Sequencer timing edit requires a fresh FULL_JOIN admission; stale-preserved rows are display-only.";
		return false;
	}

	if (!m_bPatternShakesReady)
	{
		strOutStatus =
			"Sequencer timing edit is blocked because the Pattern Shake dependency source is not admitted: " +
			m_strShakeStatus;
		return false;
	}

	bool_t bPatternSoundDirty = false;
	string PatternSoundStatus;
	const VALTAN_PATTERN_SOUND_CUE_DOCUMENT* const pPatternSounds =
		m_pAnimationTool->Get_ValtanCompositionPatternSoundDraft(bPatternSoundDirty, PatternSoundStatus);

	if (nullptr == pPatternSounds)
	{
		strOutStatus = "Sequencer timing edit is blocked because the Pattern Sound dependency owner is not admitted: " +
					   PatternSoundStatus;
		return false;
	}

	size_t iEffectOverrideMatches = 0u;

	for (const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Existing : Stage.ProductCues)
	{
		const VALTAN_PRODUCT_EFFECT_CUE_VIEW* pCandidate = &Existing;

		if (nullptr != pEffectOverride && Existing.strBindingId == pEffectOverride->strBindingId &&
			Existing.strOccurrenceId == pEffectOverride->strOccurrenceId)
		{
			pCandidate = pEffectOverride;
			++iEffectOverrideMatches;
		}

		if (pCandidate->strPatternId != Pattern.strPatternId || pCandidate->strStageId != Stage.strStageId ||
			pCandidate->strActionId != Stage.strActionId)
		{
			strOutStatus = "Effect dependency no longer resolves the exact Pattern/Stage/action tuple: " +
						   pCandidate->strOccurrenceId + ".";
			return false;
		}

		if (pCandidate->bUsesStageClock)
		{
			// 판단 2. ValidateClipSourceDependencyWindow도 Stage를 사용하므로 먼저 ValidateValtanEffectInvocationClock의
			// 결과를 확인한다. 이 경우에는 false를 반환한다.
			if (!ValidateValtanEffectInvocationClock(m_pAnimationTool, Stage, *pCandidate, strOutStatus))
			{
				return false;
			}

			continue;
		}

		if (!ValidateClipSourceDependencyWindow(
				Stage,
				pCandidate->strClipOccurrenceId,
				pCandidate->iSourceStartMs,
				pCandidate->bHasSourceEnd,
				pCandidate->iSourceEndMs,
				"each_loop" == pCandidate->strRepeatPolicy,
				"Effect occurrence " + pCandidate->strOccurrenceId,
				strOutStatus,
				pCandidate->strRepeatPolicy == "once"))
		{
			return false;
		}
	}

	if (nullptr != pEffectOverride && 1u != iEffectOverrideMatches)
	{
		strOutStatus = "Sequencer Effect edit lost its exact bindingId/occurrenceId predecessor.";
		return false;
	}

	size_t iSoundOverrideMatches = 0u;

	for (const VALTAN_PATTERN_SOUND_CUE& Existing : pPatternSounds->Cues)
	{
		// 판단 3. 이번 순회가 찾는 패턴 ID는 Pattern다. Existing.strPatternId가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (Existing.strPatternId != Pattern.strPatternId || Existing.strStageId != Stage.strStageId)
		{
			continue;
		}

		const VALTAN_PATTERN_SOUND_CUE* pCandidate = &Existing;

		if (nullptr != pSoundOverride && Existing.strBindingId == pSoundOverride->strBindingId &&
			Existing.strOccurrenceId == pSoundOverride->strOccurrenceId)
		{
			pCandidate = pSoundOverride;
			++iSoundOverrideMatches;
		}

		if (pCandidate->strActionId != Stage.strActionId ||
			!ValidateClipSourceDependencyWindow(
				Stage,
				pCandidate->strClipOccurrenceId,
				pCandidate->iStartMs,
				false,
				0u,
				VALTAN_PATTERN_SOUND_REPEAT_POLICY::EACH_LOOP == pCandidate->eRepeatPolicy,
				"Pattern Sound occurrence " + pCandidate->strOccurrenceId,
				strOutStatus))
		{
			if (strOutStatus.empty())
			{
				strOutStatus = "Pattern Sound dependency no longer resolves the exact Pattern/Stage/action tuple: " +
							   pCandidate->strOccurrenceId + ".";
			}

			return false;
		}
	}

	if (nullptr != pSoundOverride && 1u != iSoundOverrideMatches)
	{
		strOutStatus = "Sequencer Sound edit lost its exact bindingId/occurrenceId predecessor.";
		return false;
	}

	for (const VALTAN_PATTERN_SHAKE_CUE& Cue : m_PatternShakes.Cues)
	{
		if (Cue.strPatternId != Pattern.strPatternId || Cue.strStageId != Stage.strStageId)
		{
			continue;
		}

		if (Cue.strActionId != Stage.strActionId ||
			!ValidateClipSourceDependencyWindow(
				Stage,
				Cue.strClipOccurrenceId,
				Cue.iStartMs,
				false,
				0u,
				VALTAN_PATTERN_SHAKE_REPEAT_POLICY::EACH_LOOP == Cue.eRepeatPolicy,
				"Pattern Shake occurrence " + Cue.strOccurrenceId,
				strOutStatus))
		{
			if (strOutStatus.empty())
			{
				strOutStatus = "Pattern Shake dependency no longer resolves the exact Pattern/Stage/action tuple: " +
							   Cue.strOccurrenceId + ".";
			}

			return false;
		}
	}

	strOutStatus = bPatternSoundDirty ? "Validated Effect, unsaved Pattern Sound draft, and Pattern Shake windows."
									  : "Validated Effect, Pattern Sound, and Pattern Shake dependency windows.";

	return true;
}

// 직접 호출 · CValtanActionWorkbench::Commit_CompositionTrim(ValtanActionWorkbench_Composition.cpp)
// 편집한 시작·길이를 선택 이펙트 occurrence의 시간 기준에 맞춰 적용한다.
bool_t CValtanActionWorkbench::Apply_EffectOccurrenceTiming(
	const VALTAN_PATTERN_VIEW& Pattern,
	const VALTAN_STAGE_VIEW& Stage,
	const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Current,
	const uint32_t iSourceStartMs,
	const uint32_t iSourceEndMs,
	string& strOutStatus)
{
	// 판단 1. m_pBalanceTool의 멤버 Update_ValtanStageEffectCue에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (VALTAN_VIEW_ADMISSION::ADMITTED != m_eAdmission || nullptr == m_pBalanceTool)
	{
		strOutStatus = "Sequencer Effect timing requires one admitted source occurrence.";
		return false;
	}

	VALTAN_PRODUCT_EFFECT_CUE_VIEW Candidate = Current;
	Candidate.iSourceStartMs = iSourceStartMs;

	if (Candidate.bUsesStageClock)
	{
		Candidate.iStageOffsetMs = iSourceStartMs;
	}

	Candidate.bHasSourceEnd = iSourceEndMs != 0u;
	Candidate.iSourceEndMs = iSourceEndMs;
	Candidate.strStopPolicy = Candidate.bHasSourceEnd ? "cue_end" : "natural";
	Candidate.eStopPolicy = Candidate.bHasSourceEnd ? EFFECT_STOP_POLICY::CUE_END : EFFECT_STOP_POLICY::NATURAL;

	if (Candidate.iSourceStartMs == Current.iSourceStartMs && Candidate.iSourceEndMs == Current.iSourceEndMs &&
		Candidate.bHasSourceEnd == Current.bHasSourceEnd)
	{
		strOutStatus = "Sequencer Effect timing draft is unchanged.";
		return true;
	}

	// 판단 2. m_pBalanceTool->Update_ValtanStageEffectCue도 Stage를 사용하므로 먼저
	// ValidateValtanEffectInvocationClock의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!ValidateValtanEffectInvocationClock(m_pAnimationTool, Stage, Candidate, strOutStatus) ||
		!Validate_TimelineDependencyWindows(Pattern, Stage, &Candidate, nullptr, strOutStatus))
	{
		strOutStatus = "Sequencer Effect timing rejected before the typed draft changed: " + strOutStatus;
		return false;
	}

	if (!m_pBalanceTool->Update_ValtanStageEffectCue(
			Pattern.strPatternId,
			Stage.strStageId,
			Stage.strActionId,
			Current.strBindingId,
			Current.strOccurrenceId,
			Candidate,
			strOutStatus))
	{
		return false;
	}

	m_strEffectEditIdentity.clear();
	strOutStatus += " Timeline edit remains unsaved; use Save when the timing is ready.";

	return true;
}

// 호출 위치 · CValtanActionWorkbench::Stage_TimelineGroupEdit
// 사운드 큐의 타임라인 이동 결과를 해당 소유 단계·클립의 재생 위치에 반영한다.
bool_t CValtanActionWorkbench::Apply_SoundTimelinePlacement(
	const VALTAN_PATTERN_VIEW& Pattern,
	const VALTAN_STAGE_VIEW& SourceStage,
	const VALTAN_PATTERN_SOUND_CUE& Current,
	const uint32_t iPatternStartMs,
	const uint32_t iPlaybackOffsetMs,
	const optional<uint32_t> PlaybackDurationMs,
	string& strOutStatus,
	const bool_t bRefreshPreview)
{
	// 판단 1. m_pAnimationTool의 멤버 Patch_ValtanCompositionPatternSoundPlacement에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_pAnimationTool || !Can_MutateValtanView(m_eAdmission))
	{
		strOutStatus = "Sound editing requires the admitted source draft.";
		return false;
	}

	const TIMELINE_ITEM* target = nullptr;

	for (const auto& item : m_TimelineItems)
	{
		if (item.eLane == TIMELINE_LANE::ANIMATION && item.strPatternId == Pattern.strPatternId &&
			iPatternStartMs >= item.iStartMs && iPatternStartMs < item.iEndMs &&
			(!target || item.iStartMs >= target->iStartMs))
		{
			target = &item;
		}
	}

	// 판단 2. target의 멤버 strStageId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!target)
	{
		strOutStatus = "Place the Sound start inside an Animation box; the existing Sound was preserved.";
		return false;
	}

	const auto stage = std::find_if(
		Pattern.Stages.begin(),
		Pattern.Stages.end(),
		[&](const auto& row)
		{
			return row.strStageId == target->strStageId;
		});

	// 판단 3. Pattern.Stages의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (stage == Pattern.Stages.end())
	{
		return false;
	}

	const auto clip = std::find_if(
		stage->ClipOccurrences.begin(),
		stage->ClipOccurrences.end(),
		[&](const auto& row)
		{
			return row.strClipOccurrenceId == target->strStableId;
		});

	// 판단 4. clip->fPlayRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (clip == stage->ClipOccurrences.end() || !std::isfinite(clip->fPlayRate) || clip->fPlayRate <= 0.f)
	{
		strOutStatus = "The destination Sound clip has no valid playback rate.";
		return false;
	}

	const uint64_t sourceMs =
		clip->iSourceStartMs +
		static_cast<uint64_t>(std::llround((iPatternStartMs - target->iStartMs) * double(clip->fPlayRate)));

	if (sourceMs > 600000u)
	{
		return false;
	}

	if (!m_pAnimationTool->Patch_ValtanCompositionPatternSoundPlacement(
			Pattern,
			SourceStage,
			*stage,
			Current.strOccurrenceId,
			clip->strClipOccurrenceId,
			static_cast<uint32_t>(sourceMs),
			iPlaybackOffsetMs,
			PlaybackDurationMs,
			Current.eRepeatPolicy,
			strOutStatus))
	{
		return false;
	}

	m_strSelectedStageId = stage->strStageId;
	m_strSelectedStableId = Current.strOccurrenceId;
	m_eDetailOwner = DETAIL_OWNER::SOUND;
	Invalidate_TimelineCache();

	if (bRefreshPreview)
	{
		Refresh_PatternLocalPreviewAfterMutation(&Pattern, strOutStatus);
	}

	return true;
}

// 승인된 발탄 저작 뷰에서 음향 발생의 시간을 초안에 반영한다. 이 단계만으로 실행 중인 제품 음향을 적용하지 않는다.
bool_t CValtanActionWorkbench::Apply_PatternSoundOccurrenceTiming(
	const VALTAN_PATTERN_VIEW& Pattern,
	const VALTAN_STAGE_VIEW& Stage,
	const VALTAN_PATTERN_SOUND_CUE& Current,
	const uint32_t iSourceStartMs,
	string& strOutStatus)
{
	// 판단 1. m_pAnimationTool의 멤버 Patch_ValtanCompositionPatternSound에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (VALTAN_VIEW_ADMISSION::ADMITTED != m_eAdmission || nullptr == m_pAnimationTool)
	{
		strOutStatus = "Sequencer Sound timing requires a FULL_JOIN admission and the shared Composition draft.";
		return false;
	}

	VALTAN_PATTERN_SOUND_CUE Candidate = Current;
	Candidate.iStartMs = iSourceStartMs;

	if (Candidate.iStartMs == Current.iStartMs)
	{
		strOutStatus = "Sequencer Pattern Sound timing draft is unchanged.";
		return true;
	}

	if (!Validate_TimelineDependencyWindows(Pattern, Stage, nullptr, &Candidate, strOutStatus))
	{
		strOutStatus = "Sequencer Sound timing rejected before the typed owner draft changed: " + strOutStatus;
		return false;
	}

	if (!m_pAnimationTool->Patch_ValtanCompositionPatternSound(
			Pattern,
			Stage,
			Current.strOccurrenceId,
			Current.strSoundEvent,
			iSourceStartMs,
			Current.eRepeatPolicy,
			strOutStatus))
	{
		return false;
	}

	strOutStatus += " Timeline edit remains an unsaved Pattern Sound owner draft; Save/Apply was not invoked.";

	return true;
}

bool_t CValtanActionWorkbench::Append_SavedEffectToPattern(
	const string& strPatternId, const string& strEffectAssetId, string& strOutStatus)
{
	// 외부 도구의 stable ID 요청도 기존 Save·Publish·패턴 생성 경계를 통과한다.
	if (strPatternId.empty() || strEffectAssetId.empty() || !m_pBalanceTool || m_bWorkbenchFrameActive ||
		m_Publish.jobId || m_PendingPatternSelection || m_pBalanceTool->Is_ValtanSaveJobBlockingAuthoring() ||
		m_pBalanceTool->Is_ServerRuntimeSetPublishRunning() ||
		(m_pAnimationTool && m_pAnimationTool->Is_ValtanCompositionPatternTransactionActive()))
	{
		strOutStatus =
			"Effect Append requires valid saved IDs and an idle Composition owner. Current drafts were preserved.";
		m_strStatus = strOutStatus;
		return false;
	}

	bool_t bRegistered = false;

	// 판단 1. CEffectCatalog::Find도 strEffectAssetId를 사용하므로 먼저 Try_ContainsSourceRegistrationFresh의 결과를
	// 확인한다. 이 경우에는 false를 반환한다.
	if (!CEffectCatalog::Try_ContainsSourceRegistrationFresh(strEffectAssetId, bRegistered, strOutStatus) ||
		!bRegistered)
	{
		strOutStatus = "Effect Append requires a saved EffectCatalog registration. " + strOutStatus;
		m_strStatus = strOutStatus;
		return false;
	}

	const shared_ptr<const EFFECT_DOCUMENT_DESC> pDocument = CEffectCatalog::Find(strEffectAssetId);

	if (!pDocument || pDocument->strEffectAssetId != strEffectAssetId ||
		!CEffectDocumentCodec::Validate_Drawable(*pDocument, strOutStatus))
	{
		strOutStatus = "Effect Append requires a drawable saved Effect. " + strOutStatus;
		m_strStatus = strOutStatus;
		return false;
	}

	if (!Ensure_CanonicalLoaded(strOutStatus) || !Select_PatternById(strPatternId, strOutStatus))
	{
		m_strStatus = strOutStatus;
		return false;
	}

	// 기존 추가 transaction과 Undo 이력을 공유하고 실패 시 Resources 선택도 보존한다.
	HISTORY_SCOPE History(*this);
	const EFFECT_RESOURCE_KIND ePreviousKind = m_eEffectAddResourceKind;
	const string strPreviousAssetId = m_strEffectAddAssetId;

	m_eEffectAddResourceKind = EFFECT_RESOURCE_KIND::V1_PATTERN;
	m_strEffectAddAssetId = strEffectAssetId;

	const bool_t bAppended = Append_EffectResourceAtPatternEnd(strPatternId, strOutStatus);

	if (!bAppended)
	{
		m_eEffectAddResourceKind = ePreviousKind;
		m_strEffectAddAssetId = strPreviousAssetId;
	}
	else
	{
		m_RequestedResourceTrack.reset();
		m_bSequencerWindowVisible = true;
		m_bDetailsWindowVisible = true;
		strOutStatus += " The Pattern draft is unsaved; use Composition Save / Save & Publish when ready.";
	}

	m_strStatus = strOutStatus;

	return bAppended;
}

void CValtanActionWorkbench::On_WorkbenchDeactivated()
{
	m_PendingLocalPreview.reset();
	m_BoneEditor.Stop();
	m_bPreviewOwnerActive = false;
	m_bPreviewOwnerClaimRequested = false;

	// 판단 1. 공용 Sequence 창은 대상 보스가 바뀌어도 열려 있을 수 있다.
	// 조작부만 숨기지 말고 이 세션이 실제로 시작한 재생을 여기서 중지한다.
	if (nullptr != m_pAnimationTool)
	{
		const auto Preview = m_pAnimationTool->Get_ValtanCompositionPreviewState();

		if (Preview.bPlaying || Preview.bSourceSequencePlaying)
		{
			string Status;

			m_pAnimationTool->Stop_ValtanCompositionPattern(Status);
			m_strStatus = std::move(Status);
		}
	}
}

// 호출 위치 · CValtanActionWorkbench::Render_ResourcesPane
void CValtanActionWorkbench::Render_SupplementalResources(
	const RESOURCE_DOMAIN domain,
	const VALTAN_PATTERN_VIEW* pattern,
	const VALTAN_STAGE_VIEW* stage,
	const bool editable)
{
	// 판단 1. RESOURCE_DOMAIN::PATTERN 상태에 들어온 경우의 동작은 Render_Browser 호출로 처리한다.
	if (domain == RESOURCE_DOMAIN::PATTERN)
	{
		Render_Browser(pattern);
		return;
	}

	const bool canAppend = editable && pattern && stage && m_pBalanceTool;
	uint32_t stageStart = 0u;

	if (stage)
	{
		for (const auto& item : m_TimelineItems)
		{
			if (item.eLane == TIMELINE_LANE::STAGE && item.strStageId == stage->strStageId)
			{
				stageStart = item.iStartMs;
				break;
			}
		}
	}

	const uint32_t start = !stage ? 0u
								  : (std::min)(m_iPlayheadMs > stageStart ? m_iPlayheadMs - stageStart : 0u,
											   stage->iDurationMs ? stage->iDurationMs - 1u : 0u);

	if (domain == RESOURCE_DOMAIN::SCENE_PROFILE || domain == RESOURCE_DOMAIN::LIGHT)
	{
		const auto& resources =
			domain == RESOURCE_DOMAIN::SCENE_PROFILE ? m_SceneProfileResourceIds : m_LightResourceIds;

		if (resources.empty())
		{
			ImGui::TextDisabled("No resources are loaded for this category.");
		}

		// 판단 2. cues에 넣을 값은 resources의 각 항목에서 가져온다.
		for (const auto& id : resources)
		{
			ImGui::PushID(id.c_str());
			ImGui::TextWrapped("%s", id.c_str());
			ImGui::BeginDisabled(!canAppend);

			// 판단 2-1. ‘Add to Stage’에 선택 입력이 들어온 프레임에만 m_strStatus에 status 값을 저장한다.
			if (ImGui::SmallButton("Add to Stage"))
			{
				string status;

				if (domain == RESOURCE_DOMAIN::SCENE_PROFILE)
				{
					auto cues = stage->SceneProfileOccurrences;
					BOSS_STAGE_SCENE_PROFILE_OCCURRENCE cue;

					for (uint32_t ordinal = 1u;; ++ordinal)
					{
						cue.strOccurrenceId =
							pattern->strPatternId + "." + stage->strStageId + ".scene." + std::to_string(ordinal);

						// 판단 2-1-1. cues의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
						if (std::none_of(
								cues.begin(),
								cues.end(),
								[&](const auto& x)
								{
									return x.strOccurrenceId == cue.strOccurrenceId;
								}))
						{
							break;
						}
					}

					cue.strProfileId = id;
					cue.iStartMs = start;
					cue.iDurationMs = stage->iDurationMs - start;
					cues.push_back(cue);

					if (m_pBalanceTool->Set_ValtanStageSceneProfileOccurrences(
							pattern->strPatternId,
							stage->strStageId,
							cues,
							status))
					{
						Select_Stage(*pattern, *stage, DETAIL_OWNER::SCENE_PROFILE, cue.strOccurrenceId);
						Refresh_ResourceEditPreview(pattern, status);
					}
				}
				else
				{
					auto cues = stage->LightOccurrences;
					BOSS_STAGE_LIGHT_OCCURRENCE cue;

					for (uint32_t ordinal = 1u;; ++ordinal)
					{
						cue.strOccurrenceId =
							pattern->strPatternId + "." + stage->strStageId + ".light." + std::to_string(ordinal);

						if (std::none_of(
								cues.begin(),
								cues.end(),
								[&](const auto& x)
								{
									return x.strOccurrenceId == cue.strOccurrenceId;
								}))
						{
							break;
						}
					}

					cue.strLightResourceId = id;
					cue.iStartMs = start;
					cue.iDurationMs = stage->iDurationMs - start;
					cues.push_back(cue);

					if (m_pBalanceTool
							->Set_ValtanStageLightOccurrences(pattern->strPatternId, stage->strStageId, cues, status))
					{
						Select_Stage(*pattern, *stage, DETAIL_OWNER::LIGHT, cue.strOccurrenceId);
						Refresh_ResourceEditPreview(pattern, status);
					}
				}

				m_strStatus = status;
			}

			ImGui::EndDisabled();
			ImGui::PopID();
		}

		return;
	}

	if (domain == RESOURCE_DOMAIN::COLLIDER)
	{
		ImGui::TextWrapped("Add or edit the selected Stage's hit area.");
		ImGui::BeginDisabled(!canAppend);

		// 판단 3. ‘Add / Edit Collider’에 선택 입력이 들어온 프레임에만 Request_LaneAuthoring을 호출한다.
		if (ImGui::Button("Add / Edit Collider"))
		{
			Request_LaneAuthoring(TIMELINE_LANE::COLLIDER, *pattern, *stage);
		}

		ImGui::EndDisabled();
		return;
	}

	if (domain == RESOURCE_DOMAIN::CAMERA)
	{
		if (ImGui::Button("Open Camera Tool"))
		{
			m_CameraPanel.openRequested = true;
		}

		ImGui::SameLine();

		if (ImGui::Button("Reload Camera Resources") || !m_CameraPanel.inventoryRead)
		{
			vector<EFFECT_RECOVERY_CAMERA_RESOURCE> candidate;

			if (CEffectRecoveryCamera::Read_Inventory(candidate, m_CameraPanel.inventoryStatus))
			{
				m_CameraPanel.resources = std::move(candidate);
			}

			m_CameraPanel.inventoryRead = true;
		}

		ImGui::SetNextItemWidth(-1.f);
		ImGui::InputTextWithHint(
			"##ValtanRecoveryCameraSearch",
			"Search class, camera or source...",
			m_CameraPanel.search.data(),
			m_CameraPanel.search.size());
		ImGui::TextWrapped(
			"Preview plays the source cut. Append creates a WORLD Camera copy at the current boss frame and adds it to this Stage. Save Camera, then save/publish the Pattern.");

		if (!m_CameraPanel.inventoryStatus.empty())
		{
			ImGui::TextWrapped("%s", m_CameraPanel.inventoryStatus.c_str());
		}

		for (const auto& resource : m_CameraPanel.resources)
		{
			const auto& camera = resource.camera;

			if (!ContainsInsensitive(
					resource.effectId + " " + resource.assetName + " " + resource.sequenceId + " " + camera.label,
					m_CameraPanel.search.data()))
			{
				continue;
			}

			ImGui::PushID(resource.effectId.c_str());
			ImGui::PushID(camera.id.c_str());
			ImGui::TextWrapped("%s | %s", resource.assetName.c_str(), camera.label.c_str());
			ImGui::TextDisabled(
				"%s | %u ms | %zu keys",
				camera.id.c_str(),
				camera.cue.iDurationMs,
				camera.cue.Keyframes.size());
			ImGui::BeginDisabled(!m_CameraPanel.pAuthoring);

			if (ImGui::SmallButton("Preview"))
			{
				(void)m_CameraPanel.pAuthoring->Preview_RecoveryCamera(resource.effectId, camera.id, m_strStatus);
			}

			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(!canAppend || !m_CameraPanel.pAuthoring);

			if (ImGui::SmallButton("Append to Stage"))
			{
				(void)Append_RecoveryCameraResource(
					resource.effectId,
					camera.id,
					pattern->strPatternId,
					stage->strStageId,
					start,
					m_strStatus);
			}

			ImGui::EndDisabled();
			ImGui::PopID();
			ImGui::PopID();
		}

		ImGui::SeparatorText("Existing Stage Camera resources");
		set<string> seen;

		for (const auto* source : Collect_Patterns())
		{
			for (const auto& sourceStage : source->Stages)
			{
				for (const auto& camera : sourceStage.CameraInvocations)
				{
					// 판단 4. seen의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
					if (!seen.insert(camera.strCameraCueId).second)
					{
						continue;
					}

					ImGui::PushID(camera.strCameraCueId.c_str());
					ImGui::TextWrapped("%s", camera.strCameraCueId.c_str());
					ImGui::BeginDisabled(!canAppend);

					if (ImGui::SmallButton("Add to Stage"))
					{
						auto cue = camera;

						for (uint32_t ordinal = 1u;; ++ordinal)
						{
							cue.strCameraInvocationId =
								pattern->strPatternId + "." + stage->strStageId + ".camera." + std::to_string(ordinal);

							// 판단 5. stage->CameraInvocations의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
							if (std::none_of(
									stage->CameraInvocations.begin(),
									stage->CameraInvocations.end(),
									[&](const auto& x)
									{
										return x.strCameraInvocationId == cue.strCameraInvocationId;
									}))
							{
								break;
							}
						}

						cue.strTrigger = "ENTER";
						cue.iStartOffsetMs = start;
						cue.strDurationPolicy = "EXPLICIT";
						cue.iDurationMs = (std::min)(cue.iDurationMs, stage->iDurationMs - start);
						string status;

						if (m_pBalanceTool->Upsert_ValtanCameraInvocationDraft(
								pattern->strPatternId,
								stage->strStageId,
								cue,
								status))
						{
							Select_Stage(*pattern, *stage, DETAIL_OWNER::CAMERA, cue.strCameraInvocationId);
							Refresh_ResourceEditPreview(pattern, status);
						}

						m_strStatus = status;
					}

					ImGui::EndDisabled();
					ImGui::PopID();
				}
			}
		}

		return;
	}

	if (domain == RESOURCE_DOMAIN::SUMMON)
	{
		ImGui::SetNextItemWidth(-1.f);
		ImGui::InputTextWithHint(
			"##ValtanSummonSearch",
			"Search Summon, Pattern or Effect...",
			m_SummonResourceSearch.data(),
			m_SummonResourceSearch.size());
		set<string> seen;

		for (const auto* source : Collect_Patterns())
		{
			for (const auto& sourceStage : source->Stages)
			{
				for (const auto& object : sourceStage.CombatObjectEffects)
				{
					const string search = object.strCombatObjectArchetypeId + " " + object.strEffectAssetId + " " +
										  object.strEffectV2GroupId + " " + source->strPatternId + " " +
										  source->strDisplayName;

					if (!ContainsInsensitive(search, m_SummonResourceSearch.data()) ||
						!seen.insert(object.strCombatObjectArchetypeId).second)
					{
						continue;
					}

					ImGui::PushID(object.strCombatObjectArchetypeId.c_str());
					ImGui::TextWrapped(
						"%s | %s",
						source->strDisplayName.c_str(),
						object.strCombatObjectArchetypeId.c_str());
					ImGui::TextDisabled("Spawn count %u | lifetime %u ms", object.iSpawnValue, object.iLifetimeMs);

					const auto capture = [&, source, object](string& message) -> COMPOSITION_TRANSFER
					{
						auto value = std::make_shared<VALTAN_EDIT_TRANSFER>();
						value->owner = DETAIL_OWNER::COMBAT_OBJECT;
						value->summon = object;
						value->patternId = source->strPatternId;
						value->stageId = sourceStage.strStageId;
						value->sourceRevision = m_strPinnedAuthoringSourceRevision;
						value->label = object.strCombatObjectArchetypeId;
						message = "Copied the reusable Summon definition reference.";
						return value;
					};

					if (ImGui::SmallButton("Copy Resource"))
					{
						CCompositionClipboard::Get().Write(capture(m_strStatus));
					}

					// 드래그 시작은 ID가 있는 ImGui item 뒤에 배치해야 한다. 설명용 Text 행 뒤에 붙이지 않는다.
					Offer_CompositionResourceDrag(
						object.strCombatObjectArchetypeId.c_str(),
						[&]()
						{
							return capture(m_strStatus);
						});
					ImGui::BeginDisabled(!canAppend);

					if (ImGui::SmallButton("Copy to Stage"))
					{
						auto cue = object;
						string status;
						VALTAN_PATTERN_TREE_VIEW fresh;
						const bool ready = m_pBalanceTool->Get_ValtanAuthoringView(fresh, status);

						// 판단 6. 수명은 공유 resource가 소유한다. 오래된 library 투영을 Append할 때
						// resource의 미저장 편집을 이전 값으로 되돌리지 않는다.
						if (ready)
						{
							for (const auto* group : {&fresh.Gimmicks, &fresh.Rotation})
							{
								for (const auto& owner : *group)
								{
									for (const auto& currentStage : owner.Stages)
									{
										for (const auto& current : currentStage.CombatObjectEffects)
										{
											if (current.strCombatObjectArchetypeId == cue.strCombatObjectArchetypeId)
											{
												cue = current;
											}
										}
									}
								}
							}
						}

						VALTAN_COMBAT_OBJECT_EFFECT_VIEW created;

						if (ready && m_pBalanceTool->Clone_ValtanSummonDraft(
										 pattern->strPatternId,
										 stage->strStageId,
										 cue,
										 m_strPinnedAuthoringSourceRevision,
										 start,
										 created,
										 status))
						{
							Select_Stage(
								*pattern,
								*stage,
								DETAIL_OWNER::COMBAT_OBJECT,
								created.strCombatObjectArchetypeId);
							Refresh_ResourceEditPreview(pattern, status);
						}

						m_strStatus = status;
					}

					ImGui::EndDisabled();
					ImGui::PopID();
				}
			}
		}

		return;
	}

	if (domain == RESOURCE_DOMAIN::LOGIC)
	{
		ImGui::BeginDisabled(!canAppend);

		if (ImGui::Button("Counter Window"))
		{
			Select_Stage(
				*pattern,
				*stage,
				DETAIL_OWNER::GAMEPLAY_STAGE,
				BuildBranchStableId(stage->strStageId, "COUNTER_HIT"));
		}

		ImGui::EndDisabled();
	}

	set<string> seen;

	for (const auto* source : Collect_Patterns())
	{
		for (const auto& sourceStage : source->Stages)
		{
			for (const auto& action : sourceStage.Actions)
			{
				const bool spawn = action.strKind.find("SPAWN_COMBAT_OBJECT") == 0u;
				const bool world = action.strKind == "TRIGGER_WORLD_EVENT_SET";

				if ((domain == RESOURCE_DOMAIN::SUMMON) != spawn || (domain == RESOURCE_DOMAIN::WORLD) != world)
				{
					continue;
				}

				const string key = action.strKind + "/" + action.strTargetId + "/" + action.strTrigger;

				if (!seen.insert(key).second)
				{
					continue;
				}

				ImGui::PushID(key.c_str());
				ImGui::TextWrapped(
					"%s | %s [%s]",
					action.strKind.c_str(),
					action.strTargetId.c_str(),
					action.strTrigger.c_str());

				if (!world && !spawn)
				{
					const auto capture = [&, action](string& message) -> COMPOSITION_TRANSFER
					{
						auto value = std::make_shared<VALTAN_EDIT_TRANSFER>();
						value->owner = DETAIL_OWNER::GAMEPLAY_STAGE;
						value->actions.push_back(action);
						value->label = key;

						if (action.strKind.starts_with("SET_"))
						{
							for (const auto& other : sourceStage.Actions)
							{
								if (other.strKind == action.strKind && other.strTargetId == action.strTargetId &&
									other.strTrigger != action.strTrigger)
								{
									value->actions.push_back(other);
								}
							}
						}

						message = "Copied the typed Logic action and its paired release.";
						return value;
					};

					if (ImGui::SmallButton("Copy Resource"))
					{
						CCompositionClipboard::Get().Write(capture(m_strStatus));
					}

					// 드래그 시작은 ID가 있는 ImGui item 뒤에 배치해야 한다. 설명용 Text 행 뒤에 붙이지 않는다.
					Offer_CompositionResourceDrag(
						key.c_str(),
						[&]()
						{
							return capture(m_strStatus);
						});
				}

				ImGui::BeginDisabled(!canAppend);

				if (ImGui::SmallButton(world ? "Move to Stage" : "Add to Stage"))
				{
					string status;
					const bool applied = world ? m_pBalanceTool->Apply_ValtanCompositionDraftTransaction(
													 [&](string& diagnostic)
													 {
														 if (source->strPatternId == pattern->strPatternId &&
															 sourceStage.strStageId == stage->strStageId)
														 {
															 return true;
														 }

														 return m_pBalanceTool->Remove_ValtanStageActionDraft(
																	source->strPatternId,
																	sourceStage.strStageId,
																	action,
																	diagnostic) &&
																m_pBalanceTool->Upsert_ValtanStageActionDraft(
																	pattern->strPatternId,
																	stage->strStageId,
																	action,
																	diagnostic);
													 },
													 status)
											   : m_pBalanceTool->Upsert_ValtanStageActionDraft(
													 pattern->strPatternId,
													 stage->strStageId,
													 action,
													 status);

					if (applied)
					{
						Select_Stage(
							*pattern,
							*stage,
							DETAIL_OWNER::GAMEPLAY_STAGE,
							stage->strStageId + "/action/" + key);
						Refresh_ResourceEditPreview(pattern, status);
					}

					m_strStatus = status;
				}

				ImGui::EndDisabled();
				ImGui::PopID();
			}
		}
	}

	if (domain == RESOURCE_DOMAIN::SUMMON || domain == RESOURCE_DOMAIN::WORLD)
	{
		if (ImGui::CollapsingHeader("Existing occurrences"))
		{
			Render_WorldObjectResources();
		}
	}
}

void CValtanActionWorkbench::Refresh_ResourceEditPreview(const VALTAN_PATTERN_VIEW* pattern, string& status)
{
	// 모든 pane이 반환할 때까지 불변 frame view의 저장소를 유지한다.
	Invalidate_TimelineCache();
	Refresh_PatternLocalPreviewAfterMutation(pattern, status);
	m_strStatus = status;
}

bool_t CValtanActionWorkbench::Append_EffectResourceAtPatternEnd(const string& sourcePatternId, string& status)
{
	const string patternId = sourcePatternId;

	// 판단 1. m_pBalanceTool의 멤버 Apply_ValtanCompositionDraftTransaction에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_pBalanceTool || m_strEffectAddAssetId.empty())
	{
		status = "Select a Pattern and a saved Effect before Append.";
		return false;
	}

	const bool v1 = m_eEffectAddResourceKind == EFFECT_RESOURCE_KIND::V1_PATTERN;
	uint32_t durationMs = 1000u;

	if (v1)
	{
		const auto document = CEffectCatalog::Find(m_strEffectAddAssetId);

		if (!document)
		{
			status = "Effect Append rejected: the saved Effect resource is unavailable.";
			return false;
		}

		const auto span = ResolveEffectDocumentSpanMs(*document);

		if (span > 0u)
		{
			durationMs = span;
		}
	}
	else
	{
		const auto snapshot = CEffectV2Catalog::Get().Get_Snapshot();

		if (!snapshot || !snapshot->Is_Ready() || !snapshot->Can_MutateBossValtanBindings())
		{
			status = "Effect Append requires the editable V2 resource catalog.";
			return false;
		}

		EFFECT_V2_BINDING resource;

		if (m_eEffectAddResourceKind == EFFECT_RESOURCE_KIND::V2_GROUP)
		{
			resource.strGroupId = m_strEffectAddAssetId;
		}
		else
		{
			resource.strEffectId = m_strEffectAddAssetId;
		}

		const auto span = ResolveEffectV2ResourceSpanMs(*snapshot, resource);

		if (!span.bResolved)
		{
			status = "Effect Append rejected: the V2 resource lifetime is invalid.";
			return false;
		}

		if (!span.bUnbounded && span.fMilliseconds > 0.0)
		{
			durationMs = static_cast<uint32_t>((std::min)(600000.0, (std::max)(1.0, std::ceil(span.fMilliseconds))));
		}
	}

	EFFECT_APPEND_RESULT result;
	auto& [candidate, stageId, occurrenceId, endMs] = result;

	// 람다 사유: (1) 현재 읽기 사본에서 해당 행의 식별자 또는 표시 조건을 검사한다.
	const bool applied = CEffectV2Catalog::Get().Apply_BossValtanBindingDraftTransaction(
		[&](string& effectStatus)
		{
			// 람다 사유: (1) 현재 읽기 사본에서 해당 행의 식별자 또는 표시 조건을 검사한다.
			return m_pBalanceTool->Apply_ValtanCompositionDraftTransaction(
				[&](string& diagnostic)
				{
					return Stage_AppendedEffect(patternId, durationMs, v1, result, diagnostic);
				},
				effectStatus);
		},
		status);

	if (!applied)
	{
		return false;
	}

	const auto& created = candidate.Stages.back();

	Select_Stage(candidate, created, DETAIL_OWNER::EFFECT, occurrenceId);
	m_bDetailsWindowVisible = true;
	m_strEffectEditIdentity.clear();
	m_iEffectV2AddStartMs = 0u;
	m_bEffectAddUsesStageClock = true;
	m_iEffectV2CatalogRevision = CEffectV2Catalog::Get().Get_Revision();
	m_bAuthoringDraftDirty = m_pBalanceTool->Is_ValtanDraftDirty();
	Invalidate_EffectivePatternCache();
	Invalidate_TimelineCache();
	status = "Appended Effect at Pattern end (" + std::to_string(endMs) + " ms) in " + stageId +
			 ". Set Boss or Map placement in Box Detail; Save when ready.";
	Refresh_PatternLocalPreviewAfterMutation(&candidate, status);

	return true;
}

bool CValtanActionWorkbench::Stage_AppendedEffect(
	const string& patternId, uint32_t durationMs, bool v1, EFFECT_APPEND_RESULT& result, string& diagnostic)
{
	auto& [candidate, stageId, occurrenceId, endMs] = result;
	string actionId;
	uint32_t cueStartMs = 0u;

	if (!m_pBalanceTool->Get_ValtanPatternDraft(patternId, candidate, diagnostic))
	{
		return false;
	}

	// 판단 1. candidate.Stages에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (candidate.Stages.empty())
	{
		diagnostic = "Effect Append requires the Pattern's empty seed Stage.";
		return false;
	}

	for (const auto& stage : candidate.Stages)
	{
		endMs += stage.iDurationMs;
	}

	if (candidate.bManualServerTest)
	{
		if (!m_pBalanceTool->Can_Edit_ValtanManualStageTopology(patternId, diagnostic))
		{
			return false;
		}

		uint64_t hash = 14695981039346656037ull;

		for (const unsigned char ch : patternId)
		{
			hash = (hash ^ ch) * 1099511628211ull;
		}

		for (uint32_t ordinal = 1u; ordinal <= 9999u; ++ordinal)
		{
			const string proposed = "EFFECT_APPEND_" + std::to_string(ordinal);
			const string action = "valtan.effect.append." + std::to_string(hash) + ".stage." + std::to_string(ordinal);

			if (std::none_of(
					candidate.Stages.begin(),
					candidate.Stages.end(),
					[&](const auto& stage)
					{
						return stage.strStageId == proposed || stage.strActionId == action;
					}))
			{
				stageId = proposed;
				actionId = action;
				break;
			}
		}

		// 판단 2. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
		if (stageId.empty())
		{
			diagnostic = "Effect Append exhausted Stage identities.";
			return false;
		}

		const string afterStage = candidate.Stages.back().strStageId;

		if (!m_pBalanceTool->Insert_ValtanManualStageAfter(
				patternId,
				afterStage,
				stageId,
				actionId,
				"ACTIVE",
				durationMs,
				diagnostic))
		{
			return false;
		}
	}
	else
	{
		// canonical gameplay의 기존 Stage graph를 유지한다.
		// 마지막 clock만 늘리고 이전 끝 뒤에 독립 Effect를 배치한다.
		const auto terminal = candidate.Stages.back();
		CBalanceTool::PATTERN_STAGE_EDIT draft;

		if (!m_pBalanceTool->Get_ValtanStageDraft(patternId, terminal.strStageId, draft, diagnostic))
		{
			return false;
		}

		if (uint64_t(draft.durationMs) + durationMs > 600000u)
		{
			diagnostic = "Effect Append would exceed the 600-second Stage clock.";
			return false;
		}

		stageId = terminal.strStageId;
		actionId = terminal.strActionId;
		cueStartMs = draft.durationMs;
		draft.durationMs += durationMs;

		if (!draft.animationSlots.empty() && draft.animationEndPolicy == "EXACT")
		{
			draft.animationEndPolicy = "HOLD_LAST_POSE";
		}

		if (!SetValtanStageDraftWithSoundDependencyAdmission(
				m_pAnimationTool,
				m_pBalanceTool,
				m_bPatternShakesReady ? &m_PatternShakes : nullptr,
				candidate,
				terminal,
				draft,
				diagnostic))
		{
			return false;
		}
	}

	if (!m_pBalanceTool->Get_ValtanPatternDraft(patternId, candidate, diagnostic))
	{
		return false;
	}

	const auto stage = std::find_if(
		candidate.Stages.begin(),
		candidate.Stages.end(),
		// 람다 사유: (1) 현재 읽기 사본에서 해당 행의 식별자 또는 표시 조건을 검사한다.
		[&](const auto& row)
		{
			return row.strStageId == stageId;
		});

	// 판단 3. candidate.Stages의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (stage == candidate.Stages.end())
	{
		diagnostic = "Effect Append could not resolve the new Stage.";
		return false;
	}

	if (v1)
	{
		VALTAN_PRODUCT_EFFECT_CUE_VIEW cue;
		cue.strBindingId = BuildNextCompositionEffectCueId(candidate, *stage);
		cue.strOccurrenceId = cue.strBindingId + ".occurrence.01";
		cue.strPatternId = patternId;
		cue.strStageId = stageId;
		cue.strActionId = actionId;
		cue.bUsesStageClock = true;
		cue.iStageOffsetMs = cue.iSourceStartMs = cueStartMs;
		cue.strEffectAssetId = m_strEffectAddAssetId;
		cue.strAnchorSlotId = "root";
		cue.eFollowPolicy = EFFECT_FOLLOW_POLICY::FOLLOW;
		cue.strFollowPolicy = "follow";
		cue.eStopPolicy = EFFECT_STOP_POLICY::NATURAL;
		cue.strStopPolicy = "natural";
		cue.strRepeatPolicy = "once";
		cue.bHasExplicitScalePolicy = true;
		cue.eScalePolicy = VALTAN_PATTERN_EFFECT_SCALE_POLICY::OWNER_RELATIVE;
		cue.strScalePolicy = "OWNER_RELATIVE";
		cue.iStageDurationMs = stage->iDurationMs;

		if (cue.strBindingId.empty() ||
			!ValidateValtanEffectInvocationClock(m_pAnimationTool, *stage, cue, diagnostic) ||
			!m_pBalanceTool->Add_ValtanStageEffectCue(patternId, stageId, actionId, cue, diagnostic))
		{
			return false;
		}

		occurrenceId = cue.strOccurrenceId;
	}
	else
	{
		if (!CEffectV2Catalog::Get().Stage_AppendBossValtanStageBinding(
				m_strEffectAddAssetId,
				m_eEffectAddResourceKind == EFFECT_RESOURCE_KIND::V2_GROUP,
				patternId,
				stageId,
				actionId,
				cueStartMs,
				diagnostic))
		{
			return false;
		}

		const auto snapshot = CEffectV2Catalog::Get().Get_Snapshot();

		// 판단 4. snapshot의 멤버 Get_BossValtanBindings에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!snapshot)
		{
			diagnostic = "Effect Append lost the staged V2 catalog.";
			return false;
		}

		for (const auto& binding : snapshot->Get_BossValtanBindings())
		{
			if (binding.strPatternId == patternId && binding.strStageId == stageId && binding.strActionId == actionId &&
				binding.iStartMs == cueStartMs &&
				(binding.strEffectId == m_strEffectAddAssetId || binding.strGroupId == m_strEffectAddAssetId))
			{
				occurrenceId = BuildEffectV2BindingStableId(binding);
				break;
			}
		}

		if (occurrenceId.empty())
		{
			diagnostic = "Effect Append could not resolve the new binding.";
			return false;
		}
	}

	return m_pBalanceTool->Get_ValtanPatternDraft(patternId, candidate, diagnostic);
}

// 워크벤치의 개별 창을 열거나 숨기는 메뉴를 그린다.
void CValtanActionWorkbench::Render_WindowMenu()
{
	if (!ImGui::BeginMenuBar())
	{
		return;
	}

	if (ImGui::BeginMenu("Windows"))
	{
		ImGui::MenuItem("Patterns", nullptr, &m_bPatternsWindowVisible);
		ImGui::MenuItem("Preview", nullptr, &m_bPreviewWindowVisible);
		ImGui::MenuItem("Sequencer", nullptr, &m_bSequencerWindowVisible);
		ImGui::MenuItem("Box Detail", nullptr, &m_bDetailsWindowVisible);
		ImGui::MenuItem("Resources", nullptr, &m_bResourcesWindowVisible);
		ImGui::MenuItem("Boss Pattern", nullptr, &m_bBossPatternWindowVisible);
		ImGui::Separator();

		// 판단 1. ‘Show All’에 선택 입력이 들어온 프레임에만 m_bPatternsWindowVisible에 true 값을 저장한다.
		if (ImGui::MenuItem("Show All"))
		{
			m_bPatternsWindowVisible = true;
			m_bPreviewWindowVisible = true;
			m_bSequencerWindowVisible = true;
			m_bDetailsWindowVisible = true;
			m_bResourcesWindowVisible = true;
			m_bBossPatternWindowVisible = true;
		}

		if (ImGui::MenuItem("Reset Window Layout"))
		{
			m_TimelinePanel.maximized = false;
			m_bResetLayoutRequested = true;
		}

		ImGui::EndMenu();
	}

	ImGui::EndMenuBar();
}

// 세션 창을 표시하도록 요청한 경우에만 현재 뷰포트에 창을 열어 그 상태를 전달한다.
bool_t CValtanActionWorkbench::Render_SessionWindow(
	const VALTAN_PATTERN_VIEW* const pPattern,
	const VALTAN_STAGE_VIEW* const pStage,
	const bool_t bPatternMutationAdmitted)
{
	if (!m_bSessionWindowVisible)
	{
		return false;
	}

	const ImGuiViewport* const pViewport = ImGui::GetMainViewport();
	const COMPOSITION_DEFAULT_LAYOUT Layout = BuildCompositionDefaultLayout(pViewport);
	const ImGuiCond Condition = m_bApplyResetLayoutThisFrame ? ImGuiCond_Always : ImGuiCond_FirstUseEver;
	ImGui::SetNextWindowPos(Layout.SessionPos, Condition);
	ImGui::SetNextWindowSize(Layout.SessionSize, Condition);

	// 판단 1. 위젯 내용을 그리지 않는 경로에서도 방금 연 ImGui 범위를 닫은 뒤 반환해야 다음 창의 스택이 맞는다.
	if (!ImGui::Begin("Server Replay###CompositionSessionWindow", &m_bSessionWindowVisible, ImGuiWindowFlags_MenuBar))
	{
		Render_WindowMenu();
		ImGui::End();
		return false;
	}

	Render_WindowMenu();

	if (Render_Toolbar(pPattern, bPatternMutationAdmitted))
	{
		ImGui::End();
		return true;
	}

	ImGui::End();

	return false;
}

// 호출 위치 · CValtanActionWorkbench::Render
// 패턴 목록 전용 창을 열고 패턴 선택·편집 입력을 처리한다.
void CValtanActionWorkbench::Render_PatternsWindow(
	const VALTAN_PATTERN_VIEW* const pPattern, const VALTAN_STAGE_VIEW* const, const bool_t bPatternMutationAdmitted)
{
	if (!m_bPatternsWindowVisible)
	{
		return;
	}

	const ImGuiViewport* const pViewport = ImGui::GetMainViewport();
	const COMPOSITION_DEFAULT_LAYOUT Layout = BuildCompositionDefaultLayout(pViewport);
	const ImGuiCond Condition = m_bApplyResetLayoutThisFrame ? ImGuiCond_Always : ImGuiCond_FirstUseEver;

	// 판단 1. 탭 열기 요청은 다음 패턴 창을 여는 시점에 적용한다. 창 자체가 접혀 있으면 목록과 편집 입력을 그리지
	// 않는다.
	if (m_iRequestedPatternTab >= 0)
	{
		ImGui::SetNextWindowCollapsed(false, ImGuiCond_Always);
		ImGui::SetNextWindowFocus();
	}

	ImGui::SetNextWindowPos(Layout.PatternsPos, Condition);
	ImGui::SetNextWindowSize(Layout.PatternsSize, Condition);

	const bool_t bWindowVisible = ImGui::Begin(
		"Composition Actions###CompositionPatternsWindow",
		&m_bPatternsWindowVisible,
		ImGuiWindowFlags_MenuBar);

	Render_PendingPatternSelectionModal();

	if (!bWindowVisible)
	{
		Render_WindowMenu();
		ImGui::End();
		return;
	}

	Render_WindowMenu();
	Render_PatternsPane(pPattern, nullptr, bPatternMutationAdmitted);
	ImGui::End();
}

// 호출 위치 · CValtanActionWorkbench::Render_PatternsWindow
// 패턴 선택 패널의 목록과 편집 조작을 그린다.
void CValtanActionWorkbench::Render_PatternsPane(
	const VALTAN_PATTERN_VIEW* const pPattern, const VALTAN_STAGE_VIEW* const, const bool_t bPatternMutationAdmitted)
{
	ImGui::TextDisabled("Canonical admission: %s", Admission_Label());
	ImGui::SameLine();

	// 판단 1. ‘Reload Canonical’에 선택 입력이 들어온 프레임에만 m_bWorkbenchReloadRequested에 true 값을 저장한다.
	if (ImGui::SmallButton("Reload Canonical"))
	{
		m_bWorkbenchReloadRequested = true;
	}

	if (!m_strStatus.empty())
	{
		ImGui::TextWrapped("Canonical status: %s", m_strStatus.c_str());
	}

	ImGui::Separator();

	if (ImGui::BeginTabBar("##CompositionPatternDomainTabs"))
	{
		// 판단 2. 현재 선택된 탭에서만 해당 편집 항목을 구성한다. 탭의 시작과 종료가 같은 분기에 놓인다.
		if (ImGui::BeginTabItem(
				"Patterns / Stages",
				nullptr,
				0 == m_iRequestedPatternTab ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None))
		{
			Render_Browser(pPattern);
			ImGui::EndTabItem();
		}

		if (ImGui::BeginTabItem(
				"Create New Pattern",
				nullptr,
				1 == m_iRequestedPatternTab ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None))
		{
			ImGui::BeginDisabled(!bPatternMutationAdmitted);

			// 판단 3. m_pAnimationTool의 참조를 얻은 경우에만 멤버 Render_ValtanCompositionPatternCreator에 접근한다.
			if (nullptr != m_pAnimationTool)
			{
				m_pAnimationTool->Render_ValtanCompositionPatternCreator();
			}
			else
			{
				ImGui::TextDisabled("Animation Intake owner is unavailable.");
			}

			ImGui::EndDisabled();
			ImGui::EndTabItem();
		}

		ImGui::EndTabBar();
		m_iRequestedPatternTab = -1;
	}
}

// 호출 위치 · CValtanActionWorkbench::Render
// 선택 패턴을 확인할 미리보기 창의 내용과 재생 조작을 그린다.
void CValtanActionWorkbench::Render_PreviewWindow(
	const VALTAN_PATTERN_VIEW* const pPattern,
	const bool_t bLocalPreviewAdmitted,
	const bool_t bServerVerificationAdmitted)
{
	if (!m_bPreviewWindowVisible)
	{
		return;
	}

	const ImGuiViewport* const pViewport = ImGui::GetMainViewport();
	const COMPOSITION_DEFAULT_LAYOUT Layout = BuildCompositionDefaultLayout(pViewport);
	const ImGuiCond Condition = m_bApplyResetLayoutThisFrame ? ImGuiCond_Always : ImGuiCond_FirstUseEver;
	ImGui::SetNextWindowPos(Layout.PreviewPos, Condition);
	ImGui::SetNextWindowSize(Layout.PreviewSize, Condition);

	// 판단 1. 미리보기 창의 닫힘 상태와 ImGui의 접힘 상태를 따로 본다. 창 내용이 보이는 프레임에만 미리보기
	// 컨트롤이 입력을 받는다.
	if (ImGui::Begin(
			"Composition Preview###CompositionPreviewWindow",
			&m_bPreviewWindowVisible,
			ImGuiWindowFlags_MenuBar))
	{
		Render_WindowMenu();
		Render_Preview(pPattern, bLocalPreviewAdmitted, bServerVerificationAdmitted);
	}
	else
	{
		Render_WindowMenu();
	}

	ImGui::End();
}

// 호출 위치 · CValtanActionWorkbench::Render
// 시퀀서 창에서 현재 문서의 트랙과 편집 상태를 표시한다.
void CValtanActionWorkbench::Render_SequencerWindow(
	const VALTAN_PATTERN_VIEW* const pPattern,
	const bool_t bLocalPreviewAdmitted,
	const bool_t bMutationAdmitted,
	const bool_t bPatternMutationAdmitted)
{
	if (!m_bSequencerWindowVisible)
	{
		m_TimelinePanel.maximized = false;
		return;
	}

	const ImGuiViewport* const pViewport = ImGui::GetMainViewport();
	const COMPOSITION_DEFAULT_LAYOUT Layout = BuildCompositionDefaultLayout(pViewport);
	const ImGuiCond Condition = m_bApplyResetLayoutThisFrame ? ImGuiCond_Always : ImGuiCond_FirstUseEver;
	const char_t* pWindowTitle = "Composition Sequencer###CompositionSequencerWindowResizableV3";
	ImGuiWindowFlags WindowFlags = ImGuiWindowFlags_MenuBar;

	// 판단 1. 최대화 상태에서는 타임라인을 현재 뷰포트에 맞춘다. 최대화 창을 닫은 경우 일반 시퀀서의 가시성과 다시 맞춰
	// 다음 프레임에 빈 전체 화면을 남기지 않는다.
	if (m_TimelinePanel.maximized && nullptr != pViewport)
	{
		pWindowTitle = "Composition Timeline###CompositionTimelineMaximizedOverlay";
		WindowFlags |= ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings;

		const ImVec2 MaximizedPos(
			pViewport->WorkPos.x + pViewport->WorkSize.x * 0.02f,
			pViewport->WorkPos.y + pViewport->WorkSize.y * 0.02f);
		const ImVec2 MaximizedSize(pViewport->WorkSize.x * 0.96f, pViewport->WorkSize.y * 0.96f);
		ImGui::SetNextWindowPos(MaximizedPos, ImGuiCond_Always);
		ImGui::SetNextWindowSize(MaximizedSize, ImGuiCond_Always);
		ImGui::SetNextWindowCollapsed(false, ImGuiCond_Always);
	}
	else
	{
		ImGui::SetNextWindowPos(Layout.SequencerPos, Condition);
		ImGui::SetNextWindowSize(Layout.SequencerSize, Condition);
	}

	bool_t bMaximizedOverlayOpen = true;
	bool_t* const pWindowOpen = m_TimelinePanel.maximized ? &bMaximizedOverlayOpen : &m_bSequencerWindowVisible;
	const bool_t bWindowVisible = ImGui::Begin(pWindowTitle, pWindowOpen, WindowFlags);

	if (bWindowVisible)
	{
		Render_WindowMenu();
		Render_Timeline(pPattern, bLocalPreviewAdmitted, bMutationAdmitted, bPatternMutationAdmitted);
	}
	else
	{
		Render_WindowMenu();
	}

	ImGui::End();

	if (m_TimelinePanel.maximized && !bMaximizedOverlayOpen)
	{
		m_TimelinePanel.maximized = false;
	}
}

// 호출 위치 · CValtanActionWorkbench::Render
// 현재 선택한 타임라인 항목의 세부 속성을 상세 창에 표시한다.
void CValtanActionWorkbench::Render_DetailsWindow()
{
	if (!m_bDetailsWindowVisible)
	{
		return;
	}

	const ImGuiViewport* const pViewport = ImGui::GetMainViewport();
	const COMPOSITION_DEFAULT_LAYOUT Layout = BuildCompositionDefaultLayout(pViewport);
	const ImGuiCond Condition = m_bApplyResetLayoutThisFrame ? ImGuiCond_Always : ImGuiCond_FirstUseEver;
	ImGui::SetNextWindowPos(Layout.DetailsPos, Condition);
	ImGui::SetNextWindowSize(Layout.DetailsSize, Condition);

	// 판단 1. 상세 창이 닫히거나 접히면 선택 객체의 속성 입력을 만들지 않는다. 보이는 창에서만 현재 선택을 편집해 다른
	// 창의 입력과 섞이지 않게 한다.
	if (ImGui::Begin("Box Detail###CompositionDetailsWindow", &m_bDetailsWindowVisible, ImGuiWindowFlags_MenuBar))
	{
		Render_WindowMenu();
		CBoxDetail::Render(*this, BOX_DETAIL_HOST::STANDALONE);
	}
	else
	{
		Render_WindowMenu();
	}

	ImGui::End();
}

// 호출 위치 · CValtanActionWorkbench::Render
// 워크벤치가 제공하는 조합·이펙트 등 자원 목록을 별도 창에 표시한다.
void CValtanActionWorkbench::Render_ResourcesWindow(
	const VALTAN_PATTERN_VIEW* const pPattern, const bool_t bMutationAdmitted, const bool_t bPatternMutationAdmitted)
{
	if (!m_bResourcesWindowVisible)
	{
		return;
	}

	const ImGuiViewport* const pViewport = ImGui::GetMainViewport();
	const COMPOSITION_DEFAULT_LAYOUT Layout = BuildCompositionDefaultLayout(pViewport);
	const ImGuiCond Condition = m_bApplyResetLayoutThisFrame ? ImGuiCond_Always : ImGuiCond_FirstUseEver;

	// 판단 1. 리소스 열기 요청이 포커스와 확장을 요구한 경우에만 뷰포트 크기를 반영한다. 사용자가 이미 정한 창 크기와
	// 초점을 매 프레임 덮지 않는다.
	if (m_bResourcesWindowExpandRequested && nullptr != pViewport)
	{
		const ImVec2 ExpandedPos(
			pViewport->WorkPos.x + pViewport->WorkSize.x * 0.08f,
			pViewport->WorkPos.y + pViewport->WorkSize.y * 0.12f);
		const ImVec2 ExpandedSize(pViewport->WorkSize.x * 0.62f, pViewport->WorkSize.y * 0.72f);
		ImGui::SetNextWindowPos(ExpandedPos, ImGuiCond_Always);
		ImGui::SetNextWindowSize(ExpandedSize, ImGuiCond_Always);
		ImGui::SetNextWindowCollapsed(false, ImGuiCond_Always);
	}
	else
	{
		ImGui::SetNextWindowPos(Layout.ResourcesPos, Condition);
		ImGui::SetNextWindowSize(Layout.ResourcesSize, Condition);
	}

	if (m_bResourcesWindowFocusRequested)
	{
		ImGui::SetNextWindowFocus();
	}

	m_bResourcesWindowExpandRequested = false;
	m_bResourcesWindowFocusRequested = false;

	if (!ImGui::Begin(
			"Composition Resources###CompositionResourcesWindowResizableV2",
			&m_bResourcesWindowVisible,
			ImGuiWindowFlags_MenuBar))
	{
		Render_WindowMenu();
		ImGui::End();
		return;
	}

	Render_WindowMenu();
	Render_ResourcesPane(pPattern, bMutationAdmitted, bPatternMutationAdmitted);
	ImGui::End();
}

// 호출 위치 · CValtanActionWorkbench::Render_ResourcesWindow
void CValtanActionWorkbench::Render_ResourcesPane(
	const VALTAN_PATTERN_VIEW* const pPattern, const bool_t bMutationAdmitted, const bool_t bPatternMutationAdmitted)
{
	m_bCompositionResourcesFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);

	// 선택은 명시적인 Stage 추가 대상이며 숨겨 둔 고정 ID를 사용하지 않는다.
	// 판단 1. 아래 Pattern-end Append는 이 대상이나 선택 Animation에 의존하지 않는다.
	RESOURCE_EDIT_TARGET target{pPattern, nullptr, bMutationAdmitted, bPatternMutationAdmitted};

	if (pPattern && pPattern->strPatternId == m_strSelectedPatternId)
	{
		const auto selected = std::find_if(
			pPattern->Stages.begin(),
			pPattern->Stages.end(),
			[this](const auto& stage)
			{
				return stage.strStageId == m_strSelectedStageId;
			});

		if (selected != pPattern->Stages.end())
		{
			target.stage = &*selected;
		}
	}

	if (target.pattern && target.stage &&
		(m_strResourceTargetPatternId != target.pattern->strPatternId ||
		 m_strResourceTargetStageId != target.stage->strStageId))
	{
		m_strResourceTargetPatternId = target.pattern->strPatternId;
		m_strResourceTargetStageId = target.stage->strStageId;

		const auto* clip = ResolveEffectAppendClip(
			*target.stage,
			{},
			m_strSelectedStableId,
			ResolveAppendCursorClipId(
				m_TimelineItems,
				target.pattern->strPatternId,
				target.stage->strStageId,
				m_iPlayheadMs));

		m_strResourceTargetClipOccurrenceId = clip ? clip->strClipOccurrenceId : string{};
		m_strEffectAddClipOccurrenceId = m_strResourceTargetClipOccurrenceId;
		m_strSoundAddClipOccurrenceId.clear();
		m_iEffectV2AddStartMs = 0u;
	}

	ImGui::TextDisabled(
		"Append: Pattern end | Add to selected Stage: %s",
		target.stage ? target.stage->strStageId.c_str() : "select a Stage");
	CCompositionResourceTabBar tabs("##CompositionResourceDomainTabs", COMPOSITION_CATEGORY::BOSS_VALTAN);

	while (const auto track = tabs.Next_VisibleTrack(m_RequestedResourceTrack))
	{
		bool targetReplaced = false;

		switch (*track)
		{
		case RESOURCE_DOMAIN::ANIMATION:
			Render_SequenceBrowser(target.pattern, target.stage, target.canEditPattern);
			break;
		case RESOURCE_DOMAIN::EFFECT:
			targetReplaced = Render_EffectResourceTab(target);
			break;
		case RESOURCE_DOMAIN::SOUND:
			Render_SoundResourceTab(target);
			break;
		default:
			Render_SupplementalResources(*track, target.pattern, target.stage, target.canEditPattern);
			break;
		}

		if (targetReplaced)
		{
			break;
		}
	}
}

bool CValtanActionWorkbench::Render_EffectResourceTab(const RESOURCE_EDIT_TARGET& target)
{
	if (!m_bSemanticValtanEffectLoadAttempted)
	{
		Reload_SemanticValtanEffects();
	}

	// 판단 1. ‘Refresh Effect Catalog’에 선택 입력이 들어온 프레임에만 Reload_SemanticValtanEffects을 호출한다.
	if (ImGui::Button("Refresh Effect Catalog"))
	{
		Reload_SemanticValtanEffects();
	}

	if (!m_strEffectCatalogStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strEffectCatalogStatus.c_str());
	}

	ImGui::SetNextItemWidth(-1.f);

	if (ImGui::InputTextWithHint(
			"##CompositionResourceEffectSearch",
			"Search pattern name, saved Effect, group or ID...",
			m_EffectSearch.data(),
			m_EffectSearch.size()))
	{
		m_bEffectFilterDirty = true;
	}

	if (ImGui::Checkbox("Show other owners", &m_bShowOtherEffectOwners))
	{
		m_bEffectFilterDirty = true;
	}

	ImGui::TextWrapped(
		"Open Editor edits the reusable Effect. Append adds a separate Pattern box; it does not replace existing Effects. Rock spawns belong to Summon, hit geometry to Collider.");

	const auto IsFullRestore = [this](const EFFECT_RESOURCE_KIND kind, const string& id)
	{
		const auto label = m_EffectResourceLabels.find(id);

		return kind == EFFECT_RESOURCE_KIND::V1_PATTERN && label != m_EffectResourceLabels.end() &&
			   label->second.fullRestore;
	};
	const auto EffectName = [this, &IsFullRestore](const EFFECT_RESOURCE_KIND kind, const string& id)
	{
		const auto found = m_EffectResourceLabels.find(id);
		string name = found == m_EffectResourceLabels.end() ? id : found->second.displayName;

		if (IsFullRestore(kind, id))
		{
			name += " [Full Restore]";
		}

		return name;
	};
	const string Query = m_EffectSearch.data();

	if (m_bEffectFilterDirty || m_strEffectFilterQuery != Query)
	{
		m_FilteredEffectAssetIndices.clear();
		m_FilteredEffectV2DocumentIndices.clear();
		m_FilteredEffectV2GroupIndices.clear();
		m_FilteredEffectAssetIndices.reserve(m_SemanticValtanEffectAssetIds.size());

		for (size_t i = 0u; i < m_SemanticValtanEffectAssetIds.size(); ++i)
		{
			const auto& id = m_SemanticValtanEffectAssetIds[i];
			const auto label = m_EffectResourceLabels.find(id);

			if ((m_bShowOtherEffectOwners || id.starts_with("effect.valtan.")) &&
				(ContainsInsensitive(label == m_EffectResourceLabels.end() ? id : label->second.searchText, Query) ||
				 ContainsInsensitive(EffectName(EFFECT_RESOURCE_KIND::V1_PATTERN, id), Query)))
			{
				m_FilteredEffectAssetIndices.push_back(i);
			}
		}

		for (size_t i = 0u; i < m_EffectV2DocumentIds.size(); ++i)
		{
			if ((m_bShowOtherEffectOwners || m_EffectV2DocumentIds[i].starts_with("boss.valtan.")) &&
				ContainsInsensitive(m_EffectResourceLabels.at(m_EffectV2DocumentIds[i]).searchText, Query))
			{
				m_FilteredEffectV2DocumentIndices.push_back(i);
			}
		}

		for (size_t i = 0u; i < m_EffectV2GroupIds.size(); ++i)
		{
			if ((m_bShowOtherEffectOwners || m_EffectV2GroupIds[i].starts_with("boss.valtan.")) &&
				ContainsInsensitive(m_EffectResourceLabels.at(m_EffectV2GroupIds[i]).searchText, Query))
			{
				m_FilteredEffectV2GroupIndices.push_back(i);
			}
		}

		m_EffectResourceRows.clear();

		// 판단 2. m_EffectResourceRows에 넣을 값은 m_FilteredEffectAssetIndices의 각 항목에서 가져온다.
		for (const auto index : m_FilteredEffectAssetIndices)
		{
			m_EffectResourceRows.push_back({EFFECT_RESOURCE_KIND::V1_PATTERN, m_SemanticValtanEffectAssetIds[index]});
		}

		for (const auto index : m_FilteredEffectV2DocumentIndices)
		{
			m_EffectResourceRows.push_back({EFFECT_RESOURCE_KIND::V2_LEAF, m_EffectV2DocumentIds[index]});
		}

		for (const auto index : m_FilteredEffectV2GroupIndices)
		{
			m_EffectResourceRows.push_back({EFFECT_RESOURCE_KIND::V2_GROUP, m_EffectV2GroupIds[index]});
		}

		std::stable_sort(
			m_EffectResourceRows.begin(),
			m_EffectResourceRows.end(),
			[&](const auto& left, const auto& right)
			{
				return m_EffectResourceLabels.at(left.assetId).displayName <
					   m_EffectResourceLabels.at(right.assetId).displayName;
			});
		m_EffectResourceTree = {};

		for (size_t index = 0u; index < m_EffectResourceRows.size(); ++index)
		{
			auto& resource = m_EffectResourceRows[index];
			const auto& metadata = m_EffectResourceLabels.at(resource.assetId);
			resource.displayName = EffectName(resource.kind, resource.assetId);

			const char* kind = resource.kind == EFFECT_RESOURCE_KIND::V1_PATTERN ? "V1 Effect"
							   : resource.kind == EFFECT_RESOURCE_KIND::V2_GROUP ? "V2 Group"
																				 : "V2 Leaf";

			resource.label = resource.displayName +
							 (IsFullRestore(resource.kind, resource.assetId) ? string{} : " [" + string(kind) + "]") +
							 "##" + resource.assetId;

			if (IsFullRestore(resource.kind, resource.assetId))
			{
				// 추가 대상에 cue가 하나도 없어도 원본 clip 연결을 표시한다.
				set<string> patternNames;

				for (const auto& path : metadata.patternCategories)
				{
					if (path.size() >= 3u && path[0] == "Patterns")
					{
						patternNames.insert(path[1]);
					}
				}

				if (patternNames.empty())
				{
					patternNames.insert("Other restored sources");
				}

				for (const auto& name : patternNames)
				{
					InsertResourceTree(m_EffectResourceTree, {"Full Restore", name}, index);
				}
			}
			else
			{
				InsertEffectResourcePaths(
					m_EffectResourceTree,
					resource.kind == EFFECT_RESOURCE_KIND::V1_PATTERN,
					resource.kind == EFFECT_RESOURCE_KIND::V2_GROUP,
					metadata.categories,
					metadata.patternCategories,
					index);
			}
		}

		Mark_EffectResourceLeafLayout(m_EffectResourceTree);
		(void)FinalizeResourceTree(m_EffectResourceTree);
		m_strEffectFilterQuery = Query;
		m_bEffectFilterDirty = false;
	}

	ImGui::SeparatorText("Selected Effect -> Append Target");

	const char_t* const pEffectKind =
		EFFECT_RESOURCE_KIND::V1_PATTERN == m_eEffectAddResourceKind
			? "V1 Pattern"
			: (EFFECT_RESOURCE_KIND::V2_LEAF == m_eEffectAddResourceKind ? "V2 Leaf" : "V2 Group");
	const string SelectedEffectName = m_strEffectAddAssetId.empty()
										  ? "Select one Effect below."
										  : EffectName(m_eEffectAddResourceKind, m_strEffectAddAssetId);

	ImGui::TextWrapped("%s", SelectedEffectName.c_str());

	// 판단 3. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered() && !m_strEffectAddAssetId.empty())
	{
		ImGui::SetTooltip("%s\n%s", pEffectKind, m_strEffectAddAssetId.c_str());
	}

	if (const auto selected = m_EffectResourceLabels.find(m_strEffectAddAssetId);
		selected != m_EffectResourceLabels.end() && !selected->second.status.empty())
	{
		ImGui::TextWrapped("Selected source: %s", selected->second.status.c_str());
	}

	const bool_t bResourcePreviewAdmitted =
		!m_strEffectAddAssetId.empty() && !IsValtanServerPlaybackBusy(m_pValtanBossTool);

	ImGui::BeginDisabled(!bResourcePreviewAdmitted);

	if (ImGui::Button("Preview Selected Effect##ResourceEffect") && bResourcePreviewAdmitted)
	{
		m_PendingEffectResourcePreview = EFFECT_RESOURCE_KEY{
			m_eEffectAddResourceKind == EFFECT_RESOURCE_KIND::V1_PATTERN ? EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT
			: m_eEffectAddResourceKind == EFFECT_RESOURCE_KIND::V2_LEAF  ? EFFECT_RESOURCE_OWNER_KIND::V2_LEAF
																		 : EFFECT_RESOURCE_OWNER_KIND::V2_GROUP,
			m_strEffectAddAssetId};
	}

	ImGui::EndDisabled();

	if (!m_strEffectAddAssetId.empty())
	{
		ImGui::SameLine();
	}

	if (!m_strEffectAddAssetId.empty() && ImGui::Button("Open Editor##ResourceEffect"))
	{
		m_PendingEffectResourceOpen = EFFECT_RESOURCE_KEY{
			m_eEffectAddResourceKind == EFFECT_RESOURCE_KIND::V1_PATTERN ? EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT
			: m_eEffectAddResourceKind == EFFECT_RESOURCE_KIND::V2_LEAF  ? EFFECT_RESOURCE_OWNER_KIND::V2_LEAF
																		 : EFFECT_RESOURCE_OWNER_KIND::V2_GROUP,
			m_strEffectAddAssetId};
	}

	if (!m_strEffectAddAssetId.empty())
	{
		ImGui::SameLine();
	}

	if (!m_strEffectAddAssetId.empty() && ImGui::Button("Copy Selected Effect Resource"))
	{
		CCompositionClipboard::Get().Write(CaptureEffectResource(
			m_strEffectAddAssetId,
			m_eEffectAddResourceKind == EFFECT_RESOURCE_KIND::V1_PATTERN ? "V1_EFFECT"
			: m_eEffectAddResourceKind == EFFECT_RESOURCE_KIND::V2_LEAF  ? "LEAF"
																		 : "GROUP"));
		m_strStatus = "Copied the reusable Effect resource.";
	}

	const bool_t bV1Selection = EFFECT_RESOURCE_KIND::V1_PATTERN == m_eEffectAddResourceKind;
	ImGui::TextWrapped(
		"Append places the Effect after the Pattern end. Existing gameplay Stages are preserved; no Stage or Animation selection is required.");

	const bool appendEndReady = target.pattern && m_pBalanceTool && target.canEditPattern &&
								!m_strEffectAddAssetId.empty() && (bV1Selection || target.canEditStage);

	ImGui::BeginDisabled(!appendEndReady);

	const bool appendEnd = ImGui::Button("Append Effect to Pattern End") && appendEndReady;
	ImGui::EndDisabled();

	if (appendEnd && Append_EffectResourceAtPatternEnd(target.pattern->strPatternId, m_strStatus))
	{
		m_RequestedResourceTrack.reset();
		return true;
	}

	if (ImGui::CollapsingHeader("Add to selected Stage (optional)##ResourceEffectTarget"))
	{
		if (bV1Selection)
		{
			ImGui::Checkbox("Independent Effect (Stage clock)", &m_bEffectAddUsesStageClock);

			if (m_bEffectAddUsesStageClock)
			{
				ImGui::InputScalar("Stage start (ms)##ResourceEffect", ImGuiDataType_U32, &m_iEffectV2AddStartMs);
				ImGui::TextDisabled("No Animation is required. Set Boss or Map placement in Box Detail after Append.");
			}

			const VALTAN_CLIP_OCCURRENCE_VIEW* pEffectTargetClip = nullptr;

			// 판단 4. target.stage의 참조를 얻은 경우에만 멤버 strStageId에 접근한다.
			if (nullptr != target.stage)
			{
				pEffectTargetClip = ResolveEffectAppendClip(
					*target.stage,
					m_strEffectAddClipOccurrenceId,
					m_strSelectedStableId,
					ResolveAppendCursorClipId(
						m_TimelineItems,
						target.pattern->strPatternId,
						target.stage->strStageId,
						m_iPlayheadMs));

				// 판단 4-1. pEffectTargetClip의 참조를 얻은 경우에만 멤버 strClipOccurrenceId에 접근한다.
				if (nullptr != pEffectTargetClip)
				{
					m_strEffectAddClipOccurrenceId = pEffectTargetClip->strClipOccurrenceId;
				}
			}

			const string EffectClipPreview = nullptr == pEffectTargetClip ? "No Animation in this Stage"
																		  : pEffectTargetClip->strClipName + " | " +
																				pEffectTargetClip->strClipOccurrenceId;

			if (!m_bEffectAddUsesStageClock &&
				ImGui::BeginCombo("Attach to Animation Box##ResourceEffect", EffectClipPreview.c_str()))
			{
				if (nullptr != target.stage)
				{
					for (const VALTAN_CLIP_OCCURRENCE_VIEW& Clip : target.stage->ClipOccurrences)
					{
						const bool_t bSelected = Clip.strClipOccurrenceId == m_strEffectAddClipOccurrenceId;
						const string Label = Clip.strClipName + " | " + Clip.strClipOccurrenceId;

						if (ImGui::Selectable(Label.c_str(), bSelected))
						{
							m_strEffectAddClipOccurrenceId = Clip.strClipOccurrenceId;
							pEffectTargetClip = &Clip;
						}
					}
				}

				ImGui::EndCombo();
			}

			const bool_t bEffectAppendAdmitted =
				nullptr != target.pattern && nullptr != target.stage && nullptr != m_pBalanceTool &&
				target.canEditPattern &&
				(m_bEffectAddUsesStageClock
					 ? m_iEffectV2AddStartMs < target.stage->iDurationMs
					 : (nullptr != pEffectTargetClip && "WAIT" != target.stage->strSequenceRole)) &&
				!m_strEffectAddAssetId.empty();

			ImGui::BeginDisabled(!bEffectAppendAdmitted);

			if (ImGui::Button("Append Effect to Pattern Draft") && bEffectAppendAdmitted)
			{
				VALTAN_PRODUCT_EFFECT_CUE_VIEW Cue;
				Cue.strBindingId = BuildNextCompositionEffectCueId(*target.pattern, *target.stage);
				Cue.strOccurrenceId = Cue.strBindingId + ".occurrence.01";
				Cue.strPatternId = target.pattern->strPatternId;
				Cue.strStageId = target.stage->strStageId;
				Cue.strActionId = target.stage->strActionId;
				Cue.bUsesStageClock = m_bEffectAddUsesStageClock;
				Cue.strClipOccurrenceId = Cue.bUsesStageClock ? string{} : pEffectTargetClip->strClipOccurrenceId;
				Cue.iStageOffsetMs = Cue.bUsesStageClock ? m_iEffectV2AddStartMs : 0u;
				Cue.strEffectAssetId = m_strEffectAddAssetId;
				Cue.strAnchorSlotId = "root";
				Cue.eFollowPolicy = EFFECT_FOLLOW_POLICY::FOLLOW;
				Cue.strFollowPolicy = "follow";
				Cue.eStopPolicy = EFFECT_STOP_POLICY::NATURAL;
				Cue.strStopPolicy = "natural";
				Cue.strRepeatPolicy = "once";
				Cue.eScalePolicy = VALTAN_PATTERN_EFFECT_SCALE_POLICY::OWNER_RELATIVE;
				Cue.strScalePolicy = "OWNER_RELATIVE";
				Cue.bHasExplicitScalePolicy = true;
				Cue.iSourceStartMs = Cue.bUsesStageClock ? Cue.iStageOffsetMs : pEffectTargetClip->iSourceStartMs;
				Cue.iStageDurationMs = target.stage->iDurationMs;
				string Status;

				if (!Cue.strBindingId.empty() &&
					ValidateValtanEffectInvocationClock(m_pAnimationTool, *target.stage, Cue, Status) &&
					m_pBalanceTool->Add_ValtanStageEffectCue(
						target.pattern->strPatternId,
						target.stage->strStageId,
						target.stage->strActionId,
						Cue,
						Status))
				{
					Select_Stage(*target.pattern, *target.stage, DETAIL_OWNER::EFFECT, Cue.strOccurrenceId);
					m_eDetailOwner = DETAIL_OWNER::EFFECT;
					m_strSelectedStableId = Cue.strOccurrenceId;
					m_strEffectEditIdentity.clear();
					m_bDetailsWindowVisible = true;
					Invalidate_TimelineCache();
					Refresh_PatternLocalPreviewAfterMutation(target.pattern, Status);
				}

				m_strStatus = Cue.strBindingId.empty()
								  ? "Effect append rejected: no free stable invocation ID is available."
								  : std::move(Status);
			}

			ImGui::EndDisabled();

			if (!bEffectAppendAdmitted)
			{
				if (nullptr == target.pattern || nullptr == target.stage)
				{
					ImGui::TextWrapped(
						"Select a Stage for this optional add, or use Append Effect to Pattern End above.");
				}
				else if (!target.canEditPattern || nullptr == m_pBalanceTool)
				{
					ImGui::TextWrapped(
						"Append needs the admitted editable Pattern draft; finish Save/publish or reload the current source revision.");
				}
				else if (m_bEffectAddUsesStageClock && m_iEffectV2AddStartMs >= target.stage->iDurationMs)
				{
					ImGui::TextWrapped(
						"Effect start must be inside the target Stage; extend its duration or choose an earlier start.");
				}
				else if (!m_bEffectAddUsesStageClock && "WAIT" == target.stage->strSequenceRole)
				{
					ImGui::TextWrapped("V1 Effects attach to Animation boxes; select a Stage with an Animation.");
				}
				else if (!m_bEffectAddUsesStageClock && nullptr == pEffectTargetClip)
				{
					ImGui::TextWrapped(
						"Append needs an Animation in this Stage. Add an Animation or use a Stage that already has one.");
				}
				else if (m_strEffectAddAssetId.empty())
				{
					ImGui::TextWrapped("Select a saved V1 Effect below.");
				}
			}
		}
		else
		{
			const uint32_t iStepMs = 1u;
			const uint32_t iFastStepMs = 100u;
			ImGui::BeginDisabled(nullptr == target.stage);

			if (ImGui::InputScalar(
					"Stage-local start (ms)##ResourceEffectV2",
					ImGuiDataType_U32,
					&m_iEffectV2AddStartMs,
					&iStepMs,
					&iFastStepMs,
					"%u") &&
				nullptr != target.stage)
			{
				m_iEffectV2AddStartMs =
					(std::min)(m_iEffectV2AddStartMs,
							   target.stage->iDurationMs > 0u ? target.stage->iDurationMs - 1u : 0u);
			}

			ImGui::EndDisabled();

			const bool_t bV2AppendAdmitted = nullptr != target.pattern && nullptr != target.stage &&
											 target.canEditStage && m_iEffectV2AddStartMs < target.stage->iDurationMs &&
											 !m_strEffectAddAssetId.empty();

			ImGui::BeginDisabled(!bV2AppendAdmitted);

			if (ImGui::Button("Append V2 Stage Binding") && bV2AppendAdmitted)
			{
				string Status;

				if (CEffectV2Catalog::Get().Stage_AppendBossValtanStageBinding(
						m_strEffectAddAssetId,
						EFFECT_RESOURCE_KIND::V2_GROUP == m_eEffectAddResourceKind,
						target.pattern->strPatternId,
						target.stage->strStageId,
						target.stage->strActionId,
						m_iEffectV2AddStartMs,
						Status))
				{
					m_iEffectV2CatalogRevision = CEffectV2Catalog::Get().Get_Revision();
					Refresh_EffectV2LocalPreviewAfterMutation(target.pattern, Status);
				}

				m_strEffectCatalogStatus = Status;
				m_strStatus = std::move(Status);
			}

			ImGui::EndDisabled();

			if (!bV2AppendAdmitted)
			{
				if (nullptr == target.pattern || nullptr == target.stage)
				{
					ImGui::TextWrapped(
						"Select a Stage for this optional add, or use Append Effect to Pattern End above.");
				}
				else if (!target.canEditStage)
				{
					ImGui::TextWrapped(
						"Append needs the admitted editable Pattern draft; finish Save/publish or reload the current source revision.");
				}
				else if (m_iEffectV2AddStartMs >= target.stage->iDurationMs)
				{
					ImGui::TextWrapped("The V2 start must be earlier than the selected Stage end.");
				}
				else if (m_strEffectAddAssetId.empty())
				{
					ImGui::TextWrapped("Select a saved V2 Group or Leaf below.");
				}
			}

			ImGui::TextDisabled(
				"V2 changes stay in this Composition draft. The Sequencer Save commits Pattern, Sound and V2 as one rollback-safe transaction.");
		}
	}

	ImGui::SeparatorText("Effect Resources");
	ImGui::TextWrapped(
		"Full Restore is grouped by source Pattern. Select an Effect, Preview it, then Append it to the Pattern end.");
	ImGui::TextDisabled("%zu matching Effects", m_EffectResourceRows.size());

	// Preview와 Append는 별도로 스크롤하는 library 위에 둔다.
	// 부모 창을 늘리지 않고 pane의 남은 높이를 사용한다.
	const float effectTreeHeight =
		(std::max)(1.f,
				   (std::min)(ImGui::GetTextLineHeightWithSpacing() * 32.f,
							  ImGui::GetContentRegionAvail().y - ImGui::GetStyle().ItemSpacing.y));

	if (ImGui::BeginChild(
			"##CompositionResourceEffectTree",
			ImVec2(0.f, effectTreeHeight),
			ImGuiChildFlags_Borders,
			ImGuiWindowFlags_AlwaysVerticalScrollbar))
	{
		Render_EffectResourceCategory(m_EffectResourceTree, false, !Query.empty());

		if (m_EffectResourceRows.empty())
		{
			ImGui::TextDisabled("No matching saved Effects.");
		}
	}

	ImGui::EndChild();

	return false;
}

// 사운드 탭이 열렸을 때만 검색 결과와 선택 클립을 갱신하고 서버 게시 전의 편집 요청을 만든다.
void CValtanActionWorkbench::Render_SoundResourceTab(const RESOURCE_EDIT_TARGET& target)
{
	if (m_strSoundAddEvent.empty() && !m_PatternSoundEvents.empty())
	{
		m_strSoundAddEvent = m_PatternSoundEvents.front();
	}

	ImGui::SetNextItemWidth(-1.f);

	if (ImGui::InputTextWithHint(
			"##CompositionResourceSoundSearch",
			"Search Sound event...",
			m_SoundSearch.data(),
			m_SoundSearch.size()))
	{
		m_bSoundFilterDirty = true;
	}

	const string SoundQuery = m_SoundSearch.data();

	if (m_bSoundFilterDirty || m_strSoundFilterQuery != SoundQuery)
	{
		m_FilteredSoundEventIndices.clear();
		m_SoundResourceTree = {};

		for (size_t i = 0u; i < m_PatternSoundEvents.size(); ++i)
		{
			if (!ContainsInsensitive(m_PatternSoundEvents[i], SoundQuery))
			{
				continue;
			}

			m_FilteredSoundEventIndices.push_back(i);
			vector<string> Segments = SplitResourcePath(m_PatternSoundEvents[i]);

			// 판단 1. Segments에 원소가 있어야 pop_back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
			if (!Segments.empty())
			{
				Segments.pop_back();
			}

			InsertResourceTree(m_SoundResourceTree, Segments, i, m_PatternSoundEvents[i].find('\n') == string::npos);
		}

		(void)FinalizeResourceTree(m_SoundResourceTree);
		m_strSoundFilterQuery = SoundQuery;
		m_bSoundFilterDirty = false;
	}

	const VALTAN_CLIP_OCCURRENCE_VIEW* pSoundTargetClip = nullptr;

	// 판단 2. target.stage의 참조를 얻은 경우에만 멤버 strStageId에 접근한다.
	if (nullptr != target.stage)
	{
		pSoundTargetClip = ResolveEffectAppendClip(
			*target.stage,
			m_strSoundAddClipOccurrenceId,
			m_strSelectedStableId,
			ResolveAppendCursorClipId(
				m_TimelineItems,
				target.pattern->strPatternId,
				target.stage->strStageId,
				m_iPlayheadMs));

		if (nullptr != pSoundTargetClip && m_strSoundAddClipOccurrenceId != pSoundTargetClip->strClipOccurrenceId)
		{
			m_strSoundAddClipOccurrenceId = pSoundTargetClip->strClipOccurrenceId;
			m_iSoundAddStartMs = pSoundTargetClip->iSourceStartMs;
			m_eSoundAddRepeatPolicy = VALTAN_PATTERN_SOUND_REPEAT_POLICY::ONCE;
		}
	}

	ImGui::SeparatorText("Selected Sound -> Append Target");
	ImGui::TextWrapped("%s", m_strSoundAddEvent.empty() ? "Select one Sound event below." : m_strSoundAddEvent.c_str());

	const char_t* const pSoundClipPreview =
		nullptr == pSoundTargetClip ? "Select Animation box" : pSoundTargetClip->strClipName.c_str();

	// 판단 3. ‘Attach to Animation Box’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::BeginCombo("Attach to Animation Box##ResourceSound", pSoundClipPreview))
	{
		// 판단 3-1. target.stage의 참조를 얻은 경우에만 멤버 ClipOccurrences에 접근한다.
		if (nullptr != target.stage)
		{
			for (const VALTAN_CLIP_OCCURRENCE_VIEW& Clip : target.stage->ClipOccurrences)
			{
				const bool_t bSelected = Clip.strClipOccurrenceId == m_strSoundAddClipOccurrenceId;
				const string Label = Clip.strClipName + " | " + Clip.strClipOccurrenceId;

				if (ImGui::Selectable(Label.c_str(), bSelected))
				{
					m_strSoundAddClipOccurrenceId = Clip.strClipOccurrenceId;
					m_iSoundAddStartMs = Clip.iSourceStartMs;
					m_eSoundAddRepeatPolicy = VALTAN_PATTERN_SOUND_REPEAT_POLICY::ONCE;
				}
			}
		}

		ImGui::EndCombo();
	}

	/* 여기서는 보이는 행의 버튼을 그리며 native 모델 구간 검증은 Add 명령을 누를 때 수행한다.
	   그 검증은 모든 animation을 순회할 수 있으므로 매 ImGui 프레임의 버튼 활성 검사에서 반복하지 않는다. */
	const bool_t bSoundTargetReady =
		nullptr != target.stage && nullptr != pSoundTargetClip && nullptr != m_pAnimationTool;

	ImGui::BeginDisabled(!bSoundTargetReady);

	const uint32_t iStepMs = 1u;
	const uint32_t iFastStepMs = 100u;

	if (ImGui::InputScalar(
			"Source start (ms)##ResourceSound",
			ImGuiDataType_U32,
			&m_iSoundAddStartMs,
			&iStepMs,
			&iFastStepMs,
			"%u"))
	{
		m_iSoundAddStartMs = (std::min)(m_iSoundAddStartMs, uint32_t{600000u});
	}

	ImGui::EndDisabled();

	const bool_t bSoundAppendAdmitted = nullptr != target.pattern && nullptr != target.stage &&
										nullptr != pSoundTargetClip && nullptr != m_pAnimationTool &&
										target.canEditStage && bSoundTargetReady && !m_strSoundAddEvent.empty();

	ImGui::BeginDisabled(!bSoundAppendAdmitted);

	if (ImGui::Button("Append Selected Sound to Stage") && bSoundAppendAdmitted)
	{
		VALTAN_PATTERN_SOUND_CUE_ROW_ID Created;
		string Status;

		if (m_pAnimationTool->Add_ValtanCompositionPatternSound(
				*target.pattern,
				*target.stage,
				pSoundTargetClip->strClipOccurrenceId,
				m_strSoundAddEvent,
				m_iSoundAddStartMs,
				m_eSoundAddRepeatPolicy,
				Created,
				Status))
		{
			m_eDetailOwner = DETAIL_OWNER::SOUND;
			m_strSelectedStableId = Created.strOccurrenceId;
			m_bDetailsWindowVisible = true;
			Invalidate_TimelineCache();
		}

		m_strSoundStatus = Status;
		m_strStatus = std::move(Status);
	}

	ImGui::EndDisabled();
	ImGui::SeparatorText("Sound Event Tree");
	RenderResourceTree(
		m_SoundResourceTree,
		// 람다 사유: (2) 호출자가 선택한 명령 또는 현재 표시 행을 한 번 전달한다.
		[this](const size_t i)
		{
			Render_SoundResourceRow(i);
		});
}

void CValtanActionWorkbench::Mark_EffectResourceLeafLayout(COMPOSITION_RESOURCE_TREE_NODE& node)
{
	node.bSingleLineLeaves = std::all_of(
		node.LeafIndices.begin(),
		node.LeafIndices.end(),
		// 람다 사유: (1) 현재 읽기 사본에서 해당 행의 식별자 또는 표시 조건을 검사한다.
		[this](size_t index)
		{
			return m_EffectResourceRows[index].label.find('\n') == string::npos;
		});

	for (auto& child : node.Children)
	{
		Mark_EffectResourceLeafLayout(child);
	}
}

void CValtanActionWorkbench::Render_EffectResourceCategory(
	const COMPOSITION_RESOURCE_TREE_NODE& node, bool restoreBranch, bool searching)
{
	// 판단 1. 검색 중에는 일치하는 하위 리소스가 보이도록 분류를 펼친다. 검색하지 않는 화면에서는 기존 펼침 상태가 매
	// 프레임 강제되지 않게 한다.
	for (const auto& child : node.Children)
	{
		const bool restore = restoreBranch || child.strSegment == "Full Restore";
		ImGui::PushID(child.strStablePath.c_str());

		if (searching)
		{
			ImGui::SetNextItemOpen(true, ImGuiCond_Always);
		}
		else if (restore)
		{
			ImGui::SetNextItemOpen(true, ImGuiCond_FirstUseEver);
		}

		if (ImGui::TreeNodeEx(
				"##EffectResourceCategory",
				ImGuiTreeNodeFlags_SpanAvailWidth,
				"%s (%zu)",
				child.strSegment.c_str(),
				child.iRecursiveLeafCount))
		{
			Render_EffectResourceCategory(child, restore, searching);
			ImGui::TreePop();
		}

		ImGui::PopID();
	}

	// 람다 사유: (2) 트리의 가시 행만 동기 순회하며 index는 그 호출 중에만 유효하다.
	RenderResourceTreeLeaves(
		node,
		[this](size_t index)
		{
			Render_EffectResourceRow(index);
		});
}

void CValtanActionWorkbench::Render_EffectResourceRow(size_t index)
{
	const auto& resource = m_EffectResourceRows[index];
	const auto& metadata = m_EffectResourceLabels.at(resource.assetId);
	const string& name = resource.displayName;
	const string& label = resource.label;
	const bool selected = m_eEffectAddResourceKind == resource.kind && m_strEffectAddAssetId == resource.assetId;

	if (ImGui::Selectable(label.c_str(), selected))
	{
		m_eEffectAddResourceKind = resource.kind;
		m_strEffectAddAssetId = resource.assetId;
	}

	// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		string path;

		for (const auto& category : metadata.categories)
		{
			path += (path.empty() ? "" : " / ") + category;
		}

		ImGui::SetTooltip(
			"%s\n%s\n%s\n%s",
			name.c_str(),
			resource.assetId.c_str(),
			path.c_str(),
			metadata.status.c_str());
	}

	// 람다 사유: (2) 실제 드래그가 시작될 때 현재 행의 식별자로 리소스 사본을 만든다.
	Offer_CompositionResourceDrag(
		name.c_str(),
		[&resource]()
		{
			return CaptureEffectResource(
				resource.assetId,
				resource.kind == EFFECT_RESOURCE_KIND::V1_PATTERN ? "V1_EFFECT"
				: resource.kind == EFFECT_RESOURCE_KIND::V2_GROUP ? "GROUP"
																  : "LEAF");
		});
}

void CValtanActionWorkbench::Render_SoundResourceRow(size_t i)
{
	const string& Event = m_PatternSoundEvents[i];
	const bool_t bSelected = Event == m_strSoundAddEvent;

	if (ImGui::Selectable(Event.c_str(), bSelected))
	{
		m_strSoundAddEvent = Event;
		m_eDetailOwner = DETAIL_OWNER::SOUND;
		m_bDetailsWindowVisible = true;
	}
}

// 호출 위치 · CValtanActionWorkbench::Render_SupplementalResources
// 지정 레인을 편집할 수 있도록 워크벤치의 선택과 편집 요청을 설정한다.
void CValtanActionWorkbench::Request_LaneAuthoring(
	const TIMELINE_LANE eLane, const VALTAN_PATTERN_VIEW& Pattern, const VALTAN_STAGE_VIEW& Stage)
{

	switch (eLane)
	{
	case TIMELINE_LANE::STAGE:
		m_bDetailsWindowVisible = true;
		Select_Stage(Pattern, Stage, DETAIL_OWNER::GAMEPLAY_STAGE, Stage.strStageId + "/topology");
		m_strStatus =
			Pattern.bManualServerTest
				? "Stage authoring opened. Insert ACTIVE/WINDUP/GROGGY or an explicit WAIT gap after the selected Stage."
				: "This canonical Pattern exposes Stage timing as read-only; Create New Pattern produces a manual authoring topology.";
		break;
	case TIMELINE_LANE::ANIMATION:
		Open_LaneResources(Pattern, Stage, RESOURCE_DOMAIN::ANIMATION);
		Select_Stage(
			Pattern,
			Stage,
			DETAIL_OWNER::ANIMATION,
			Stage.ClipOccurrences.empty() ? Stage.strStageId : Stage.ClipOccurrences.front().strClipOccurrenceId);
		m_strStatus =
			"Animation catalog opened. Select a semantic Sequence, then replace, append, or duplicate the selected Stage slots.";
		break;
	case TIMELINE_LANE::EFFECT:
		Open_LaneResources(Pattern, Stage, RESOURCE_DOMAIN::EFFECT);
		Select_Stage(Pattern, Stage, DETAIL_OWNER::EFFECT, Stage.strStageId);
		m_strEffectAddClipOccurrenceId = m_strResourceTargetClipOccurrenceId;
		m_strStatus = "Effect catalog and typed invocation Details opened for the selected Stage.";
		break;
	case TIMELINE_LANE::SOUND:
		Open_LaneResources(Pattern, Stage, RESOURCE_DOMAIN::SOUND);
		Select_Stage(Pattern, Stage, DETAIL_OWNER::SOUND, Stage.strStageId);
		m_strSoundAddClipOccurrenceId = m_strResourceTargetClipOccurrenceId;
		if (const auto TargetClip = std::find_if(
				Stage.ClipOccurrences.begin(),
				Stage.ClipOccurrences.end(),
				[this](const VALTAN_CLIP_OCCURRENCE_VIEW& Clip)
				{
					return Clip.strClipOccurrenceId == m_strSoundAddClipOccurrenceId;
				});
			TargetClip != Stage.ClipOccurrences.end())
		{
			m_iSoundAddStartMs = TargetClip->iSourceStartMs;
		}
		m_strStatus = "Sound event catalog and typed Pattern Sound row editor opened for the selected Stage.";
		break;
	case TIMELINE_LANE::LOGIC:
		Open_LaneResources(Pattern, Stage, RESOURCE_DOMAIN::LOGIC);
		break;
	case TIMELINE_LANE::SUMMON:
		Open_LaneResources(Pattern, Stage, RESOURCE_DOMAIN::SUMMON);
		break;
	case TIMELINE_LANE::SCENE_PROFILE:
		Open_LaneResources(Pattern, Stage, RESOURCE_DOMAIN::SCENE_PROFILE);
		break;
	case TIMELINE_LANE::LIGHT:
		Open_LaneResources(Pattern, Stage, RESOURCE_DOMAIN::LIGHT);
		break;
	case TIMELINE_LANE::COLLIDER:
		m_bDetailsWindowVisible = true;
		Select_Stage(Pattern, Stage, DETAIL_OWNER::GAMEPLAY_STAGE, Stage.strStageId + "/collider");
		// 판단 1. m_pBalanceTool의 멤버 Get_ValtanStageDraft에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == m_pBalanceTool)
		{
			m_strStatus =
				"Server Collider Details opened read-only because the typed Pattern draft owner is unavailable.";
			break;
		}
		{
			CBalanceTool::PATTERN_STAGE_EDIT Draft;
			string Status;

			if (!m_pBalanceTool->Get_ValtanStageDraft(Pattern.strPatternId, Stage.strStageId, Draft, Status))
			{
				m_strStatus = std::move(Status);
				break;
			}

			if ("NONE" != Draft.hitShape)
			{
				m_strStatus =
					"Server Collider geometry and timing Details opened; visual Effect geometry is never copied into hit authority.";
				break;
			}

			const vector<string> DamageProfiles = m_pBalanceTool->Get_ValtanDamageProfileIds();

			if (!InitializeDefaultValtanColliderBoxDraft(Draft, DamageProfiles, m_iDamageProfileSelection, Status) ||
				!SetValtanStageDraftWithSoundDependencyAdmission(
					m_pAnimationTool,
					m_pBalanceTool,
					m_bPatternShakesReady ? &m_PatternShakes : nullptr,
					Pattern,
					Stage,
					Draft,
					Status))
			{
				m_strStatus = std::move(Status);
				break;
			}

			Refresh_PatternLocalPreviewAfterMutation(&Pattern, Status);
			m_strStatus = std::move(Status);
			Invalidate_TimelineCache();
		}
		break;
	case TIMELINE_LANE::WORLD:
		Open_LaneResources(Pattern, Stage, RESOURCE_DOMAIN::WORLD);
		break;
	case TIMELINE_LANE::CAMERA:
		Open_LaneResources(Pattern, Stage, RESOURCE_DOMAIN::CAMERA);
		// 판단 2. Stage.CameraInvocations에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
		if (!Stage.CameraInvocations.empty())
		{
			Select_Stage(Pattern, Stage, DETAIL_OWNER::CAMERA, Stage.CameraInvocations.front().strCameraInvocationId);
		}
		else
		{
			m_CameraPanel.openRequested = true;
			m_strStatus = "No exact Camera invocation is admitted on this Stage; opening the Camera owner tool.";
		}
		break;
	default:
		break;
	}
}

void CValtanActionWorkbench::Open_LaneResources(
	const VALTAN_PATTERN_VIEW& Pattern, const VALTAN_STAGE_VIEW& Stage, RESOURCE_DOMAIN eDomain)
{
	m_RequestedResourceTrack = eDomain;
	m_bResourcesWindowVisible = true;
	m_bResourcesWindowExpandRequested = true;
	m_bResourcesWindowFocusRequested = true;
	m_strResourceTargetPatternId = Pattern.strPatternId;
	m_strResourceTargetStageId = Stage.strStageId;

	const auto* selectedClip = ResolveEffectAppendClip(
		Stage,
		{},
		m_strSelectedStableId,
		ResolveAppendCursorClipId(m_TimelineItems, Pattern.strPatternId, Stage.strStageId, m_iPlayheadMs));

	m_strResourceTargetClipOccurrenceId = selectedClip ? selectedClip->strClipOccurrenceId : string{};

	// 판단 1. 어느 트랙에서 리소스 창을 열었는지에 따라 이펙트와 음향의 선택 기준이 다르다. 음향은 현재 클립 발생을
	// 찾아 원본 시각에 맞는 대상을 연다.
	if (RESOURCE_DOMAIN::EFFECT == eDomain)
	{
		m_strEffectAddClipOccurrenceId = m_strResourceTargetClipOccurrenceId;
	}

	if (RESOURCE_DOMAIN::SOUND == eDomain)
	{
		m_strSoundAddClipOccurrenceId = m_strResourceTargetClipOccurrenceId;

		const auto SoundClip = std::find_if(
			Stage.ClipOccurrences.begin(),
			Stage.ClipOccurrences.end(),
			// 람다 사유: (1) 현재 읽기 사본에서 해당 행의 식별자 또는 표시 조건을 검사한다.
			[this](const VALTAN_CLIP_OCCURRENCE_VIEW& Clip)
			{
				return Clip.strClipOccurrenceId == m_strResourceTargetClipOccurrenceId;
			});

		m_iSoundAddStartMs = Stage.ClipOccurrences.end() == SoundClip ? 0u : SoundClip->iSourceStartMs;
		m_eSoundAddRepeatPolicy = VALTAN_PATTERN_SOUND_REPEAT_POLICY::ONCE;
	}
}
NS_END

// CValtanActionWorkbench::EDIT_HISTORY_STATE의 values에서 shared_ptr로 수명을 공유한다.
struct Client::CValtanActionWorkbench::EDIT_HISTORY_VALUES final
{
	shared_ptr<const CBalanceTool::VALTAN_EDIT_SNAPSHOT> balance;
	optional<VALTAN_PATTERN_SOUND_CUE_DOCUMENT> sounds;
	shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> effects;
	VALTAN_PATTERN_SHAKE_CUE_DOCUMENT shakes;
	VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT objectSounds;
};

// CValtanActionWorkbench::Restore_EditHistory가 state로 빌려 읽는 값이다. 호출 중 원본 소유자는 바뀌지 않는다.
struct Client::CValtanActionWorkbench::EDIT_HISTORY_STATE final
{
	shared_ptr<const EDIT_HISTORY_VALUES> values;
	vector<TIMELINE_SELECTION> selection;
	string pattern, stage, stable;
	DETAIL_OWNER owner = DETAIL_OWNER::PATTERN;
	uint32_t cursor = 0u;
};

NS_BEGIN(Client)
// 공용 Composition shell이 pane를 그리기 전에 부른다. 로드·저장 완료와 owner revision을 확인한 뒤 표시할 Pattern 하나를 정한다.
// BalanceTool의 mutable draft를 그대로 여러 창에 넘기지 않고 generation이 붙은 값 복사본을 선택한다.
// 같은 프레임의 뒤쪽 편집으로 draft가 바뀌어도 먼저 얻은 view의 generation을 바꿔 적지 않는다.
void CValtanActionWorkbench::Begin_WorkbenchFrame()
{
	if (m_bWorkbenchFrameActive)
	{
		return;
	}

	m_bCompositionResourcesFocused = false;

	if (const auto previewBoss = CAnimationTargetService::Resolve_Boss();
		previewBoss && CAnimationTargetService::Resolve_AssetName() == "Valtan")
	{
		m_BoneEditor.Select("Valtan", previewBoss->Get_BodyModel());

		if (m_bPreviewOwnerActive)
		{
			m_BoneEditor.Update(ImGui::GetIO().DeltaTime);
		}
		else
		{
			m_BoneEditor.Stop();
		}
	}
	else
	{
		m_BoneEditor.Stop();
	}

	if (!m_bWorkbenchBossLoadAttempted && nullptr != m_pValtanBossTool)
	{
		m_bWorkbenchBossLoadAttempted = true;
		string status;
		(void)m_pValtanBossTool->Reload_CanonicalGraph(status);
	}

	Update_SaveState();
	m_bApplyResetLayoutThisFrame = m_bResetLayoutRequested;
	m_bResetLayoutRequested = false;

	if (!m_bLoadAttempted)
	{
		(void)Reload_Canonical();
	}

	if (m_bCanonicalReloadRetryPending && ImGui::GetTime() >= m_dNextCanonicalReloadRetrySeconds)
	{
		(void)Reload_Canonical();
	}

	Select_NewlyCreatedPattern();
	Normalize_Selection();

	const VALTAN_PATTERN_VIEW* const pSavedPattern = Find_SelectedPattern();
	const bool_t bEffectivePatternReady = Update_EffectivePatternCache(pSavedPattern);
	const VALTAN_PATTERN_VIEW* const pPattern = bEffectivePatternReady ? &m_EffectivePatternCache : pSavedPattern;

	/* 이 generation은 위에서 선택한 불변 pPattern에 대응한다.
	   같은 프레임의 다음 Sequencer widget이 live Balance draft를 바꾸더라도
	   이전 Boss Pattern 투영을 새 generation의 결과로 표시하면 안 된다. */
	const uint64_t iPatternViewDraftGeneration = bEffectivePatternReady ? m_iEffectivePatternCacheDraftGeneration : 0u;

	// 판단 1. pPattern의 참조를 얻은 경우에만 멤버 Stages에 접근한다.
	if (nullptr != pPattern)
	{
		if (pPattern->Stages.empty())
		{
			m_strSelectedStageId.clear();
		}
		else if (nullptr == Find_SelectedStage(pPattern))
		{
			m_strSelectedStageId = pPattern->Stages.front().strStageId;

			if (DETAIL_OWNER::PATTERN != m_eDetailOwner)
			{
				m_eDetailOwner = DETAIL_OWNER::GAMEPLAY_STAGE;
				m_strSelectedStableId = m_strSelectedStageId;
			}
		}
	}

	Ensure_TimelineCache(pPattern);

	const VALTAN_STAGE_VIEW* const pStage = Find_SelectedStage(pPattern);

	/* local Arena Clone 재생 조작은 불변 값 복사본을 소비하며 canonical 파일이나 Server 상태를 바꾸지 않는다.
	   source 소유 도구 재로드로 STALE_PRESERVED가 되어도 마지막으로 승인된 Product 복사본의 local preview는 유지한다. */
	const bool_t bLocalPreviewAdmitted = nullptr != pPattern && Can_DisplayValtanView(m_eAdmission);
	const bool_t bMutationAdmitted =
		nullptr != pPattern && pPattern->bAuthoringMasterManaged && Can_MutateValtanView(m_eAdmission) &&
		bEffectivePatternReady &&
		(nullptr == m_pAnimationTool || !m_pAnimationTool->Is_ValtanCompositionPatternTransactionActive()) &&
		(nullptr == m_pBalanceTool || (!m_pBalanceTool->Is_ValtanSaveJobBlockingAuthoring() &&
									   !m_pBalanceTool->Is_ServerRuntimeSetPublishRunning()));
	string SoundDependencyStatus;

	m_bPatternSoundDependencyDirty = false;

	if (VALTAN_VIEW_ADMISSION::ADMITTED == m_eAdmission)
	{
		m_bPatternSoundDependencyDirty = Is_PatternSoundDraftDirty(SoundDependencyStatus);
	}

	if (!SoundDependencyStatus.empty())
	{
		m_strSoundStatus = SoundDependencyStatus;
	}

	const bool_t bPatternMutationAdmitted = bMutationAdmitted;

	Update_PendingLocalPreview(pPattern, bLocalPreviewAdmitted, iPatternViewDraftGeneration);
	m_pWorkbenchFramePattern = pPattern;
	m_pWorkbenchFrameStage = pStage;
	m_iWorkbenchFrameDraftGeneration = iPatternViewDraftGeneration;
	m_bWorkbenchFrameLocalPreviewAdmitted = bLocalPreviewAdmitted;
	m_bWorkbenchFrameMutationAdmitted = bMutationAdmitted;
	m_bWorkbenchFramePatternMutationAdmitted = bPatternMutationAdmitted;
	m_bHistoryWindowFocused = false;
	Begin_EditHistory();
	m_bWorkbenchFrameActive = true;
}

// 활성 워크벤치 프레임에서 지정 패널을 그리는 동안에만 공유 패널 렌더 플래그를 설정한다.
// Render_WorkbenchPane이 선택 상세를 처리한 뒤 다른 패널은 이 함수로 전달한다.
void CValtanActionWorkbench::Render_ContentPane(const COMPOSITION_WORKBENCH_PANE pane)
{
	if (!m_bWorkbenchFrameActive)
	{
		return;
	}

	m_bSharedPaneRendering = true;
	Render_TimelinePane(pane);
	m_bSharedPaneRendering = false;
}

// 마지막으로 확정한 편집 변경을 되돌려 이전 저작 상태를 복원한다.
bool CValtanActionWorkbench::Undo_Edit(string& status)
{
	Finish_EditHistory(true);

	const bool changed = m_EditHistory.Undo(
		[&](const auto& state)
		{
			return Restore_EditHistory(*state, status);
		});

	m_strStatus = status;

	return changed;
}

// 되돌린 편집을 다시 적용해 다음 이력 상태를 복원한다.
bool CValtanActionWorkbench::Redo_Edit(string& status)
{
	Finish_EditHistory(true);

	const bool changed = m_EditHistory.Redo(
		[&](const auto& state)
		{
			return Restore_EditHistory(*state, status);
		});

	m_strStatus = status;

	return changed;
}

COMPOSITION_WORKBENCH_VIEW_REQUEST
CValtanActionWorkbench::Consume_WorkbenchViewRequest()
{
	// 판단 1. 대기 중인 워크벤치 화면 전환 요청을 한 번 꺼내 호출자에게 전달한다.
	COMPOSITION_WORKBENCH_VIEW_REQUEST request;
	request.showResources = m_bResourcesWindowFocusRequested || m_bResourcesWindowExpandRequested;
	request.focusResources = m_bResourcesWindowFocusRequested;
	request.expandResources = m_bResourcesWindowExpandRequested;
	m_bResourcesWindowFocusRequested = false;
	m_bResourcesWindowExpandRequested = false;

	if (m_iRequestedPatternTab >= 0 && m_iRequestedPatternTab != m_iWorkbenchReportedPatternTab)
	{
		request.showActions = true;
		request.focusActions = true;
	}

	m_iWorkbenchReportedPatternTab = m_iRequestedPatternTab;

	if (m_TimelinePanel.maximized != m_bWorkbenchReportedTimelineMaximized)
	{
		request.maximizeSequencer = m_TimelinePanel.maximized;
		request.restoreSequencer = !m_TimelinePanel.maximized;
		m_bWorkbenchReportedTimelineMaximized = m_TimelinePanel.maximized;
	}

	request.resetLayout = m_bResetLayoutRequested || m_bApplyResetLayoutThisFrame;
	m_bResetLayoutRequested = false;
	m_bApplyResetLayoutThisFrame = false;

	return request;
}

bool CValtanActionWorkbench::Execute_CompositionEdit(COMPOSITION_EDIT_COMMAND command, string& status)
{
	if (m_bCompositionResourcesFocused && command != COMPOSITION_EDIT_COMMAND::PASTE)
	{
		status = m_strStatus =
			"Use Copy Resource or drag the resource row; timeline Copy and Duplicate require a selected timeline box.";
		return false;
	}

	const bool result = Dispatch_CompositionEdit(
		command,
		[&](string& message)
		{
			return Capture_CompositionSelection(message);
		},
		[&](const auto& value, string& message)
		{
			return Insert_CompositionTransfer(value, message);
		},
		// 람다 사유: (2) 호출자가 선택한 명령 또는 현재 표시 행을 한 번 전달한다.
		[&](string& message)
		{
			return Duplicate_SelectedComposition(message);
		},
		status);

	m_strStatus = status;

	return result;
}

// 전송된 조합 항목을 대상 단계·트랙에 배치할 후보로 삽입한다.
bool CValtanActionWorkbench::Insert_CompositionTransfer(const COMPOSITION_TRANSFER& transfer, string& status)
{
	// 판단 1. 외형이 비슷한 타임라인 박스라도 애니메이션·이펙트 등 전송 자료의 실제 형식에 맞는 편집 명령으로 붙여
	// 넣어야 소유 문서와 시간 기준을 유지한다.
	if (const auto animation = std::dynamic_pointer_cast<const COMPOSITION_ANIMATION_TRANSFER>(transfer))
	{
		return Append_CompositionAnimationResource(animation->resource, false, status);
	}

	if (m_bWorkbenchFrameActive)
	{
		if (m_PendingCompositionPaste)
		{
			status = "A paste is already queued.";
			return false;
		}

		m_PendingCompositionPaste =
			PENDING_COMPOSITION_PASTE{transfer, m_strSelectedPatternId, m_strSelectedStageId, m_iPlayheadMs, false};
		status = "Paste queued until the current panes finish.";
		return true;
	}

	const bool result =
		Apply_CompositionTransfer(transfer, m_strSelectedPatternId, m_strSelectedStageId, m_iPlayheadMs, false, status);

	m_strStatus = status;

	return result;
}

bool_t CValtanActionWorkbench::Consume_EffectGraphRefreshRequest(string& strOutExpectedSourceRevision)
{
	if (!m_bEffectGraphRefreshRequested)
	{
		return false;
	}

	strOutExpectedSourceRevision = m_strEffectGraphRefreshRevision;
	m_bEffectGraphRefreshRequested = false;
	m_strEffectGraphRefreshRevision.clear();

	return true;
}

void CValtanActionWorkbench::Set_CinematicPreviewStatus(const string& status)
{
	m_strCinematicPreviewStatus = status;
}

void CValtanActionWorkbench::Set_PreviewOwnerActive(bool_t bActive)
{
	m_bPreviewOwnerActive = bActive;
}

void CValtanActionWorkbench::Render_DocumentToolbar()
{
	(void)Render_Toolbar(m_pWorkbenchFramePattern, m_bWorkbenchFramePatternMutationAdmitted);
}

// 가상 호출 경로 · ICompositionTimelineSession::Render_PatternInventory(CompositionWorkbenchSession.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
void CValtanActionWorkbench::Render_PatternInventory(const bool bossPattern)
{
	if (bossPattern)
	{
		Render_BossPatternPane(
			m_pWorkbenchFramePattern,
			m_iWorkbenchFrameDraftGeneration,
			m_bWorkbenchFrameMutationAdmitted,
			m_bWorkbenchFramePatternMutationAdmitted);
		return;
	}

	Render_PendingPatternSelectionModal();

	// 발탄 아레나의 월드 오브젝트 목록은 Boss·발탄 카테고리 안의 목록 전환으로 연다.
	// 셸의 Object 카테고리는 항상 월드 오브젝트 도구 하나에 대응한다.
	// 판단 1. ‘Patterns’에 선택 입력이 들어온 프레임에만 m_bObjectWorkspace에 false 값을 저장한다.
	if (ImGui::RadioButton("Patterns##ValtanActionsList", !m_bObjectWorkspace))
	{
		m_bObjectWorkspace = false;
	}

	ImGui::SameLine();

	if (ImGui::RadioButton("Arena World Objects##ValtanActionsList", m_bObjectWorkspace))
	{
		m_bObjectWorkspace = true;
	}

	if (m_bObjectWorkspace)
	{
		Render_WorldObjectResources();
	}
	else
	{
		Render_PatternsPane(m_pWorkbenchFramePattern, m_pWorkbenchFrameStage, m_bWorkbenchFramePatternMutationAdmitted);
	}
}

// 선택 문서에 붙일 수 있는 조합 자원 목록을 워크벤치에 표시한다.
void CValtanActionWorkbench::Render_CompositionResources()
{
	Render_ResourcesPane(
		m_pWorkbenchFramePattern,
		m_bWorkbenchFrameMutationAdmitted,
		m_bWorkbenchFramePatternMutationAdmitted);
}

// 발탄 패턴·단계의 시간과 트랙 배치를 문서 타임라인에 표시한다.
void CValtanActionWorkbench::Render_DocumentTimeline()
{
	Render_Timeline(
		m_pWorkbenchFramePattern,
		m_bWorkbenchFrameLocalPreviewAdmitted,
		m_bWorkbenchFrameMutationAdmitted,
		m_bWorkbenchFramePatternMutationAdmitted);
}

// 현재 선택된 박스의 소유 종류에 맞는 상세 편집 화면을 그린다.
void CValtanActionWorkbench::Render_SelectedBoxDetail(BOX_DETAIL_HOST)
{
	if (!m_bWorkbenchFrameActive)
	{
		return;
	}

	Render_Details(
		m_pWorkbenchFramePattern,
		m_pWorkbenchFrameStage,
		m_bWorkbenchFrameMutationAdmitted,
		m_bWorkbenchFramePatternMutationAdmitted);
}

// 선택 패턴 미리보기의 재생·일시정지·시각 이동 명령을 제공한다.
void CValtanActionWorkbench::Render_PreviewTransport()
{
	Render_Preview(
		m_pWorkbenchFramePattern,
		m_bWorkbenchFrameLocalPreviewAdmitted,
		m_bWorkbenchFramePatternMutationAdmitted);
}

// 현재 선택한 조합 항목들을 복사·이동 작업에 사용할 값으로 보관한다.
Client::COMPOSITION_TRANSFER CValtanActionWorkbench::Capture_CompositionSelection(string& status)
{
	// 판단 1. m_pBalanceTool의 멤버 Get_ValtanPatternDraft에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_pBalanceTool || !Can_MutateValtanView(m_eAdmission))
	{
		status = "Copy requires an admitted Valtan authoring session.";
		return {};
	}

	VALTAN_PATTERN_VIEW pattern;

	if (!m_pBalanceTool->Get_ValtanPatternDraft(m_strSelectedPatternId, pattern, status))
	{
		return {};
	}

	set<string> copiedStageIds;

	for (const auto& selected : m_TimelineSelection)
	{
		if (selected.strPatternId == pattern.strPatternId && selected.eOwner == DETAIL_OWNER::GAMEPLAY_STAGE &&
			selected.strStableId == selected.strStageId)
		{
			copiedStageIds.insert(selected.strStageId);
		}
	}

	if (m_TimelineSelection.empty() && m_eDetailOwner == DETAIL_OWNER::GAMEPLAY_STAGE &&
		m_strSelectedStableId == m_strSelectedStageId)
	{
		copiedStageIds.insert(m_strSelectedStageId);
	}

	if (!copiedStageIds.empty())
	{
		Ensure_TimelineCache(&pattern);
		bool_t dirty = false;
		const auto* sounds =
			m_pAnimationTool ? m_pAnimationTool->Get_ValtanCompositionPatternSoundDraft(dirty, status) : nullptr;
		const auto effects = CEffectV2Catalog::Get().Get_Snapshot();

		if (!sounds || !effects || !effects->Can_MutateBossValtanBindings() || !m_bPatternShakesReady)
		{
			status = "Stage Copy requires the admitted Sound, Effect and Camera Shake resource views.";
			return {};
		}

		auto batch = std::make_shared<VALTAN_STAGE_BATCH>();
		batch->firstStageMs = (numeric_limits<uint32_t>::max)();

		// 판단 2. item.shakes에 넣을 값은 pattern.Stages의 각 항목에서 가져온다.
		for (const auto& source : pattern.Stages)
		{
			if (!copiedStageIds.contains(source.strStageId))
			{
				continue;
			}

			const auto box = std::find_if(
				m_TimelineItems.begin(),
				m_TimelineItems.end(),
				[&](const auto& item)
				{
					return item.eLane == TIMELINE_LANE::STAGE && item.strStageId == source.strStageId;
				});

			// 판단 2-1. m_TimelineItems의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 {}를 반환한다.
			if (box == m_TimelineItems.end())
			{
				status = "A selected Stage is outside the current timeline.";
				return {};
			}

			// 판단 2-2. pattern.WorldEventTriggerRefs의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
			if ((pattern.ServerMotion && pattern.ServerMotion->strTravelStageId == source.strStageId) ||
				std::any_of(
					pattern.WorldEventTriggerRefs.begin(),
					pattern.WorldEventTriggerRefs.end(),
					[&](const auto& ref)
					{
						return ref.strStageId == source.strStageId;
					}) ||
				std::any_of(
					pattern.Reactions.begin(),
					pattern.Reactions.end(),
					[&](const auto& ref)
					{
						return ref.strStageId == source.strStageId;
					}))
			{
				status =
					"Stage " + source.strStageId +
					" is referenced by Pattern motion, World or reaction gameplay. Select its resource boxes for Copy instead.";
				return {};
			}

			VALTAN_STAGE_BATCH::ITEM item;
			item.stage = source;

			// 판단 2-3. item.shakes에 넣을 값은 m_PatternShakes.Cues의 각 항목에서 가져온다.
			for (const auto& cue : m_PatternShakes.Cues)
			{
				if (cue.strPatternId == pattern.strPatternId && cue.strStageId == source.strStageId)
				{
					if (cue.strActionId != source.strActionId)
					{
						status = "Stage Copy found a stale Camera Shake owner; clipboard preserved.";
						return {};
					}

					item.shakes.push_back(cue);
				}
			}

			for (const auto& cue : sounds->Cues)
			{
				if (cue.strPatternId == pattern.strPatternId && cue.strStageId == source.strStageId &&
					cue.strActionId == source.strActionId)
				{
					item.sounds.push_back(cue);
					item.sounds.back().ResolvedAssetIds.clear();
				}
			}

			for (const auto& cue : effects->Get_BossValtanBindings())
			{
				if (cue.strPatternId == pattern.strPatternId && cue.strStageId == source.strStageId &&
					cue.strActionId == source.strActionId)
				{
					item.effects.push_back(cue);
				}
			}

			batch->firstStageMs = (std::min)(batch->firstStageMs, box->iStartMs);
			batch->items.push_back(std::move(item));
		}

		if (batch->items.size() != copiedStageIds.size())
		{
			status = "A selected Stage identity is stale.";
			return {};
		}

		vector<TIMELINE_SELECTION> extras;
		batch->extrasFirstMs = (numeric_limits<uint32_t>::max)();

		for (const auto& selected : m_TimelineSelection)
		{
			if (copiedStageIds.contains(selected.strStageId))
			{
				continue;
			}

			const auto box = std::find_if(
				m_TimelineItems.begin(),
				m_TimelineItems.end(),
				[&](const auto& item)
				{
					return Timeline_SelectionKey(item) == selected;
				});

			// 판단 3. m_TimelineItems의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 {}를 반환한다.
			if (box == m_TimelineItems.end())
			{
				status = "A selected resource identity is stale.";
				return {};
			}

			batch->extrasFirstMs = (std::min)(batch->extrasFirstMs, box->iStartMs);
			extras.push_back(selected);
		}

		// 판단 4. extras에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
		if (!extras.empty())
		{
			const auto savedSelection = m_TimelineSelection;
			const auto savedStage = m_strSelectedStageId, savedStable = m_strSelectedStableId;
			const auto savedOwner = m_eDetailOwner;

			m_TimelineSelection = extras;
			m_strSelectedStageId = extras.back().strStageId;
			m_strSelectedStableId = extras.back().strStableId;
			m_eDetailOwner = extras.back().eOwner;
			batch->extras = Capture_CompositionSelection(status);
			m_TimelineSelection = savedSelection;
			m_strSelectedStageId = savedStage;
			m_strSelectedStableId = savedStable;
			m_eDetailOwner = savedOwner;

			if (!batch->extras)
			{
				return {};
			}
		}

		batch->label = std::to_string(batch->items.size()) + " Stage(s) with all owned resources";
		status = "Copied " + batch->label + (batch->extras ? " and additional selected boxes." : ".");
		return batch;
	}

	if (m_TimelineSelection.size() > 1u)
	{
		if (m_TimelineSelection.size() > 128u)
		{
			status = "Copy accepts at most 128 Animation, Effect, Sound and Collider boxes.";
			return {};
		}

		Ensure_TimelineCache(&pattern);

		auto batch = std::make_shared<VALTAN_PRESENTATION_BATCH>();
		uint32_t firstMs = (numeric_limits<uint32_t>::max)();
		const auto snapshot = CEffectV2Catalog::Get().Get_Snapshot();

		// 판단 5. m_TimelineSelection에서 key에 대응하는 항목을 찾기 위해 key를 하나씩 대조한다.
		for (const auto& key : m_TimelineSelection)
		{
			const auto item = std::find_if(
				m_TimelineItems.begin(),
				m_TimelineItems.end(),
				[&](const auto& row)
				{
					return row.eLane != TIMELINE_LANE::STAGE && Timeline_SelectionKey(row) == key;
				});
			const auto sourceStage = std::find_if(
				pattern.Stages.begin(),
				pattern.Stages.end(),
				[&](const auto& row)
				{
					return row.strStageId == key.strStageId;
				});

			// 판단 5-1. m_TimelineItems의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
			if (key.strPatternId != pattern.strPatternId || item == m_TimelineItems.end() ||
				(!item->bEditable && !item->bEffectV2Binding) || sourceStage == pattern.Stages.end() ||
				(key.eOwner != DETAIL_OWNER::ANIMATION && key.eOwner != DETAIL_OWNER::EFFECT &&
				 key.eOwner != DETAIL_OWNER::SOUND &&
				 !(key.eOwner == DETAIL_OWNER::GAMEPLAY_STAGE && key.strStableId == key.strStageId + "/collider")))
			{
				status =
					"Group Copy requires current editable Animation, Effect, Sound or Damage Collider boxes; the clipboard was preserved.";
				return {};
			}

			VALTAN_PRESENTATION_BATCH::ITEM entry;
			auto& value = entry.value;
			value.owner = key.eOwner;
			value.patternId = key.strPatternId;
			value.stageId = key.strStageId;
			value.stableId = key.strStableId;
			value.sourceRevision = m_strPinnedAuthoringSourceRevision;
			entry.offsetMs = item->iStartMs;

			if (key.eOwner == DETAIL_OWNER::ANIMATION)
			{
				CBalanceTool::PATTERN_STAGE_EDIT source;

				if (!m_pBalanceTool
						 ->Get_ValtanStageDraft(pattern.strPatternId, sourceStage->strStageId, source, status))
				{
					return {};
				}

				const auto slot = std::find_if(
					source.animationSlots.begin(),
					source.animationSlots.end(),
					[&](const auto& candidate)
					{
						return candidate.clipOccurrenceId == key.strStableId;
					});

				// 판단 5-2. slot->playRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
				if (slot == source.animationSlots.end() || !source.animationEditable || !slot->playMs ||
					slot->repeatUntilStageEnd || !std::isfinite(slot->playRate) || slot->playRate <= 0.0)
				{
					status = "Animation Copy requires finite editable slots; copy the whole Stage to retain a loop.";
					return {};
				}

				value.animation = *slot;
				value.animationSources = pattern.PresentationSources;
			}
			else if (key.eOwner == DETAIL_OWNER::GAMEPLAY_STAGE)
			{
				CBalanceTool::PATTERN_STAGE_EDIT collider;
				uint32_t first = 0u, last = 0u;

				if (!m_pBalanceTool
						 ->Get_ValtanStageDraft(pattern.strPatternId, sourceStage->strStageId, collider, status) ||
					!collider.attackContacts.empty() || collider.playerResponse != "DAMAGE" ||
					!ResolveValtanColliderScheduleEndpoints(collider, first, last, status))
				{
					status =
						"Copy requires an ordinary Damage collider; per-contact and Grab owners keep their typed editors. " +
						status;
					return {};
				}

				value.collider = std::move(collider);
			}
			else if (key.eOwner == DETAIL_OWNER::SOUND)
			{
				bool dirty = false;
				const auto* sounds = m_pAnimationTool
										 ? m_pAnimationTool->Get_ValtanCompositionPatternSoundDraft(dirty, status)
										 : nullptr;

				// 판단 5-3. sounds의 멤버 Cues에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
				if (!sounds)
				{
					return {};
				}

				for (const auto& cue : sounds->Cues)
				{
					if (cue.strPatternId == key.strPatternId && cue.strStageId == key.strStageId &&
						cue.strActionId == sourceStage->strActionId && cue.strOccurrenceId == key.strStableId)
					{
						value.sound = cue;
					}
				}

				if (!value.sound)
				{
					status = "A selected Sound occurrence no longer exists.";
					return {};
				}

				value.sound->ResolvedAssetIds.clear();
			}
			else if (item->bEffectV2Binding)
			{
				// 판단 5-4. snapshot의 멤버 Get_BossValtanBindings에 접근하기 전에 참조할 대상이 있는지 확인한다.
				if (!snapshot || !snapshot->Can_MutateBossValtanBindings())
				{
					status = "The V2 binding owner is not admitted for authoring.";
					return {};
				}

				if (snapshot)
				{
					for (const auto& cue : snapshot->Get_BossValtanBindings())
					{
						if (cue.strPatternId == key.strPatternId && cue.strStageId == key.strStageId &&
							BuildEffectV2BindingStableId(cue, cue.strClipOccurrenceId) == key.strStableId)
						{
							value.effectV2 = cue;
						}
					}
				}

				if (!value.effectV2)
				{
					status = "A selected V2 Effect binding no longer exists.";
					return {};
				}
			}
			else
			{
				for (const auto& cue : sourceStage->ProductCues)
				{
					if (cue.strOccurrenceId == key.strStableId)
					{
						value.effect = cue;
					}
				}

				if (!value.effect)
				{
					status = "Group Copy requires exact V1 Effect invocations.";
					return {};
				}

				const auto sourceClip = std::find_if(
					sourceStage->ClipOccurrences.begin(),
					sourceStage->ClipOccurrences.end(),
					[&](const auto& clip)
					{
						return clip.strClipOccurrenceId == value.effect->strClipOccurrenceId;
					});

				if (!value.effect->bUsesStageClock &&
					(sourceClip == sourceStage->ClipOccurrences.end() || !std::isfinite(sourceClip->fPlayRate) ||
					 sourceClip->fPlayRate <= 0.f))
				{
					status = "A copied linked Effect has no valid Animation clock.";
					return {};
				}

				const double rate = value.effect->bUsesStageClock ? 1.0 : double(sourceClip->fPlayRate);

				if (value.effect->bHasSourceEnd)
				{
					if (value.effect->iSourceEndMs <= value.effect->iSourceStartMs)
					{
						status = "A copied Effect has an invalid explicit end.";
						return {};
					}

					entry.effectDurationWallMs = (value.effect->iSourceEndMs - value.effect->iSourceStartMs) / rate;
				}
			}

			firstMs = (std::min)(firstMs, entry.offsetMs);
			batch->items.push_back(std::move(entry));
		}

		for (auto& entry : batch->items)
		{
			entry.offsetMs -= firstMs;
		}

		batch->label = std::to_string(batch->items.size()) + " Valtan Animation/Effect/Sound/Collider boxes";
		status = "Copied " + batch->label + " with relative timing and authored settings.";
		return batch;
	}

	const auto stage = std::find_if(
		pattern.Stages.begin(),
		pattern.Stages.end(),
		[&](const auto& row)
		{
			return row.strStageId == m_strSelectedStageId;
		});

	if (stage == pattern.Stages.end())
	{
		status = "Select an editable timeline occurrence.";
		return {};
	}

	auto copy = std::make_shared<VALTAN_EDIT_TRANSFER>();
	copy->owner = m_eDetailOwner;
	copy->patternId = pattern.strPatternId;
	copy->stageId = stage->strStageId;
	copy->sourceRevision = m_strPinnedAuthoringSourceRevision;
	copy->stableId = m_strSelectedStableId;
	copy->label = m_strSelectedStableId;

	const auto capture = [&](const auto& rows, auto& destination, auto id)
	{
		const auto found = std::find_if(
			rows.begin(),
			rows.end(),
			[&](const auto& row)
			{
				return id(row) == copy->stableId;
			});

		if (found == rows.end())
		{
			return false;
		}

		destination = *found;
		return true;
	};

	if (copy->owner == DETAIL_OWNER::ANIMATION)
	{
		CBalanceTool::PATTERN_STAGE_EDIT draft;

		if (!m_pBalanceTool->Get_ValtanStageDraft(pattern.strPatternId, stage->strStageId, draft, status))
		{
			return {};
		}

		if (!capture(
				draft.animationSlots,
				copy->animation,
				[](const auto& x)
				{
					return x.clipOccurrenceId;
				}) ||
			copy->animation->repeatUntilStageEnd || !copy->animation->playMs)
		{
			status = "Copy requires one finite Animation occurrence.";
			return {};
		}

		copy->animationSources = pattern.PresentationSources;
	}
	else if (copy->owner == DETAIL_OWNER::EFFECT)
	{
		if (!capture(
				stage->ProductCues,
				copy->effect,
				[](const auto& x)
				{
					return x.strOccurrenceId;
				}))
		{
			const auto snapshot = CEffectV2Catalog::Get().Get_Snapshot();

			if (snapshot)
			{
				for (const auto& binding : snapshot->Get_BossValtanBindings())
				{
					if (binding.strPatternId == pattern.strPatternId && binding.strStageId == stage->strStageId &&
						BuildEffectV2BindingStableId(binding, binding.strClipOccurrenceId) == copy->stableId)
					{
						copy->effectV2 = binding;
					}
				}
			}

			if (!copy->effectV2)
			{
				status = "Select one exact Effect occurrence.";
				return {};
			}
		}

		COMPOSITION_EFFECT_ITEM item;
		bool portable = false;

		if (copy->effect)
		{
			const auto& cue = *copy->effect;
			copy->startMs = cue.bUsesStageClock
								? cue.iStageOffsetMs
								: Resolve_ClipSourceToStageMs(*stage, cue.strClipOccurrenceId, cue.iSourceStartMs);
			portable = cue.strAnchorSlotId == "root" && cue.strRepeatPolicy == "once" &&
					   cue.eScalePolicy == VALTAN_PATTERN_EFFECT_SCALE_POLICY::OWNER_RELATIVE &&
					   cue.strV1EffectAssetId.empty() && ResolveEffectPlaybackOffsetMs(cue) == 0u;
			item.resourceId = cue.strEffectAssetId;
			item.followOwner = cue.eFollowPolicy == EFFECT_FOLLOW_POLICY::FOLLOW;
			item.position = {
				cue.LocalTransform.vPosition.x,
				cue.LocalTransform.vPosition.y,
				cue.LocalTransform.vPosition.z};
			item.rotationDegrees = {
				cue.LocalTransform.vRotationDegrees.x,
				cue.LocalTransform.vRotationDegrees.y,
				cue.LocalTransform.vRotationDegrees.z};
			item.scale = {cue.LocalTransform.vScale.x, cue.LocalTransform.vScale.y, cue.LocalTransform.vScale.z};

			if (cue.bHasSourceEnd)
			{
				item.durationMs =
					(cue.bUsesStageClock
						 ? cue.iSourceEndMs
						 : Resolve_ClipSourceToStageMs(*stage, cue.strClipOccurrenceId, cue.iSourceEndMs)) -
					copy->startMs;
			}
		}
		else
		{
			const auto& cue = *copy->effectV2;
			copy->startMs = cue.eClockBasis == EFFECT_V2_CLOCK_BASIS::STAGE
								? cue.iStartMs
								: Resolve_ClipSourceToStageMs(*stage, cue.strClipOccurrenceId, cue.iStartMs);
			portable = cue.strAnchorSlotId == "b_effectroot" && cue.eRepeatPolicy == EFFECT_V2_REPEAT_POLICY::ONCE &&
					   cue.eStopPolicy == EFFECT_V2_STOP_POLICY::NATURAL &&
					   cue.eRotationBasis != EFFECT_V2_ROTATION_BASIS::SLOT;
			item.resourceKind = cue.eResourceKind == EFFECT_V2_RESOURCE_KIND::GROUP ? "GROUP" : "LEAF";
			item.resourceId = cue.strResourceId;
			item.followOwner = cue.eFollowPolicy == EFFECT_V2_FOLLOW_POLICY::FOLLOW_SLOT;
			item.inheritOwnerRotation = cue.eRotationBasis == EFFECT_V2_ROTATION_BASIS::TARGET_YAW;
			item.position = {
				cue.LocalTransform.vTranslation.x,
				cue.LocalTransform.vTranslation.y,
				cue.LocalTransform.vTranslation.z};
			item.rotationDegrees = {
				cue.LocalTransform.vRotation.x,
				cue.LocalTransform.vRotation.y,
				cue.LocalTransform.vRotation.z};
			item.scale = {cue.LocalTransform.vScale.x, cue.LocalTransform.vScale.y, cue.LocalTransform.vScale.z};
		}

		if (portable)
		{
			auto result = std::make_shared<VALTAN_EFFECT_TRANSFER>();
			result->native = copy;
			result->items.push_back(item);
			result->label = copy->label;
			status = "Copied Effect values and its reusable resource reference.";
			return result;
		}
	}
	else if (copy->owner == DETAIL_OWNER::SOUND)
	{
		bool dirty = false;
		const auto* document =
			m_pAnimationTool ? m_pAnimationTool->Get_ValtanCompositionPatternSoundDraft(dirty, status) : nullptr;

		if (!document ||
			!capture(
				document->Cues,
				copy->sound,
				[](const auto& x)
				{
					return x.strOccurrenceId;
				}) ||
			copy->sound->strPatternId != pattern.strPatternId || copy->sound->strStageId != stage->strStageId)
		{
			status = "Select one exact Sound occurrence.";
			return {};
		}
	}
	else if (copy->owner == DETAIL_OWNER::SCENE_PROFILE)
	{
		if (!capture(
				stage->SceneProfileOccurrences,
				copy->scene,
				[](const auto& x)
				{
					return x.strOccurrenceId;
				}))
		{
			return {};
		}
	}
	else if (copy->owner == DETAIL_OWNER::LIGHT)
	{
		if (!capture(
				stage->LightOccurrences,
				copy->light,
				[](const auto& x)
				{
					return x.strOccurrenceId;
				}))
		{
			return {};
		}
	}
	else if (copy->owner == DETAIL_OWNER::CAMERA)
	{
		if (!capture(
				stage->CameraInvocations,
				copy->camera,
				[](const auto& x)
				{
					return x.strCameraInvocationId;
				}))
		{
			status = "Only explicit Stage Camera invocations can be copied.";
			return {};
		}
	}
	else if (copy->owner == DETAIL_OWNER::COMBAT_OBJECT)
	{
		if (!capture(
				stage->CombatObjectEffects,
				copy->summon,
				[](const auto& x)
				{
					return x.strCombatObjectArchetypeId;
				}))
		{
			return {};
		}
	}
	else if (copy->owner == DETAIL_OWNER::GAMEPLAY_STAGE)
	{
		if (copy->stableId == stage->strStageId + "/collider")
		{
			CBalanceTool::PATTERN_STAGE_EDIT collider;
			uint32_t first = 0u, last = 0u;

			if (!m_pBalanceTool->Get_ValtanStageDraft(pattern.strPatternId, stage->strStageId, collider, status) ||
				!collider.attackContacts.empty() || collider.playerResponse != "DAMAGE" ||
				!ResolveValtanColliderScheduleEndpoints(collider, first, last, status))
			{
				status =
					"Copy requires an ordinary Damage collider; per-contact and Grab owners keep their typed editors. " +
					status;
				return {};
			}

			copy->collider = std::move(collider);
			status = "Copied Collider geometry, damage, reaction and relative hit timing.";
			return copy;
		}

		const auto action = std::find_if(
			stage->Actions.begin(),
			stage->Actions.end(),
			[&](const auto& x)
			{
				return stage->strStageId + "/action/" + x.strKind + "/" + x.strTargetId + "/" + x.strTrigger ==
					   copy->stableId;
			});

		// 판단 6. stage->Actions의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (action != stage->Actions.end() && action->strKind == "TRIGGER_WORLD_EVENT_SET")
		{
			status = "World destruction events have one owner. Use Resources > World > Move to Stage.";
			return {};
		}

		if (action == stage->Actions.end() || action->strTargetId == "boss.flag.counterable")
		{
			status =
				"Stage topology, branch, Counter and motion owners require their typed editors; select a reusable Logic action.";
			return {};
		}

		copy->actions.push_back(*action);

		if (action->strKind.starts_with("SET_"))
		{
			for (const auto& other : stage->Actions)
			{
				if (other.strKind == action->strKind && other.strTargetId == action->strTargetId &&
					other.strTrigger != action->strTrigger)
				{
					copy->actions.push_back(other);
				}
			}
		}
	}
	else
	{
		status = "This timeline owner has no transferable occurrence.";
		return {};
	}

	status = "Copied the exact Valtan occurrence values.";

	return copy;
}

bool CValtanActionWorkbench::Duplicate_SelectedComposition(string& message)
{
	auto value = Capture_CompositionSelection(message);

	if (!value)
	{
		return false;
	}

	// 판단 1. 워크벤치 창들이 현재 문서를 읽는 동안 복제는 프레임 끝에 처리한다. 이미 붙여넣기가 예약돼 있으면 덮어쓰지
	// 않고 두 번째 입력을 거절한다.
	if (m_bWorkbenchFrameActive)
	{
		if (m_PendingCompositionPaste)
		{
			message = "A paste is already queued.";
			return false;
		}

		m_PendingCompositionPaste =
			PENDING_COMPOSITION_PASTE{value, m_strSelectedPatternId, m_strSelectedStageId, m_iPlayheadMs, true};
		return true;
	}

	return Apply_CompositionTransfer(value, m_strSelectedPatternId, m_strSelectedStageId, m_iPlayheadMs, true, message);
}

void CValtanActionWorkbench::Select_NewlyCreatedPattern()
{
	// 판단 1. 애니메이션 도구가 저장을 끝낸 패턴을 한 번 받아 다시 읽은 문서에서 선택한다.
	string createdPatternId;

	if (!m_pAnimationTool || !m_pAnimationTool->Consume_ValtanCompositionPatternCreated(createdPatternId))
	{
		return;
	}

	m_bPatternsWindowVisible = true;
	m_iRequestedPatternTab = 0;

	if (!Reload_Canonical())
	{
		return;
	}

	const VALTAN_PATTERN_VIEW* const created = Find_PatternById(createdPatternId);

	if (!created)
	{
		m_eAdmission = VALTAN_VIEW_ADMISSION::STALE_PRESERVED;
		m_strStatus = "The saved Pattern was not found after reload: " + createdPatternId + ".";
		return;
	}

	Select_Pattern(*created);
	m_PatternSearch.fill(0);
	m_bSequencerWindowVisible = true;
	m_bResourcesWindowFocusRequested = true;
	m_strStatus = "Created, saved, reloaded and selected Pattern: " + createdPatternId + ".";
}

// false면 호출자가 저장본을 표시한다. 소스가 바뀌면 기존 화면을 읽기 전용으로 남긴다.
bool_t CValtanActionWorkbench::Update_EffectivePatternCache(const VALTAN_PATTERN_VIEW* pSavedPattern)
{
	string AuthoringRevision;
	string CanonicalSourceRevision;
	string AuthoringStatus;
	bool_t bAuthoringDirty = false;
	const bool_t bCanonicalSourceJoined =
		nullptr != m_pBalanceTool &&
		m_pBalanceTool->Get_ValtanCanonicalSourceRevision(CanonicalSourceRevision, AuthoringStatus) &&
		CanonicalSourceRevision == m_strPinnedCanonicalSourceRevision;
	const bool_t bAuthoringJoined =
		bCanonicalSourceJoined &&
		m_pBalanceTool->Get_ValtanAuthoringState(AuthoringRevision, bAuthoringDirty, AuthoringStatus) &&
		AuthoringRevision == m_strPinnedAuthoringSourceRevision;

	if (VALTAN_VIEW_ADMISSION::ADMITTED == m_eAdmission && !bCanonicalSourceJoined)
	{
		m_eAdmission = VALTAN_VIEW_ADMISSION::STALE_PRESERVED;
		m_bConfirmDiscardPatternSoundDraft = false;
		m_strStatus =
			"The Balance draft moved away from the Workbench canonical source pin; the previous composition is now read-only until Reload Canonical succeeds. " +
			AuthoringStatus;
	}

	m_bAuthoringDraftDirty = VALTAN_VIEW_ADMISSION::ADMITTED == m_eAdmission && bAuthoringJoined && bAuthoringDirty;
	bool_t bEffectivePatternReady = false;

	if (VALTAN_VIEW_ADMISSION::ADMITTED == m_eAdmission && nullptr != pSavedPattern &&
		pSavedPattern->bAuthoringMasterManaged && bAuthoringJoined)
	{
		const uint64_t iDraftGeneration = m_pBalanceTool->Get_ValtanDraftGeneration();
		const bool_t bCacheMatches =
			m_bEffectivePatternCacheReady && m_strEffectivePatternCachePatternId == pSavedPattern->strPatternId &&
			m_strEffectivePatternCacheCanonicalRevision == m_strPinnedCanonicalSourceRevision &&
			m_iEffectivePatternCacheDraftGeneration == iDraftGeneration;

		if (!bCacheMatches)
		{
			VALTAN_PATTERN_VIEW StagedEffectivePattern;

			if (m_pBalanceTool
					->Get_ValtanPatternDraft(pSavedPattern->strPatternId, StagedEffectivePattern, AuthoringStatus))
			{
				m_EffectivePatternCache = std::move(StagedEffectivePattern);
				m_strEffectivePatternCachePatternId = pSavedPattern->strPatternId;
				m_strEffectivePatternCacheCanonicalRevision = m_strPinnedCanonicalSourceRevision;
				m_iEffectivePatternCacheDraftGeneration = iDraftGeneration;
				m_bEffectivePatternCacheReady = true;
			}
			else
			{
				Invalidate_EffectivePatternCache();
			}
		}

		bEffectivePatternReady = m_bEffectivePatternCacheReady;
	}

	// 판단 1. 보관한 source revision과 Balance 초안 세대가 맞을 때만 패널에 보여 줄 사본을 준비한다.
	if (!bEffectivePatternReady && m_bCompositionResourceDraftReady && m_bEffectivePatternCacheReady &&
		nullptr != m_pBalanceTool && m_strEffectivePatternCachePatternId == m_strSelectedPatternId &&
		m_iEffectivePatternCacheDraftGeneration == m_pBalanceTool->Get_ValtanDraftGeneration())
	{
		bEffectivePatternReady = true;
		m_bAuthoringDraftDirty = m_pBalanceTool->Is_ValtanDraftDirty();
	}

	return bEffectivePatternReady;
}

// Effect 준비를 기다리던 요청을 현재 표시 중인 패턴·세대와 대조한다.
// 대기 중인 요청은 다음 프레임으로 넘기고, 취소 또는 재생 시도 직전에는 요청을 비워 한 번만 소비한다.
void CValtanActionWorkbench::Update_PendingLocalPreview(
	const VALTAN_PATTERN_VIEW* pPattern, const bool_t bLocalPreviewAdmitted, const uint64_t iPatternViewDraftGeneration)
{
	if (!m_PendingLocalPreview)
	{
		return;
	}

	const auto pending = *m_PendingLocalPreview;

	if (!pPattern || !bLocalPreviewAdmitted || pPattern->strPatternId != pending.patternId ||
		iPatternViewDraftGeneration != pending.draftGeneration ||
		m_iCanonicalDisplayGeneration != pending.canonicalGeneration || m_ePreviewPath != pending.path ||
		CEffectCatalog::Get_RuntimeRevision() != pending.v1Revision ||
		CEffectV2Catalog::Get().Get_Revision() != pending.v2Revision || IsValtanServerPlaybackBusy(m_pValtanBossTool))
	{
		m_PendingLocalPreview.reset();
		m_strStatus = "Preview preparation cancelled because its selection or draft changed.";
	}
	else
	{
		const auto probe = CEffectPresentationService::Get_ProductCuePreparationProbe(pending.effectIds);

		if (probe.bSettled || probe.iFailedCount || probe.iUnavailableCount || !probe.strBlockingFailure.empty())
		{
			m_PendingLocalPreview.reset();

			// 판단 1. 이 요청이 준비한 V2 revision을 재사용한다. 새 세대를 열면 준비가 다시 시작된다.
			if (Play_EffectivePreview(*pPattern, m_strStatus, pending.v2Revision) &&
				(pending.positionMs || pending.pause))
			{
				(void)m_pAnimationTool
					->Seek_ValtanCompositionPattern(pending.patternId, pending.positionMs, pending.pause, m_strStatus);
			}
		}
	}
}

// 편집 전 상태를 확보해 변경이 확정될 때 되돌리기 이력을 만들 수 있게 한다.
Client::CValtanActionWorkbench::HISTORY_STATE CValtanActionWorkbench::Capture_EditHistory()
{
	// 판단 1. m_pBalanceTool의 멤버 Get_ValtanDraftGeneration에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_pBalanceTool || !m_pAnimationTool || !Is_FullyAdmitted())
	{
		return {};
	}

	const array<uint64_t, 5> generations{
		m_pBalanceTool->Get_ValtanDraftGeneration(),
		m_pAnimationTool->Get_ValtanCompositionPatternSoundDraftGeneration(),
		CEffectV2Catalog::Get().Get_Revision(),
		m_PatternShakes.iDraftGeneration,
		m_CombatObjectSounds.iDraftGeneration};

	if (!m_HistoryValues || generations != m_HistoryGenerations)
	{
		auto values = std::make_shared<EDIT_HISTORY_VALUES>();
		values->balance = m_pBalanceTool->Capture_ValtanEditHistory();
		bool dirty = false;
		string status;

		if (const auto* sounds = m_pAnimationTool->Get_ValtanCompositionPatternSoundDraft(dirty, status))
		{
			values->sounds = *sounds;
		}

		values->effects = CEffectV2Catalog::Get().Get_Snapshot();
		values->shakes = m_PatternShakes;
		values->objectSounds = m_CombatObjectSounds;
		m_HistoryValues = std::move(values);
		m_HistoryGenerations = generations;
	}

	auto state = std::make_shared<EDIT_HISTORY_STATE>();
	state->values = m_HistoryValues;
	state->selection = m_TimelineSelection;
	state->pattern = m_strSelectedPatternId;
	state->stage = m_strSelectedStageId;
	state->stable = m_strSelectedStableId;
	state->owner = m_eDetailOwner;
	state->cursor = m_iPlayheadMs;

	return state;
}

void CValtanActionWorkbench::Begin_EditHistory()
{
	if (!m_EditHistory.Is_Pending() && !m_FrameHistoryBefore)
	{
		const auto previous = m_HistoryValues;

		m_FrameHistoryBefore = Capture_EditHistory();

		// 판단 1. Workbench가 비활성인 동안 다른 소유 도구가 편집할 수 있다.
		// 그 변경을 오래된 local 이력으로 조용히 덮어쓰지 않도록 세대를 대조한다.
		if (previous && m_FrameHistoryBefore && previous != m_FrameHistoryBefore->values)
		{
			m_EditHistory.Clear();
		}
	}
}

// 호출 위치 · CValtanActionWorkbench::Undo_Edit
// 편집이 끝난 뒤 변경 전후 상태를 비교해 되돌리기 이력을 확정한다.
void CValtanActionWorkbench::Finish_EditHistory(const bool force)
{
	const auto after = Capture_EditHistory();

	// 판단 1. after의 멤버 values에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!after)
	{
		m_FrameHistoryBefore.reset();
		return;
	}

	if (m_FrameHistoryBefore && m_FrameHistoryBefore->values != after->values)
	{
		m_EditHistory.Begin(m_FrameHistoryBefore);
	}

	m_FrameHistoryBefore.reset();

	if (!m_EditHistory.Is_Pending())
	{
		return;
	}

	if (!force && ImGui::GetCurrentContext() && (ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsAnyItemActive()))
	{
		return;
	}

	m_EditHistory.Commit(
		after,
		[](const auto& before, const auto& current)
		{
			return before->values == current->values;
		});
}

bool CValtanActionWorkbench::Restore_EditHistory(const EDIT_HISTORY_STATE& state, string& status)
{
	if (!state.values || !state.values->balance || !m_pBalanceTool || !m_pAnimationTool || !Is_FullyAdmitted() ||
		m_Publish.jobId || m_pBalanceTool->Is_ValtanSaveJobBlockingAuthoring() ||
		m_pBalanceTool->Is_ServerRuntimeSetPublishRunning() ||
		m_pAnimationTool->Is_ValtanCompositionPatternTransactionActive())
	{
		status = "Finish the active Save, Publish or Pattern creation before Undo / Redo.";
		return false;
	}

	const auto& values = *state.values;

	// 판단 1. 보조 소유 도구는 현재 source 기준본 위에 stage한다.
	// 이력 항목에는 값만 있으므로 저장된 디스크 revision을 과거로 되돌릴 수 없다.
	auto shakes = values.shakes;
	auto objectSounds = values.objectSounds;
	shakes.strSourceBytes = m_PatternShakes.strSourceBytes;
	shakes.iDraftGeneration = m_PatternShakes.iDraftGeneration + 1u;
	objectSounds.strSourceBytes = m_CombatObjectSounds.strSourceBytes;
	objectSounds.iDraftGeneration = m_CombatObjectSounds.iDraftGeneration + 1u;
	string baseline, candidate;
	uint64_t generation = 0u;

	if (m_bPatternShakesReady)
	{
		shakes.bDraftDirty = true;

		if (!CValtanPatternShakeCueDocument::Prepare_Save(shakes, baseline, candidate, generation, status))
		{
			return false;
		}

		shakes.bDraftDirty = candidate != baseline;
	}

	if (m_bCombatObjectSoundsReady)
	{
		objectSounds.bDraftDirty = true;

		if (!CValtanCombatObjectSoundCueDocument::Prepare_Save(objectSounds, baseline, candidate, generation, status))
		{
			return false;
		}

		objectSounds.bDraftDirty = candidate != baseline;
	}

	const auto restoreEffects = [&](string& diagnostic)
	{
		return !values.effects || CEffectV2Catalog::Get().Restore_BossValtanBindingHistory(
									  values.effects->Get_BossValtanBindings(),
									  diagnostic);
	};

	const auto restoreSoundAndEffects = [&](string& diagnostic)
	{
		if (!values.sounds)
		{
			return restoreEffects(diagnostic);
		}

		return m_pAnimationTool->Apply_ValtanCompositionPatternSoundDraftTransaction(
			[&](string& message)
			{
				return m_pAnimationTool->Restore_ValtanCompositionSoundHistory(*values.sounds, message) &&
					   restoreEffects(message);
			},
			diagnostic);
	};

	if (!m_pBalanceTool->Apply_ValtanCompositionDraftTransaction(
			[&](string& diagnostic)
			{
				return m_pBalanceTool->Restore_ValtanEditHistory(*values.balance, diagnostic) &&
					   restoreSoundAndEffects(diagnostic);
			},
			status))
	{
		return false;
	}

	m_PendingLocalPreview.reset();
	string stopStatus;

	m_pAnimationTool->Stop_ValtanCompositionPattern(stopStatus);
	m_PatternShakes = std::move(shakes);
	m_CombatObjectSounds = std::move(objectSounds);
	m_TimelineSelection = state.selection;
	m_strSelectedPatternId = state.pattern;
	m_strSelectedStageId = state.stage;
	m_strSelectedStableId = state.stable;
	m_eDetailOwner = state.owner;
	m_iPlayheadMs = state.cursor;
	m_CompositionSequencer.Cancel_Drag();
	m_BossPatternOutcomeOverrides.clear();
	++m_iBossPatternRouteGeneration;
	Reset_EffectCueEditor();
	Invalidate_EffectivePatternCache();
	Invalidate_TimelineCache();
	m_bAuthoringDraftDirty = m_pBalanceTool->Is_ValtanDraftDirty();
	m_HistoryValues = state.values;
	m_HistoryGenerations = {
		m_pBalanceTool->Get_ValtanDraftGeneration(),
		m_pAnimationTool->Get_ValtanCompositionPatternSoundDraftGeneration(),
		CEffectV2Catalog::Get().Get_Revision(),
		m_PatternShakes.iDraftGeneration,
		m_CombatObjectSounds.iDraftGeneration};
	m_FrameHistoryBefore.reset();
	status = "Restored draft and selection. Save commits this state.";

	return true;
}

// 현재 이력에서 가능한 되돌리기·다시 실행 버튼을 표시한다.
void CValtanActionWorkbench::Render_EditHistoryButtons(const char* id)
{
	m_bHistoryWindowFocused = m_bHistoryWindowFocused || ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);

	const bool busy = !Is_FullyAdmitted() || !m_pBalanceTool || m_Publish.jobId ||
					  m_pBalanceTool->Is_ValtanSaveJobBlockingAuthoring() ||
					  m_pBalanceTool->Is_ServerRuntimeSetPublishRunning() || m_CompositionSequencer.Is_Interacting();

	ImGui::PushID(id);
	ImGui::BeginDisabled(busy || m_EditHistory.Count_Undo() == 0u);

	// 판단 1. ‘Undo’에 선택 입력이 들어온 프레임에만 m_PendingHistoryDirection에 -1 값을 저장한다.
	if (ImGui::Button("Undo"))
	{
		m_PendingHistoryDirection = -1;
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(busy || m_EditHistory.Count_Redo() == 0u);

	if (ImGui::Button("Redo"))
	{
		m_PendingHistoryDirection = 1;
	}

	ImGui::EndDisabled();
	ImGui::PopID();

	if (!busy && m_bHistoryWindowFocused && !ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive() &&
		ImGui::GetIO().KeyCtrl)
	{
		if (ImGui::IsKeyPressed(ImGuiKey_Z, false))
		{
			m_PendingHistoryDirection = ImGui::GetIO().KeyShift ? 1 : -1;
		}
		else if (ImGui::IsKeyPressed(ImGuiKey_Y, false))
		{
			m_PendingHistoryDirection = 1;
		}
	}
}

void CValtanActionWorkbench::Process_EditHistoryRequest()
{
	// 판단 1. 대기 중인 편집 이력 요청을 읽어 되돌리기 또는 다시 실행으로 전달한다.
	Finish_EditHistory();

	const int direction = std::exchange(m_PendingHistoryDirection, 0);

	if (direction < 0)
	{
		(void)Undo_Edit(m_strStatus);
	}
	else if (direction > 0)
	{
		(void)Redo_Edit(m_strStatus);
	}
}

// 현재 문서에 대한 되돌리기·다시 실행 이력을 비운다.
void CValtanActionWorkbench::Clear_EditHistory()
{
	m_EditHistory.Clear();
	m_FrameHistoryBefore.reset();
	m_HistoryValues.reset();
	m_PendingHistoryDirection = 0;
}
NS_END

// 붙여넣기 한 번 동안만 존재한다. 원본 행은 호출자의 읽기 사본을 빌리고 새 stable ID는 transaction 성공 뒤 선택에 반영한다.
struct Client::CValtanActionWorkbench::PRESENTATION_PASTE_DRAFT
{
	const ValtanWorkbenchDetail::VALTAN_PRESENTATION_BATCH& batch;
	const VALTAN_PATTERN_VIEW& pattern;
	const VALTAN_STAGE_VIEW& stage;
	const vector<const VALTAN_STAGE_VIEW*>& path;
	const string& patternId;
	const string& stageId;
	uint64_t clockMs;
	vector<const ValtanWorkbenchDetail::VALTAN_PRESENTATION_BATCH::ITEM*> animationItems;
	vector<TIMELINE_SELECTION> nextSelection;
	vector<EFFECT_V2_BINDING> v2Bindings;
	vector<string> v2Ids;
	vector<size_t> v2SelectionIndexes;
	// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Stage_PastedPresentationBoxes에서 occurrenceId 값을 읽는다.
	struct COPIED_ANIMATION
	{
		string occurrenceId;
		uint32_t startMs = 0u;
		CBalanceTool::ANIMATION_SLOT_EDIT source;
	};

	// 복사한 clip의 원래 문서·stage·ID를 묶어 한 번의 붙여넣기 안에서 새 clip으로 연결한다.
	// 대표 호출 위치 · CValtanActionWorkbench::Stage_PastedPresentationBoxes
	static string SourceKey(const ValtanWorkbenchDetail::VALTAN_EDIT_TRANSFER& value, const string& clipId)
	{
		return value.patternId + "/" + value.stageId + "/" + clipId;
	}
	// 대표 호출 위치 · CValtanActionWorkbench::Stage_PastedPresentationBoxes
	// copiedAnimations에서 찾은 항목 주소를 빌려준다. 검색이 컨테이너 끝에 도달했으면 nullptr를 반환한다.
	const COPIED_ANIMATION* Find_MappedAnimation(const ValtanWorkbenchDetail::VALTAN_EDIT_TRANSFER& value) const
	{
		string clipId;

		if (value.effect && !value.effect->bUsesStageClock)
		{
			clipId = value.effect->strClipOccurrenceId;
		}
		else if (value.sound)
		{
			clipId = value.sound->strClipOccurrenceId;
		}
		else if (value.effectV2 && value.effectV2->eClockBasis == EFFECT_V2_CLOCK_BASIS::CLIP_OCCURRENCE)
		{
			clipId = value.effectV2->strClipOccurrenceId;
		}

		// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 찾지 못한 경우에는 nullptr를 돌려준다.
		if (clipId.empty())
		{
			return nullptr;
		}

		const auto found = copiedAnimations.find(SourceKey(value, clipId));

		return found == copiedAnimations.end() ? nullptr : &found->second;
	}
	// 대표 호출 위치 · CValtanActionWorkbench::Stage_PastedPresentationBoxes
	// 이펙트·사운드 등 항목 종류에 따라 원래 정의에 저장된 시작 밀리초 값을 반환한다.
	static uint32_t OriginalSourceMs(const ValtanWorkbenchDetail::VALTAN_EDIT_TRANSFER& value)
	{
		return value.effect     ? value.effect->iSourceStartMs
			   : value.sound    ? value.sound->iStartMs
			   : value.effectV2 ? value.effectV2->iStartMs
								: 0u;
	}
	// 호출 위치 · CValtanActionWorkbench::Stage_PastedPresentationBoxes
	// 혼합된 타임라인에서 애니메이션 항목의 매핑된 시작 시간과 상대 이동량을 결합한다.
	int64_t MixedAnimationStart(const ValtanWorkbenchDetail::VALTAN_PRESENTATION_BATCH::ITEM& item) const
	{
		if (const auto* mapped = Find_MappedAnimation(item.value))
		{
			return int64_t(mapped->startMs) +
				   std::llround(
					   (int64_t(OriginalSourceMs(item.value)) - mapped->source.sourceStartMs) /
					   mapped->source.playRate);
		}

		return animationBatchBase + item.offsetMs;
	}
	unordered_map<string, COPIED_ANIMATION> copiedAnimations;
	int64_t animationBatchBase = 0;
};

NS_BEGIN(Client)
void CValtanActionWorkbench::Render()
{
	Begin_WorkbenchFrame();

	const VALTAN_PATTERN_VIEW* const pPattern = m_pWorkbenchFramePattern;
	const VALTAN_STAGE_VIEW* const pStage = m_pWorkbenchFrameStage;
	const uint64_t iPatternViewDraftGeneration = m_iWorkbenchFrameDraftGeneration;
	const bool_t bLocalPreviewAdmitted = m_bWorkbenchFrameLocalPreviewAdmitted;
	const bool_t bMutationAdmitted = m_bWorkbenchFrameMutationAdmitted;
	const bool_t bPatternMutationAdmitted = m_bWorkbenchFramePatternMutationAdmitted;

	/* MainApp의 도구 focus 요청은 첫 번째 최상위 Composition 창이 소비한다.
	   주 편집 화면인 Sequencer를 먼저 열며 모든 창은 현재 프레임의 불변 Pattern view를 공유한다. */
	Render_SequencerWindow(pPattern, bLocalPreviewAdmitted, bMutationAdmitted, bPatternMutationAdmitted);

	if (!m_TimelinePanel.maximized)
	{
		Render_BossPatternWindow(pPattern, iPatternViewDraftGeneration, bMutationAdmitted, bPatternMutationAdmitted);
		Render_PatternsWindow(pPattern, pStage, bPatternMutationAdmitted);
		Render_PreviewWindow(pPattern, bLocalPreviewAdmitted, bPatternMutationAdmitted);
		Render_DetailsWindow();
		Render_ResourcesWindow(pPattern, bMutationAdmitted, bPatternMutationAdmitted);
	}

	End_WorkbenchFrame();
}

// 모든 pane 호출 뒤 frame 포인터를 해제하고 대기 Save·Reload·선택 요청을 처리한다.
void CValtanActionWorkbench::End_WorkbenchFrame()
{
	// 판단 1. 이 경계를 두어 한 창의 저장이 다른 창이 아직 읽는 vector를 교체하지 않게 한다.
	if (!m_bWorkbenchFrameActive)
	{
		return;
	}

	// Save나 Reload가 canonical 저장소를 교체할 때는 어떤 pane도 그 안의 포인터를 보관하면 안 된다.
	m_bWorkbenchFrameActive = false;
	m_pWorkbenchFramePattern = nullptr;
	m_pWorkbenchFrameStage = nullptr;

	if (m_PendingCompositionPaste)
	{
		const auto pending = std::move(*m_PendingCompositionPaste);

		m_PendingCompositionPaste.reset();
		(void)Apply_CompositionTransfer(
			pending.transfer,
			pending.patternId,
			pending.stageId,
			pending.playheadMs,
			pending.duplicate,
			m_strStatus);
	}

	if (m_PendingResourceAppend.has_value())
	{
		const PENDING_RESOURCE_APPEND command = std::move(*m_PendingResourceAppend);

		m_PendingResourceAppend.reset();
		(void)Apply_CompositionResourceAppend(command, m_strStatus);
	}

	Process_EditHistoryRequest();

	if (m_bSavePatternRequested)
	{
		/* Details는 이 명령을 대기열에 넣기만 한다. 모든 창이 현재 프레임의 불변 Pattern/Stage view 사용을 마친 뒤
		   성공한 Save의 재로드가 canonical 저장소를 교체한다. */
		m_bSavePatternRequested = false;

		const bool_t bSaveStarted = Save_Reload();

		m_bPatternSaveSucceeded = false;
		m_bPatternSaveResultAvailable = !bSaveStarted;
		m_strPatternSaveStatus = m_strStatus;
	}

	/* Pattern Browser의 요청에는 stable ID만 남긴다. 모든 창과 일반 지연 Save가
	   현재 프레임의 불변 Pattern/Stage 포인터 사용을 마친 뒤 그 ID를 다시 조회한다. */
	Resolve_PendingPatternSelection();
	m_bApplyResetLayoutThisFrame = false;

	if (m_bWorkbenchReloadRequested)
	{
		m_bWorkbenchReloadRequested = false;
		(void)Reload_Canonical();
	}
}

// 호출 위치 · CValtanActionWorkbench::Append_CompositionAnimationResource
bool CValtanActionWorkbench::Can_AppendCompositionAnimationResource(
	const COMPOSITION_ANIMATION_RESOURCE& resource, const bool asNewStage, string& status) const
{
	if (resource.strTargetAssetName != "Valtan")
	{
		status = "Valtan Patterns store clips for the Valtan body. Other models remain available for Preview.";
		return false;
	}

	const auto asset = std::find_if(
		ANIMATION_PREVIEW_ASSETS.begin(),
		ANIMATION_PREVIEW_ASSETS.end(),
		[](const auto& candidate)
		{
			return string_view("Valtan") == candidate.pAssetName;
		});

	if (asset == ANIMATION_PREVIEW_ASSETS.end() || resource.strModelAssetId != asset->pModelAssetId ||
		(resource.strSourceAssetId != asset->pModelAssetId &&
		 (nullptr == asset->pAnimationSetAssetId || resource.strSourceAssetId != asset->pAnimationSetAssetId) &&
		 !(resource.strSourceAssetId == "Data/Animation/Authored/Valtan/Valtan.boneclips.json" &&
		   resource.strRuntimeClip.starts_with("authored."))))
	{
		status = "The physical clip does not belong to the Valtan body or its animation package.";
		return false;
	}

	if (m_PendingResourceAppend.has_value())
	{
		status = "An animation append is already queued for the end of this frame.";
		return false;
	}

	// 판단 1. m_pBalanceTool의 멤버 Get_ValtanAuthoringState에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pBalanceTool)
	{
		status = "The Valtan source document owner is unavailable.";
		return false;
	}

	if (!Can_MutateValtanView(m_eAdmission) ||
		(m_pAnimationTool && m_pAnimationTool->Is_ValtanCompositionPatternTransactionActive()))
	{
		status = "Finish Create Pattern and reload the admitted source before appending an Animation.";
		return false;
	}

	string authoringRevision, sourceRevision, revisionStatus;
	bool dirty = false;

	if (!m_pBalanceTool->Get_ValtanAuthoringState(authoringRevision, dirty, revisionStatus) ||
		!m_pBalanceTool->Get_ValtanCanonicalSourceRevision(sourceRevision, revisionStatus) ||
		authoringRevision != m_strPinnedAuthoringSourceRevision || sourceRevision != m_strPinnedCanonicalSourceRevision)
	{
		status =
			"The selected Pattern and Balance draft belong to different source revisions. Reload the Valtan session before appending. " +
			revisionStatus;
		return false;
	}

	// resource 추가는 Pattern 끝을 대상으로 하며 canonical gameplay의 Stage graph를 유지한다.
	(void)asNewStage;
	VALTAN_PATTERN_VIEW pattern;

	// 판단 2. pattern.Stages에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
	if (!m_pBalanceTool->Get_ValtanPatternDraft(m_strSelectedPatternId, pattern, status) || pattern.Stages.empty())
	{
		return false;
	}

	return m_pBalanceTool->Can_AppendValtanAnimationClip(
		pattern.strPatternId,
		pattern.Stages.back().strStageId,
		resource.strRuntimeClip,
		resource.iDurationMs,
		pattern.bManualServerTest,
		status);
}

// 호출 위치 · CValtanActionWorkbench::Insert_CompositionTransfer
// Can_AppendCompositionAnimationResource에서 resource, asNewStage, status를 먼저 확인한다. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
bool CValtanActionWorkbench::Append_CompositionAnimationResource(
	const COMPOSITION_ANIMATION_RESOURCE& resource, const bool asNewStage, string& status)
{
	if (!Can_AppendCompositionAnimationResource(resource, asNewStage, status))
	{
		return false;
	}

	PENDING_RESOURCE_APPEND command{resource, true, m_strSelectedPatternId, {}};

	// 판단 1. 추가 가능하더라도 다른 창이 같은 초안의 행을 참조하는 프레임에서는 변경을 예약한다. 프레임이 끝난 뒤 실제
	// 슬롯을 넣어 참조를 무효화하지 않는다.
	if (m_bWorkbenchFrameActive)
	{
		m_PendingResourceAppend = std::move(command);
		status = "Animation append queued; the draft updates after the current panes finish.";
		return true;
	}

	return Apply_CompositionResourceAppend(command, status);
}

// 대기 중인 이펙트 편집기 열기 요청과 대상 정보를 전달한다.
bool_t CValtanActionWorkbench::Consume_EffectToolOpenRequest(EFFECT_TOOL_VALTAN_PRODUCT_OPEN_REQUEST& OutRequest)
{
	if (!m_bEffectToolOpenRequested)
	{
		return false;
	}

	OutRequest.strPatternId = std::move(m_strEffectPatternId);
	OutRequest.strStageId = std::move(m_strEffectStageId);
	OutRequest.strCueOccurrenceId = std::move(m_strEffectOccurrenceId);
	OutRequest.strEffectAssetId = std::move(m_strEffectAssetId);
	m_bEffectToolOpenRequested = false;

	return true;
}

// 선택된 이펙트 자원을 여는 요청을 외부 도구가 한 번 소비하도록 전달한다.
bool_t CValtanActionWorkbench::Consume_EffectResourceOpenRequest(EFFECT_RESOURCE_KEY& OutKey)
{
	if (!m_PendingEffectResourceOpen)
	{
		return false;
	}

	OutKey = std::move(*m_PendingEffectResourceOpen);
	m_PendingEffectResourceOpen.reset();

	return true;
}

// 대기 중인 이펙트 자원 미리보기 요청을 꺼내고 처리 상태를 갱신한다.
bool_t CValtanActionWorkbench::Consume_EffectResourcePreviewRequest(EFFECT_RESOURCE_KEY& OutKey)
{
	if (!m_PendingEffectResourcePreview)
	{
		return false;
	}

	OutKey = std::move(*m_PendingEffectResourcePreview);
	m_PendingEffectResourcePreview.reset();

	return true;
}

// 호출 위치 · CValtanActionWorkbench::Duplicate_SelectedComposition
bool CValtanActionWorkbench::Apply_CompositionTransfer(
	const COMPOSITION_TRANSFER& transfer,
	const string& patternId,
	const string& stageId,
	const uint32_t playheadMs,
	const bool duplicate,
	string& status)
{
	HISTORY_SCOPE history(*this);

	// 판단 1. m_pBalanceTool의 멤버 Get_ValtanPatternDraft에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_pBalanceTool || !Can_MutateValtanView(m_eAdmission) || m_pBalanceTool->Is_ValtanSaveJobBlockingAuthoring() ||
		m_pBalanceTool->Is_ServerRuntimeSetPublishRunning() ||
		(m_pAnimationTool && m_pAnimationTool->Is_ValtanCompositionPatternTransactionActive()))
	{
		status = "Paste requires an admitted, idle Valtan draft.";
		return false;
	}

	VALTAN_PATTERN_VIEW pattern;

	if (!m_pBalanceTool->Get_ValtanPatternDraft(patternId, pattern, status))
	{
		return false;
	}

	auto stage = std::find_if(
		pattern.Stages.begin(),
		pattern.Stages.end(),
		[&](const auto& row)
		{
			return row.strStageId == stageId;
		});

	// 판단 2. pattern.Stages의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (stage == pattern.Stages.end())
	{
		status = "Select a destination Stage.";
		return false;
	}

	vector<const VALTAN_STAGE_VIEW*> path;

	if (!CValtanPatternTree::Build_PreviewStagePath(pattern, m_ePreviewPath, path, status))
	{
		return false;
	}

	uint32_t stageStart = 0u;
	bool foundStage = false;

	for (const auto* row : path)
	{
		if (row->strStageId == stageId)
		{
			foundStage = true;
			break;
		}

		stageStart += row->iDurationMs;
	}

	if (!foundStage || !stage->iDurationMs)
	{
		status = "The destination Stage is outside the active timeline path.";
		return false;
	}

	const uint32_t localStart =
		playheadMs >= stageStart && playheadMs - stageStart < stage->iDurationMs ? playheadMs - stageStart : 0u;

	if (const auto stages = std::dynamic_pointer_cast<const VALTAN_STAGE_BATCH>(transfer))
	{
		if (!m_pAnimationTool || stages->items.empty() || !m_bPatternShakesReady)
		{
			status = "Stage Paste requires a nonempty clipboard and the Sound owner.";
			return false;
		}

		const uint64_t insertionStart = uint64_t(stageStart) + stage->iDurationMs;
		const auto savedSelection = m_TimelineSelection;
		auto candidateShakes = m_PatternShakes;
		const auto savedPattern = m_strSelectedPatternId, savedStage = m_strSelectedStageId,
				   savedStable = m_strSelectedStableId;
		const auto savedOwner = m_eDetailOwner;
		const auto savedEffectIdentity = m_strEffectEditIdentity;
		const auto savedDirty = m_bAuthoringDraftDirty;
		vector<TIMELINE_SELECTION> createdSelection;
		const bool applied = CEffectV2Catalog::Get().Apply_BossValtanBindingDraftTransaction(
			[&](string& message)
			{
				// 람다 사유: (1) 현재 읽기 사본에서 해당 행의 식별자 또는 표시 조건을 검사한다.
				return m_pAnimationTool->Apply_ValtanCompositionPatternSoundDraftTransaction(
					[&](string& soundStatus)
					{
						// 람다 사유: (1) 현재 읽기 사본에서 해당 행의 식별자 또는 표시 조건을 검사한다.
						return m_pBalanceTool->Apply_ValtanCompositionDraftTransaction(
							[&](string& diagnostic)
							{
								return Stage_PastedStages(
									*stages,
									patternId,
									stageId,
									insertionStart,
									candidateShakes,
									createdSelection,
									diagnostic);
							},
							soundStatus);
					},
					message);
			},
			status);

		if (!applied)
		{
			m_TimelineSelection = savedSelection;
			m_strSelectedPatternId = savedPattern;
			m_strSelectedStageId = savedStage;
			m_strSelectedStableId = savedStable;
			m_eDetailOwner = savedOwner;
			m_strEffectEditIdentity = savedEffectIdentity;
			m_bAuthoringDraftDirty = savedDirty;
			Invalidate_EffectivePatternCache();
			Invalidate_TimelineCache();
			status = "Stage Paste rejected; all destination drafts were preserved. " + status;
			return false;
		}

		m_PatternShakes = std::move(candidateShakes);
		m_TimelineSelection = std::move(createdSelection);

		const auto& selected = m_TimelineSelection.front();

		m_strSelectedPatternId = patternId;
		m_strSelectedStageId = selected.strStageId;
		m_strSelectedStableId = selected.strStableId;
		m_eDetailOwner = selected.eOwner;
		m_strEffectEditIdentity.clear();
		m_BossPatternOutcomeOverrides.clear();
		++m_iBossPatternRouteGeneration;
		m_iEffectV2CatalogRevision = CEffectV2Catalog::Get().Get_Revision();
		Invalidate_EffectivePatternCache();
		Invalidate_TimelineCache();
		m_bAuthoringDraftDirty = m_pBalanceTool->Is_ValtanDraftDirty();
		status =
			"Pasted " + std::to_string(stages->items.size()) +
			" Stage(s) with Animation, Effect, Sound and Collider; all copied IDs are independent. Save when ready.";
		return true;
	}

	if (const auto batch = std::dynamic_pointer_cast<const VALTAN_PRESENTATION_BATCH>(transfer))
	{
		if (batch->items.empty() || batch->items.size() > 128u)
		{
			status = "The copied Animation/Effect/Sound/Collider batch is empty or too large.";
			return false;
		}

		const bool hasSound = std::any_of(
			batch->items.begin(),
			batch->items.end(),
			[](const auto& item)
			{
				return item.value.sound.has_value();
			});

		if (hasSound && !m_pAnimationTool)
		{
			status = "The destination Pattern Sound owner is unavailable.";
			return false;
		}

		PRESENTATION_PASTE_DRAFT
			draft{*batch, pattern, *stage, path, patternId, stageId, uint64_t(stageStart) + localStart};

		draft.nextSelection.reserve(batch->items.size());
		draft.v2Bindings.reserve(batch->items.size());
		draft.v2SelectionIndexes.reserve(batch->items.size());

		// 판단 3. draft.animationItems에 넣을 값은 batch->items의 각 항목에서 가져온다.
		for (const auto& item : batch->items)
		{
			if (item.value.animation)
			{
				draft.animationItems.push_back(&item);
			}
		}

		std::stable_sort(
			draft.animationItems.begin(),
			draft.animationItems.end(),
			[](const auto* left, const auto* right)
			{
				return left->offsetMs < right->offsetMs;
			});

		// 람다 사유: (2) 기존 소유자가 확보한 draft와 rollback 경계 안에서만 다음 편집 단계를 실행한다.
		const auto mutate = [&](string& message)
		{
			// 람다 사유: (1) 현재 읽기 사본에서 해당 행의 식별자 또는 표시 조건을 검사한다.
			return m_pBalanceTool->Apply_ValtanCompositionDraftTransaction(
				[&](string& diagnostic)
				{
					return Stage_PastedPresentationBoxes(draft, diagnostic);
				},
				message);
		};
		const bool applied = hasSound
								 ? m_pAnimationTool->Apply_ValtanCompositionPatternSoundDraftTransaction(mutate, status)
								 : mutate(status);

		if (!applied)
		{
			status = "Paste rejected; the entire destination draft was preserved. " + status;
			return false;
		}

		// 판단 4. 세 데이터 소유 도구의 commit이 모두 끝난 뒤 선택 문자열을 만든다.
		for (size_t index = 0u; index < draft.v2Ids.size(); ++index)
		{
			draft.v2Bindings[index].strBindingId = std::move(draft.v2Ids[index]);
			draft.nextSelection[draft.v2SelectionIndexes[index]].strStableId =
				BuildEffectV2BindingStableId(draft.v2Bindings[index], draft.v2Bindings[index].strClipOccurrenceId);
		}

		m_TimelineSelection = std::move(draft.nextSelection);

		const auto& selected = m_TimelineSelection.back();

		m_strSelectedPatternId = patternId;
		m_strSelectedStageId = selected.strStageId;
		m_strSelectedStableId = selected.strStableId;
		m_eDetailOwner = selected.eOwner;
		m_strEffectEditIdentity.clear();
		Invalidate_EffectivePatternCache();
		Invalidate_TimelineCache();
		m_bAuthoringDraftDirty = m_pBalanceTool->Is_ValtanDraftDirty();
		status =
			"Pasted " + std::to_string(batch->items.size()) +
			(draft.animationItems.empty()
				 ? " Effect/Sound/Collider boxes with relative timing. "
				 : " Animation/Effect/Sound/Collider boxes. Animation slots append in source order; copied cues retain their copied clip identities and timing. ") +
			"Same-shape Collider pulses share their Stage box. Save commits the existing typed owners.";
		return true;
	}

	const auto clipAt = [&](uint32_t at, uint32_t& sourceMs) -> const VALTAN_CLIP_OCCURRENCE_VIEW*
	{
		uint32_t cursor = 0u;

		for (const auto& clip : stage->ClipOccurrences)
		{
			if (at >= cursor && at - cursor < clip.iAuthoringWallMs && std::isfinite(clip.fPlayRate) &&
				clip.fPlayRate > 0.f)
			{
				sourceMs =
					clip.iSourceStartMs + static_cast<uint32_t>(std::llround((at - cursor) * double(clip.fPlayRate)));
				return &clip;
			}

			cursor += clip.iAuthoringWallMs;
		}

		return nullptr;
	};
	auto native = std::dynamic_pointer_cast<const VALTAN_EDIT_TRANSFER>(transfer);

	if (const auto effects = std::dynamic_pointer_cast<const VALTAN_EFFECT_TRANSFER>(transfer))
	{
		native = effects->native;
	}

	if (native)
	{
		if (native->collider)
		{
			CBalanceTool::PATTERN_STAGE_EDIT candidate;

			if (!m_pBalanceTool->Get_ValtanStageDraft(patternId, stageId, candidate, status))
			{
				return false;
			}

			uint32_t at = localStart;

			if (duplicate && native->patternId == patternId && native->stageId == stageId)
			{
				uint32_t first = 0u, last = 0u;

				// 판단 5. BuildValtanColliderPasteDraft도 candidate를 사용하므로 먼저 ResolveValtanColliderScheduleEndpoints의
				// 결과를 확인한다. 이 경우에는 false를 반환한다.
				if (!ResolveValtanColliderScheduleEndpoints(candidate, first, last, status))
				{
					return false;
				}

				at = last + 1u;
			}

			if (!BuildValtanColliderPasteDraft(*native->collider, at, candidate, status))
			{
				return false;
			}

			if (!Select_PastedOccurrence(
					patternId,
					stageId,
					status,
					m_pBalanceTool->Set_ValtanStageDraft(patternId, stageId, candidate, status),
					DETAIL_OWNER::GAMEPLAY_STAGE,
					stageId + "/collider"))
			{
				return false;
			}

			status =
				"Pasted Collider geometry and timing. Same-shape pulses share the Stage Collider box; Save and Publish apply the Server-owned hit schedule.";
			return true;
		}

		if (native->animation)
		{
			CBalanceTool::PATTERN_STAGE_EDIT draft;

			if (!m_pBalanceTool->Get_ValtanStageDraft(patternId, stageId, draft, status))
			{
				return false;
			}

			auto row = *native->animation;
			row.clipOccurrenceId = BuildNextCompositionSlotId(patternId, stageId, draft.animationSlots);
			row.mappingBasis = "PROJECT_AUTHORED";

			auto at = std::find_if(
				draft.animationSlots.begin(),
				draft.animationSlots.end(),
				[&](const auto& x)
				{
					return x.clipOccurrenceId == m_strSelectedStableId;
				});

			if (at != draft.animationSlots.end())
			{
				++at;
			}

			draft.animationSlots.insert(at, row);

			if (!NormalizeAnimationSlotDraftClock(draft, true, status))
			{
				return false;
			}

			const bool applied = m_pBalanceTool->Apply_ValtanCompositionDraftTransaction(
				[&](string& message)
				{
					if (!SetValtanStageDraftWithSoundDependencyAdmission(
							m_pAnimationTool,
							m_pBalanceTool,
							m_bPatternShakesReady ? &m_PatternShakes : nullptr,
							pattern,
							*stage,
							draft,
							message))
					{
						return false;
					}

					for (const auto& source : native->animationSources)
					{
						if (!m_pBalanceTool->Set_ValtanStageSequenceDraft(
								patternId,
								stageId,
								source.iSourceActionId,
								source.iSequenceIndex,
								draft,
								message))
						{
							return false;
						}
					}

					return true;
				},
				status);

			return Select_PastedOccurrence(
				patternId,
				stageId,
				status,
				applied,
				DETAIL_OWNER::ANIMATION,
				row.clipOccurrenceId);
		}

		if (native->effect)
		{
			auto cue = *native->effect;
			cue.iPlaybackOffsetMs = ResolveEffectPlaybackOffsetMs(cue);
			cue.bHasPlaybackOffset = true;

			if (!duplicate || native->stageId != stageId || native->patternId != patternId)
			{
				uint32_t source = localStart;
				const uint32_t sourceLength = cue.bHasSourceEnd ? cue.iSourceEndMs - cue.iSourceStartMs : 0u;

				if (cue.bUsesStageClock)
				{
					cue.strClipOccurrenceId.clear();
					cue.iStageOffsetMs = localStart;
				}
				else
				{
					const auto* clip = clipAt(localStart, source);

					// 판단 6. clip의 멤버 strClipOccurrenceId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
					if (!clip)
					{
						status = "Place the playhead inside a destination Animation occurrence.";
						return false;
					}

					cue.strClipOccurrenceId = clip->strClipOccurrenceId;
				}

				cue.iSourceStartMs = source;
				cue.iSourceEndMs = cue.bHasSourceEnd ? source + sourceLength : 0u;
			}

			cue.strPatternId = patternId;
			cue.strStageId = stageId;
			cue.strActionId = stage->strActionId;
			cue.iStageDurationMs = stage->iDurationMs;
			cue.strBindingId = BuildNextCompositionEffectCueId(pattern, *stage);
			cue.strOccurrenceId = cue.strBindingId + ".occurrence.01";
			return Select_PastedOccurrence(
				patternId,
				stageId,
				status,
				ValidateValtanEffectInvocationClock(m_pAnimationTool, *stage, cue, status) &&
					m_pBalanceTool->Add_ValtanStageEffectCue(patternId, stageId, stage->strActionId, cue, status),
				DETAIL_OWNER::EFFECT,
				cue.strOccurrenceId);
		}

		if (native->effectV2)
		{
			auto cue = *native->effectV2;

			if (!duplicate || native->stageId != stageId || native->patternId != patternId)
			{
				if (cue.eClockBasis == EFFECT_V2_CLOCK_BASIS::STAGE)
				{
					cue.iStartMs = localStart;
				}
				else
				{
					uint32_t source = 0u;
					const auto* clip = clipAt(localStart, source);

					if (!clip)
					{
						status = "Place the playhead inside a destination Animation occurrence.";
						return false;
					}

					cue.strClipOccurrenceId = clip->strClipOccurrenceId;
					cue.iStartMs = source;
				}
			}

			cue.strPatternId = patternId;
			cue.strStageId = stageId;
			cue.strActionId = stage->strActionId;

			if (!Validate_EffectV2BindingClock(*stage, cue, status))
			{
				return false;
			}

			vector<string> ids;

			if (!CEffectV2Catalog::Get().Stage_AppendBossValtanBindings({cue}, ids, status))
			{
				return false;
			}

			cue.strBindingId = ids.front();
			return Select_PastedOccurrence(
				patternId,
				stageId,
				status,
				true,
				DETAIL_OWNER::EFFECT,
				BuildEffectV2BindingStableId(cue, cue.strClipOccurrenceId));
		}

		if (native->sound)
		{
			auto cue = *native->sound;
			uint32_t source = cue.iStartMs;
			string clipId = cue.strClipOccurrenceId;

			if (!duplicate || native->stageId != stageId || native->patternId != patternId)
			{
				const auto* clip = clipAt(localStart, source);

				if (!clip)
				{
					status = "Sound paste needs an Animation at the playhead.";
					return false;
				}

				clipId = clip->strClipOccurrenceId;
			}

			VALTAN_PATTERN_SOUND_CUE_ROW_ID created;
			const bool applied = m_pAnimationTool &&
								 m_pAnimationTool->Add_ValtanCompositionPatternSound(
									 pattern,
									 *stage,
									 clipId,
									 cue.strSoundEvent,
									 source,
									 cue.eRepeatPolicy,
									 created,
									 status,
									 cue.bHasPlaybackOffset ? optional<uint32_t>{cue.iPlaybackOffsetMs} : nullopt,
									 cue.bHasPlaybackDuration ? optional<uint32_t>{cue.iPlaybackDurationMs} : nullopt);

			return Select_PastedOccurrence(
				patternId,
				stageId,
				status,
				applied,
				DETAIL_OWNER::SOUND,
				created.strOccurrenceId);
		}

		if (native->scene)
		{
			auto rows = stage->SceneProfileOccurrences;
			auto row = *native->scene;
			row.strOccurrenceId = NextValtanOccurrenceId(
				patternId + "." + stageId + ".scene.copy.",
				rows,
				[](const auto& x)
				{
					return x.strOccurrenceId;
				});

			if (!duplicate)
			{
				row.iStartMs = localStart;
			}

			rows.push_back(row);
			return Select_PastedOccurrence(
				patternId,
				stageId,
				status,
				m_pBalanceTool->Set_ValtanStageSceneProfileOccurrences(patternId, stageId, rows, status),
				DETAIL_OWNER::SCENE_PROFILE,
				row.strOccurrenceId);
		}

		if (native->light)
		{
			auto rows = stage->LightOccurrences;
			auto row = *native->light;
			row.strOccurrenceId = NextValtanOccurrenceId(
				patternId + "." + stageId + ".light.copy.",
				rows,
				[](const auto& x)
				{
					return x.strOccurrenceId;
				});

			if (!duplicate)
			{
				row.iStartMs = localStart;
			}

			rows.push_back(row);
			return Select_PastedOccurrence(
				patternId,
				stageId,
				status,
				m_pBalanceTool->Set_ValtanStageLightOccurrences(patternId, stageId, rows, status),
				DETAIL_OWNER::LIGHT,
				row.strOccurrenceId);
		}

		if (native->camera)
		{
			auto row = *native->camera;
			row.strCameraInvocationId = NextValtanOccurrenceId(
				patternId + "." + stageId + ".camera.copy.",
				stage->CameraInvocations,
				[](const auto& x)
				{
					return x.strCameraInvocationId;
				});

			if (!duplicate)
			{
				row.iStartOffsetMs = localStart;
			}

			return Select_PastedOccurrence(
				patternId,
				stageId,
				status,
				m_pBalanceTool->Upsert_ValtanCameraInvocationDraft(patternId, stageId, row, status),
				DETAIL_OWNER::CAMERA,
				row.strCameraInvocationId);
		}

		// 판단 7. native->actions에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
		if (!native->actions.empty())
		{
			for (const auto& action : native->actions)
			{
				// 판단 7-1. stage->Actions의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
				if (std::any_of(
						stage->Actions.begin(),
						stage->Actions.end(),
						[&](const auto& x)
						{
							return x.strKind == action.strKind && x.strTrigger == action.strTrigger &&
								   x.strTargetId == action.strTargetId;
						}))
				{
					status = "The destination already owns this Logic action; Paste does not overwrite it.";
					return false;
				}
			}

			const bool applied = m_pBalanceTool->Apply_ValtanCompositionDraftTransaction(
				[&](string& message)
				{
					for (const auto& action : native->actions)
					{
						if (!m_pBalanceTool->Upsert_ValtanStageActionDraft(patternId, stageId, action, message))
						{
							return false;
						}
					}

					return true;
				},
				status);
			const auto& first = native->actions.front();

			return Select_PastedOccurrence(
				patternId,
				stageId,
				status,
				applied,
				DETAIL_OWNER::GAMEPLAY_STAGE,
				stageId + "/action/" + first.strKind + "/" + first.strTargetId + "/" + first.strTrigger);
		}

		if (native->summon)
		{
			VALTAN_COMBAT_OBJECT_EFFECT_VIEW created;
			const bool applied = m_pBalanceTool->Clone_ValtanSummonDraft(
				patternId,
				stageId,
				*native->summon,
				native->sourceRevision,
				duplicate ? native->summon->iFirstSpawnOffsetMs : localStart,
				created,
				status);

			return Select_PastedOccurrence(
				patternId,
				stageId,
				status,
				applied,
				DETAIL_OWNER::COMBAT_OBJECT,
				created.strCombatObjectArchetypeId);
		}
	}

	const auto effects = std::dynamic_pointer_cast<const COMPOSITION_EFFECT_TRANSFER>(transfer);

	if (!effects || effects->items.empty() || effects->items.size() > 128u)
	{
		status = "This resource has no supported Valtan transfer adapter.";
		return false;
	}

	const bool v1 = effects->items.front().resourceKind == "V1_EFFECT";
	vector<VALTAN_PRODUCT_EFFECT_CUE_VIEW> cues;
	vector<EFFECT_V2_BINDING> bindings;

	for (const auto& item : effects->items)
	{
		if (!item.followOwner)
		{
			status = "Fixed/world snapshot anchors require their original owner; paste was preserved.";
			return false;
		}

		if (item.resourceId.empty() || !item.bone.empty() || item.fitToDuration || item.loopToDuration ||
			(item.resourceKind != "V1_EFFECT" && item.resourceKind != "LEAF" && item.resourceKind != "GROUP") ||
			v1 != (item.resourceKind == "V1_EFFECT"))
		{
			status =
				"Paste accepts one homogeneous V1 or V2 root Effect batch; bone, fit, loop and mixed owners need their typed editors.";
			return false;
		}

		const uint64_t at = uint64_t(localStart) + item.startMs;

		if (at >= stage->iDurationMs || at + item.durationMs > 600000u)
		{
			status = "Each Effect must start inside the destination Stage and end within 600000 ms.";
			return false;
		}

		if (v1)
		{
			if (!item.inheritOwnerRotation)
			{
				status = "Valtan V1 cue rotation follows its root; world rotation cannot be discarded.";
				return false;
			}

			VALTAN_PRODUCT_EFFECT_CUE_VIEW cue;
			cue.bUsesStageClock = true;
			cue.iStageOffsetMs = static_cast<uint32_t>(at);
			cue.strPatternId = patternId;
			cue.strStageId = stageId;
			cue.strActionId = stage->strActionId;
			cue.strBindingId = BuildNextCompositionEffectCueId(pattern, *stage);
			cue.strOccurrenceId = cue.strBindingId + ".occurrence.01";
			cue.strEffectAssetId = item.resourceId;
			cue.strAnchorSlotId = "root";
			cue.eFollowPolicy = item.followOwner ? EFFECT_FOLLOW_POLICY::FOLLOW : EFFECT_FOLLOW_POLICY::SNAPSHOT;
			cue.strFollowPolicy = item.followOwner ? "follow" : "snapshot";
			cue.strRepeatPolicy = "once";
			cue.eScalePolicy = VALTAN_PATTERN_EFFECT_SCALE_POLICY::OWNER_RELATIVE;
			cue.strScalePolicy = "OWNER_RELATIVE";
			cue.bHasExplicitScalePolicy = true;
			cue.bHasSourceEnd = item.durationMs != 0u;
			cue.iSourceStartMs = cue.iStageOffsetMs;
			cue.iSourceEndMs = cue.bHasSourceEnd ? cue.iStageOffsetMs + item.durationMs : 0u;
			cue.eStopPolicy = cue.bHasSourceEnd ? EFFECT_STOP_POLICY::CUE_END : EFFECT_STOP_POLICY::NATURAL;
			cue.strStopPolicy = cue.bHasSourceEnd ? "cue_end" : "natural";
			cue.iStageDurationMs = stage->iDurationMs;
			cue.LocalTransform.vPosition = {item.position[0], item.position[1], item.position[2]};
			cue.LocalTransform.vRotationDegrees = {
				item.rotationDegrees[0],
				item.rotationDegrees[1],
				item.rotationDegrees[2]};
			cue.LocalTransform.vScale = {item.scale[0], item.scale[1], item.scale[2]};
			stage->ProductCues.push_back(cue);
			cues.push_back(std::move(cue));
		}
		else
		{
			if (item.durationMs)
			{
				status =
					"Valtan V2 bindings use natural/Stage/clip stop policies; an explicit copied duration cannot be discarded.";
				return false;
			}

			EFFECT_V2_BINDING cue;
			cue.eResourceKind =
				item.resourceKind == "GROUP" ? EFFECT_V2_RESOURCE_KIND::GROUP : EFFECT_V2_RESOURCE_KIND::LEAF;
			cue.strResourceId = item.resourceId;
			cue.strPatternId = patternId;
			cue.strStageId = stageId;
			cue.strActionId = stage->strActionId;
			cue.eClockBasis = EFFECT_V2_CLOCK_BASIS::STAGE;
			cue.iStartMs = static_cast<uint32_t>(at);
			cue.strAnchorSlotId = "b_effectroot";
			cue.eFollowPolicy =
				item.followOwner ? EFFECT_V2_FOLLOW_POLICY::FOLLOW_SLOT : EFFECT_V2_FOLLOW_POLICY::SNAPSHOT_AT_START;
			cue.eRotationBasis =
				item.inheritOwnerRotation ? EFFECT_V2_ROTATION_BASIS::TARGET_YAW : EFFECT_V2_ROTATION_BASIS::WORLD;
			cue.eStopPolicy = EFFECT_V2_STOP_POLICY::NATURAL;
			cue.LocalTransform.vTranslation = {item.position[0], item.position[1], item.position[2]};
			cue.LocalTransform.vRotation = {item.rotationDegrees[0], item.rotationDegrees[1], item.rotationDegrees[2]};
			cue.LocalTransform.vScale = {item.scale[0], item.scale[1], item.scale[2]};
			bindings.push_back(cue);
		}
	}

	if (v1)
	{
		const bool applied = m_pBalanceTool->Apply_ValtanCompositionDraftTransaction(
			[&](string& message)
			{
				for (const auto& cue : cues)
				{
					if (!m_pBalanceTool->Add_ValtanStageEffectCue(patternId, stageId, stage->strActionId, cue, message))
					{
						return false;
					}
				}

				return true;
			},
			status);

		return Select_PastedOccurrence(
			patternId,
			stageId,
			status,
			applied,
			DETAIL_OWNER::EFFECT,
			cues.back().strOccurrenceId);
	}

	vector<string> ids;

	if (!CEffectV2Catalog::Get().Stage_AppendBossValtanBindings(bindings, ids, status))
	{
		return false;
	}

	bindings.back().strBindingId = ids.back();

	return Select_PastedOccurrence(
		patternId,
		stageId,
		status,
		true,
		DETAIL_OWNER::EFFECT,
		BuildEffectV2BindingStableId(bindings.back()));
}

bool CValtanActionWorkbench::Stage_PastedStages(
	const ValtanWorkbenchDetail::VALTAN_STAGE_BATCH& stages,
	const string& patternId,
	const string& stageId,
	uint64_t insertionStart,
	VALTAN_PATTERN_SHAKE_CUE_DOCUMENT& candidateShakes,
	vector<TIMELINE_SELECTION>& createdSelection,
	string& diagnostic)
{
	string after = stageId;
	vector<EFFECT_V2_BINDING> effects;

	for (const auto& item : stages.items)
	{
		VALTAN_STAGE_VIEW created;

		if (!m_pBalanceTool->Insert_ValtanStageCopyAfter(patternId, after, item.stage, created, diagnostic))
		{
			return false;
		}

		after = created.strStageId;
		map<string, string> clips;

		for (size_t index = 0u; index < item.stage.ClipOccurrences.size(); ++index)
		{
			clips[item.stage.ClipOccurrences[index].strClipOccurrenceId] =
				created.ClipOccurrences[index].strClipOccurrenceId;
		}

		VALTAN_PATTERN_VIEW current;

		if (!m_pBalanceTool->Get_ValtanPatternDraft(patternId, current, diagnostic))
		{
			return false;
		}

		// 람다 사유: (1) 현재 읽기 사본에서 해당 행의 식별자 또는 표시 조건을 검사한다.
		const auto stagePosition = std::find_if(
			current.Stages.begin(),
			current.Stages.end(),
			[&](const auto& row)
			{
				return row.strStageId == created.strStageId;
			});

		if (!CValtanPatternShakeCueDocument::Append_StageCopyDraft(
				candidateShakes,
				item.shakes,
				item.stage,
				created,
				patternId,
				static_cast<uint32_t>(stagePosition - current.Stages.begin()),
				diagnostic))
		{
			return false;
		}

		for (const auto& cue : item.sounds)
		{
			const auto clip = clips.find(cue.strClipOccurrenceId);

			// 판단 1. clips의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
			if (clip == clips.end())
			{
				diagnostic = "A copied Sound references a missing source clip.";
				return false;
			}

			VALTAN_PATTERN_SOUND_CUE_ROW_ID row;

			if (!m_pAnimationTool->Add_ValtanCompositionPatternSound(
					current,
					created,
					clip->second,
					cue.strSoundEvent,
					cue.iStartMs,
					cue.eRepeatPolicy,
					row,
					diagnostic,
					cue.bHasPlaybackOffset ? optional<uint32_t>{cue.iPlaybackOffsetMs} : nullopt,
					cue.bHasPlaybackDuration ? optional<uint32_t>{cue.iPlaybackDurationMs} : nullopt))
			{
				return false;
			}
		}

		// 판단 2. effects에 넣을 값은 item.effects의 각 항목에서 가져온다.
		for (auto cue : item.effects)
		{
			cue.strPatternId = patternId;
			cue.strStageId = created.strStageId;
			cue.strActionId = created.strActionId;

			if (cue.eClockBasis == EFFECT_V2_CLOCK_BASIS::CLIP_OCCURRENCE)
			{
				const auto clip = clips.find(cue.strClipOccurrenceId);

				// 판단 2-1. clips의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
				if (clip == clips.end())
				{
					diagnostic = "A copied Effect references a missing source clip.";
					return false;
				}

				cue.strClipOccurrenceId = clip->second;
			}

			// 판단 2-2. Stage_AppendBossValtanBindings도 diagnostic를 사용하므로 먼저 Validate_EffectV2BindingClock의 결과를
			// 확인한다. 이 경우에는 false를 반환한다.
			if (!Validate_EffectV2BindingClock(created, cue, diagnostic))
			{
				return false;
			}

			effects.push_back(std::move(cue));
		}

		createdSelection.push_back({patternId, created.strStageId, created.strStageId, DETAIL_OWNER::GAMEPLAY_STAGE});
	}

	vector<string> effectIds;

	if (!effects.empty() && !CEffectV2Catalog::Get().Stage_AppendBossValtanBindings(effects, effectIds, diagnostic))
	{
		return false;
	}

	if (stages.extras)
	{
		const int64_t at = static_cast<int64_t>(insertionStart) + int64_t(stages.extrasFirstMs) - stages.firstStageMs;

		if (at < 0 || at > 600000)
		{
			diagnostic = "The additional copied boxes fall outside the destination timeline.";
			return false;
		}

		VALTAN_PATTERN_VIEW current;

		if (!m_pBalanceTool->Get_ValtanPatternDraft(patternId, current, diagnostic))
		{
			return false;
		}

		uint64_t cursor = 0u;
		string target = after;

		for (const auto& candidate : current.Stages)
		{
			if (uint64_t(at) >= cursor && uint64_t(at) - cursor < candidate.iDurationMs)
			{
				target = candidate.strStageId;
				break;
			}

			cursor += candidate.iDurationMs;
		}

		if (!Apply_CompositionTransfer(stages.extras, patternId, target, static_cast<uint32_t>(at), false, diagnostic))
		{
			return false;
		}

		createdSelection.insert(createdSelection.end(), m_TimelineSelection.begin(), m_TimelineSelection.end());
	}

	return true;
}

bool CValtanActionWorkbench::Stage_PastedPresentationBoxes(PRESENTATION_PASTE_DRAFT& draft, string& diagnostic)
{
	const auto& patternId = draft.patternId;
	const auto& stageId = draft.stageId;

	// 판단 1. draft.animationItems에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (!draft.animationItems.empty())
	{
		CBalanceTool::PATTERN_STAGE_EDIT candidate;

		if (!m_pBalanceTool->Get_ValtanStageDraft(patternId, stageId, candidate, diagnostic))
		{
			return false;
		}

		if (!candidate.animationEditable)
		{
			diagnostic = "Animation batch append requires an editable finite destination Sequence.";
			return false;
		}

		uint32_t appendStart = 0u;

		if (!candidate.animationSlots.empty() && !ComputeExactAnimationWallMs(candidate, appendStart))
		{
			diagnostic = "Finish the destination Animation loop before appending a copied batch.";
			return false;
		}

		draft.animationBatchBase = int64_t(appendStart) - draft.animationItems.front()->offsetMs;
		uint64_t cursor = appendStart;

		// 판단 1-1. candidate.animationSlots에 넣을 값은 draft.animationItems의 각 항목에서 가져온다.
		for (const auto* item : draft.animationItems)
		{
			auto slot = *item->value.animation;

			// 판단 1-1-1. slot.playRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!slot.playMs || slot.repeatUntilStageEnd || !std::isfinite(slot.playRate) || slot.playRate <= 0.0)
			{
				diagnostic = "A copied Animation no longer has a finite clock.";
				return false;
			}

			slot.clipOccurrenceId = BuildNextCompositionSlotId(patternId, stageId, candidate.animationSlots);

			// 판단 1-1-2. 빈 배치 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
			if (slot.clipOccurrenceId.empty())
			{
				diagnostic = "No free copied Animation occurrence ID.";
				return false;
			}

			slot.mappingBasis = "PROJECT_AUTHORED";
			draft.copiedAnimations[draft.SourceKey(item->value, item->value.animation->clipOccurrenceId)] = {
				slot.clipOccurrenceId,
				static_cast<uint32_t>(cursor),
				*item->value.animation};
			cursor += static_cast<uint64_t>(std::llround(slot.playMs / slot.playRate));

			if (cursor > 600000u)
			{
				diagnostic = "Copied Animation Sequence exceeds 600000 ms.";
				return false;
			}

			candidate.animationSlots.push_back(slot);
			draft.nextSelection.push_back({patternId, stageId, slot.clipOccurrenceId, DETAIL_OWNER::ANIMATION});
		}

		uint64_t required = cursor;

		for (const auto& item : draft.batch.items)
		{
			if (item.value.animation)
			{
				continue;
			}

			const int64_t at = draft.MixedAnimationStart(item);

			if (at < 0 || at >= 600000)
			{
				diagnostic =
					"Copied boxes before the first Animation need room before its destination; the batch was preserved.";
				return false;
			}

			uint64_t end = uint64_t(at) + 1u;

			if (item.value.collider)
			{
				uint32_t first = 0u, last = 0u;

				// 판단 1-2. NormalizeAnimationSlotDraftClock도 diagnostic를 사용하므로 먼저
				// ResolveValtanColliderScheduleEndpoints의 결과를 확인한다. 이 경우에는 false를 반환한다.
				if (!ResolveValtanColliderScheduleEndpoints(*item.value.collider, first, last, diagnostic))
				{
					return false;
				}

				end += last - first;
			}

			required = (std::max)(required, end);
		}

		if (required > 600000u)
		{
			diagnostic = "Copied batch exceeds the Stage clock bound.";
			return false;
		}

		candidate.durationMs = (std::max)(candidate.durationMs, static_cast<uint32_t>(required));

		if (!NormalizeAnimationSlotDraftClock(candidate, true, diagnostic) ||
			!SetValtanStageDraftWithSoundDependencyAdmission(
				m_pAnimationTool,
				m_pBalanceTool,
				m_bPatternShakesReady ? &m_PatternShakes : nullptr,
				draft.pattern,
				draft.stage,
				candidate,
				diagnostic))
		{
			return false;
		}

		for (const auto* item : draft.animationItems)
		{
			for (const auto& source : item->value.animationSources)
			{
				if (!m_pBalanceTool->Set_ValtanStageSequenceDraft(
						patternId,
						stageId,
						source.iSourceActionId,
						source.iSequenceIndex,
						candidate,
						diagnostic))
				{
					return false;
				}
			}
		}
	}

	for (const auto& item : draft.batch.items)
	{
		if (item.value.animation)
		{
			continue;
		}

		const uint64_t at = draft.clockMs + item.offsetMs;
		uint64_t cursor = 0u;
		VALTAN_PATTERN_VIEW current;

		if (!m_pBalanceTool->Get_ValtanPatternDraft(patternId, current, diagnostic))
		{
			return false;
		}

		string targetId = stageId;

		if (draft.animationItems.empty())
		{
			const VALTAN_STAGE_VIEW* target = nullptr;

			for (const auto* candidate : draft.path)
			{
				if (at >= cursor && at - cursor < candidate->iDurationMs)
				{
					target = candidate;
					break;
				}

				cursor += candidate->iDurationMs;
			}

			// 판단 2. target의 멤버 strStageId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
			if (!target)
			{
				diagnostic = "The complete copied batch must start inside the destination Pattern timeline.";
				return false;
			}

			targetId = target->strStageId;
		}

		const auto targetStage = std::find_if(
			current.Stages.begin(),
			current.Stages.end(),
			// 람다 사유: (1) 현재 읽기 사본에서 해당 행의 식별자 또는 표시 조건을 검사한다.
			[&](const auto& candidate)
			{
				return candidate.strStageId == targetId;
			});

		// 판단 3. current.Stages의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (targetStage == current.Stages.end())
		{
			diagnostic = "A destination Stage no longer exists.";
			return false;
		}

		const uint32_t stageMs = draft.animationItems.empty() ? static_cast<uint32_t>(at - cursor)
															  : static_cast<uint32_t>(draft.MixedAnimationStart(item));
		const VALTAN_CLIP_OCCURRENCE_VIEW* clip = nullptr;
		uint64_t sourceMs = 0u, clipCursor = 0u;

		for (const auto& candidate : targetStage->ClipOccurrences)
		{
			if (stageMs >= clipCursor && stageMs - clipCursor < candidate.iAuthoringWallMs &&
				std::isfinite(candidate.fPlayRate) && candidate.fPlayRate > 0.f)
			{
				clip = &candidate;
				sourceMs = candidate.iSourceStartMs +
						   static_cast<uint64_t>(std::llround((stageMs - clipCursor) * double(candidate.fPlayRate)));
				break;
			}

			clipCursor += candidate.iAuthoringWallMs;
		}

		const auto& value = item.value;

		if (const auto* mapped = draft.Find_MappedAnimation(value))
		{
			const auto found = std::find_if(
				targetStage->ClipOccurrences.begin(),
				targetStage->ClipOccurrences.end(),
				// 람다 사유: (1) 현재 읽기 사본에서 해당 행의 식별자 또는 표시 조건을 검사한다.
				[&](const auto& candidate)
				{
					return candidate.strClipOccurrenceId == mapped->occurrenceId;
				});

			if (found == targetStage->ClipOccurrences.end())
			{
				diagnostic = "A copied cue lost its copied Animation identity.";
				return false;
			}

			clip = &*found;
			sourceMs = draft.OriginalSourceMs(value);
		}

		if (!value.collider && (!value.effect || !value.effect->bUsesStageClock) &&
			(!value.effectV2 || value.effectV2->eClockBasis != EFFECT_V2_CLOCK_BASIS::STAGE) &&
			(!clip || sourceMs > 600000u))
		{
			diagnostic = "Every copied clip-owned box needs an Animation at its destination time.";
			return false;
		}

		TIMELINE_SELECTION selected{patternId, targetStage->strStageId, {}, value.owner};

		if (value.collider)
		{
			CBalanceTool::PATTERN_STAGE_EDIT candidate;

			if (!m_pBalanceTool->Get_ValtanStageDraft(patternId, targetStage->strStageId, candidate, diagnostic) ||
				!BuildValtanColliderPasteDraft(*value.collider, stageMs, candidate, diagnostic) ||
				!m_pBalanceTool->Set_ValtanStageDraft(patternId, targetStage->strStageId, candidate, diagnostic))
			{
				return false;
			}

			selected.strStableId = targetStage->strStageId + "/collider";
		}
		else if (value.effect)
		{
			auto cue = *value.effect;
			cue.iPlaybackOffsetMs = ResolveEffectPlaybackOffsetMs(cue);
			cue.bHasPlaybackOffset = true;
			cue.strPatternId = patternId;
			cue.strStageId = targetStage->strStageId;
			cue.strActionId = targetStage->strActionId;
			cue.strClipOccurrenceId = cue.bUsesStageClock ? string{} : clip->strClipOccurrenceId;
			cue.iStageDurationMs = targetStage->iDurationMs;

			const uint64_t effectStartMs = cue.bUsesStageClock ? stageMs : sourceMs;
			const double effectRate = cue.bUsesStageClock ? 1.0 : double(clip->fPlayRate);

			if (cue.bUsesStageClock)
			{
				cue.iStageOffsetMs = stageMs;
			}

			cue.strBindingId = BuildNextCompositionEffectCueId(current, *targetStage);

			// 판단 4. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
			if (cue.strBindingId.empty())
			{
				diagnostic = "No free destination Effect invocation ID.";
				return false;
			}

			cue.strOccurrenceId = cue.strBindingId + ".occurrence.01";
			cue.iSourceStartMs = static_cast<uint32_t>(effectStartMs);

			if (cue.bHasSourceEnd)
			{
				const uint64_t endMs =
					effectStartMs + static_cast<uint64_t>(std::llround(item.effectDurationWallMs * effectRate));

				if (endMs <= effectStartMs || endMs > 600000u)
				{
					diagnostic = "A copied Effect end exceeds its destination source clock.";
					return false;
				}

				cue.iSourceEndMs = static_cast<uint32_t>(endMs);
			}

			if (!ValidateValtanEffectInvocationClock(m_pAnimationTool, *targetStage, cue, diagnostic) ||
				!m_pBalanceTool->Add_ValtanStageEffectCue(
					patternId,
					targetStage->strStageId,
					targetStage->strActionId,
					cue,
					diagnostic))
			{
				return false;
			}

			selected.strStableId = cue.strOccurrenceId;
		}
		else if (value.sound)
		{
			const auto& cue = *value.sound;
			VALTAN_PATTERN_SOUND_CUE_ROW_ID created;

			if (!m_pAnimationTool->Add_ValtanCompositionPatternSound(
					current,
					*targetStage,
					clip->strClipOccurrenceId,
					cue.strSoundEvent,
					static_cast<uint32_t>(sourceMs),
					cue.eRepeatPolicy,
					created,
					diagnostic,
					cue.bHasPlaybackOffset ? optional<uint32_t>{cue.iPlaybackOffsetMs} : nullopt,
					cue.bHasPlaybackDuration ? optional<uint32_t>{cue.iPlaybackDurationMs} : nullopt))
			{
				return false;
			}

			selected.strStableId = created.strOccurrenceId;
		}
		else if (value.effectV2)
		{
			auto cue = *value.effectV2;
			cue.strPatternId = patternId;
			cue.strStageId = targetStage->strStageId;
			cue.strActionId = targetStage->strActionId;
			cue.iStartMs = cue.eClockBasis == EFFECT_V2_CLOCK_BASIS::STAGE ? stageMs : static_cast<uint32_t>(sourceMs);

			if (cue.eClockBasis == EFFECT_V2_CLOCK_BASIS::CLIP_OCCURRENCE)
			{
				cue.strClipOccurrenceId = clip->strClipOccurrenceId;
			}

			// 판단 5. Stage_AppendBossValtanBindings도 diagnostic를 사용하므로 먼저 Validate_EffectV2BindingClock의 결과를
			// 확인한다. 이 경우에는 false를 반환한다.
			if (!Validate_EffectV2BindingClock(*targetStage, cue, diagnostic))
			{
				return false;
			}

			draft.v2SelectionIndexes.push_back(draft.nextSelection.size());
			draft.v2Bindings.push_back(std::move(cue));
		}
		else
		{
			diagnostic = "The clipboard contains an unsupported group owner.";
			return false;
		}

		draft.nextSelection.push_back(std::move(selected));
	}

	// 판단 6. 마지막에 V2 후보 하나를 commit한다. 실패하면 바깥의 Balance·Sound transaction을 rollback해
	// 일부 소유 도구에만 붙여넣기가 남지 않게 한다.
	if (!draft.v2Bindings.empty())
	{
		return CEffectV2Catalog::Get().Stage_AppendBossValtanBindings(draft.v2Bindings, draft.v2Ids, diagnostic);
	}

	return true;
}

bool CValtanActionWorkbench::Select_PastedOccurrence(
	const string& patternId, const string& stageId, string& status, bool success, DETAIL_OWNER owner, const string& id)
{
	if (!success)
	{
		return false;
	}

	m_strSelectedPatternId = patternId;
	m_strSelectedStageId = stageId;
	m_strSelectedStableId = id;
	m_eDetailOwner = owner;
	m_strEffectEditIdentity.clear();
	Invalidate_EffectivePatternCache();
	Invalidate_TimelineCache();
	status = "Pasted a new occurrence into the draft. Save commits it through the existing typed owners.";

	return true;
}

// 자원 추가 요청을 현재 조합 트랙과 선택 위치에 맞는 항목으로 반영한다.
bool CValtanActionWorkbench::Apply_CompositionResourceAppend(const PENDING_RESOURCE_APPEND& command, string& status)
{
	HISTORY_SCOPE history(*this);

	if (command.strPatternId != m_strSelectedPatternId)
	{
		status = "The selected Pattern changed before append; the queued append was canceled without changing a draft.";
		return false;
	}

	if (!Can_AppendCompositionAnimationResource(command.Resource, true, status))
	{
		return false;
	}

	VALTAN_PATTERN_VIEW pattern;

	// 판단 1. pattern.Stages에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
	if (!m_pBalanceTool->Get_ValtanPatternDraft(command.strPatternId, pattern, status) || pattern.Stages.empty())
	{
		return false;
	}

	const auto endStageId = pattern.Stages.back().strStageId;
	const bool asNewStage = pattern.bManualServerTest;
	string stageId;
	string occurrenceId;

	if (!m_pBalanceTool->Append_ValtanAnimationClip(
			command.strPatternId,
			endStageId,
			command.Resource.strRuntimeClip,
			command.Resource.iDurationMs,
			asNewStage,
			pattern,
			stageId,
			occurrenceId,
			status))
	{
		return false;
	}

	m_EffectivePatternCache = std::move(pattern);
	m_strEffectivePatternCachePatternId = command.strPatternId;
	m_strEffectivePatternCacheCanonicalRevision = m_strPinnedCanonicalSourceRevision;
	m_iEffectivePatternCacheDraftGeneration = m_pBalanceTool->Get_ValtanDraftGeneration();
	m_bEffectivePatternCacheReady = true;
	m_bCompositionResourceDraftReady = true;
	m_bAuthoringDraftDirty = true;
	m_strSelectedPatternId = command.strPatternId;
	m_strSelectedStageId = stageId;
	m_strSelectedStableId = occurrenceId;
	m_eDetailOwner = DETAIL_OWNER::ANIMATION;
	m_TimelineSelection.clear();

	if (asNewStage)
	{
		m_TimelineSelection.push_back({command.strPatternId, stageId, stageId, DETAIL_OWNER::GAMEPLAY_STAGE});
	}

	m_TimelineSelection.push_back({command.strPatternId, stageId, occurrenceId, DETAIL_OWNER::ANIMATION});
	m_BossPatternOutcomeOverrides.clear();
	++m_iBossPatternRouteGeneration;
	m_strEffectEditIdentity.clear();
	Invalidate_TimelineCache();
	status =
		asNewStage
			? "Appended Animation at the Pattern end. Earlier/Later moves its selected Stage and clip together. Save when ready."
			: "Appended Animation after the final clip in the existing final Stage. Gameplay topology is preserved. Save when ready.";
	Refresh_PatternLocalPreviewAfterMutation(&m_EffectivePatternCache, status);
	m_strStatus = status;

	return true;
}
NS_END
