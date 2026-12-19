// 발탄 카메라 흔들림 cue를 패턴·애니메이션과 대조하고 Stage·clip 편집 및 저장 후보 생성을 처리한다.

#include "ValtanPatternShakeCueDocument.h"
#include "Client_StdDefines.h"
#include "Loading_BossValtanAnimationBinding.h"
#include "DataJson.h"
#include "EncounterPatternReference.h"
#include "ProjectDataRoot.h"
#include "ValtanPatternTree.h"
#include <cctype>

NS_BEGIN(ValtanPatternShakeCueDocumentDetail)
constexpr string_view SCHEMA = "lostark.valtan-pattern-shake-cues";
constexpr uint32_t FORMAT_VERSION = 1u;
constexpr string_view OWNER_ARCHETYPE_ID = "BOSS_VALTAN";
constexpr size_t MAX_CUE_COUNT = 1024u;

// 호출 위치 · CValtanPatternShakeCueDocument::Parse_Text
// 흔들림 큐 JSON의 속성이 기대 목록과 정확히 일치하는지 확인한다.
bool_t Is_ExactObject(const DATA_JSON_VALUE& Value, const initializer_list<const char_t*> Keys)
{
	if (!Value.Is_Object() || Value.Get_Object().size() != Keys.size())
	{
		return false;
	}

	return std::all_of(
		Keys.begin(),
		Keys.end(),
		[&Value](const char_t* pKey)
		{
			return nullptr != Value.Find(pKey);
		});
}

// 대표 호출 위치 · ValtanPatternShakeCueDocumentDetail::Read_String
// 흔들림 큐·클립 occurrence의 저장 식별자가 허용 문자·길이 조건을 지키는지 검사한다.
bool_t Is_StableId(const string_view Value)
{
	return !Value.empty() && Value.size() <= 160u &&
		   std::all_of(
			   Value.begin(),
			   Value.end(),
			   [](const char_t Character)
			   {
				   const unsigned char Value = static_cast<unsigned char>(Character);

				   return 0 != std::isalnum(Value) || Character == '_' || Character == '-' || Character == '.';
			   });
}

// 호출 위치 · CValtanPatternShakeCueDocument::Parse_Text
// 흔들림 큐의 문자열 속성을 타입 확인 후 출력값으로 읽는다.
bool_t Read_String(const DATA_JSON_VALUE& Parent, const char_t* pKey, string& strOutValue)
{
	const DATA_JSON_VALUE* pValue = Parent.Find(pKey);

	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 pValue의 JSON 형식을 먼저 확인한다.
	if (nullptr == pValue || !pValue->Is_String() || !Is_StableId(pValue->Get_String()))
	{
		return false;
	}

	strOutValue = pValue->Get_String();

	return true;
}

// 호출 위치 · CValtanPatternShakeCueDocument::Parse_Text
// 시간이나 순번을 표현할 숫자 필드가 부호 없는 정수로 표현 가능한지 검사해 읽는다.
bool_t Read_Unsigned(const DATA_JSON_VALUE& Parent, const char_t* pKey, const uint32_t iMaximum, uint32_t& iOutValue)
{
	const DATA_JSON_VALUE* pValue = Parent.Find(pKey);

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 pValue의 JSON 형식을 먼저 확인한다.
	if (nullptr == pValue || !pValue->Is_Number())
	{
		return false;
	}

	const double Number = pValue->Get_Number();

	// 판단 2. Number가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(Number) || Number < 0.0 || Number > static_cast<double>(iMaximum) ||
		std::floor(Number) != Number)
	{
		return false;
	}

	iOutValue = static_cast<uint32_t>(Number);

	return true;
}

// 호출 위치 · CValtanPatternShakeCueDocument::Parse_Text
// 문서의 반복 정책 이름을 흔들림 큐의 실행 정책으로 해석한다.
bool_t Read_RepeatPolicy(const DATA_JSON_VALUE& Parent, VALTAN_PATTERN_SHAKE_REPEAT_POLICY& eOutPolicy)
{
	const DATA_JSON_VALUE* pValue = Parent.Find("repeatPolicy");

	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 pValue의 JSON 형식을 먼저 확인한다.
	if (nullptr == pValue || !pValue->Is_String())
	{
		return false;
	}

	if ("once" == pValue->Get_String())
	{
		eOutPolicy = VALTAN_PATTERN_SHAKE_REPEAT_POLICY::ONCE;
	}
	else if ("each_loop" == pValue->Get_String())
	{
		eOutPolicy = VALTAN_PATTERN_SHAKE_REPEAT_POLICY::EACH_LOOP;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 위치 · CValtanPatternShakeCueDocument::Load_Source
// 흔들림 큐가 연결될 발탄 패턴·단계를 기준 전투 문서에서 읽는다.
bool_t Load_EncounterReference(CEncounterPatternReference& OutEncounter, string& strOutStatus)
{
	return OutEncounter.Load(
		CProjectDataRoot::Resolve(std::filesystem::path(L"Encounters") / L"Valtan" / L"ValtanEncounter.json"),
		strOutStatus);
}

// 호출 위치 · CValtanPatternShakeCueDocument::Load_Source
// 흔들림 큐의 클립 참조를 해석하는 데 쓸 애니메이션 바인딩을 읽는다.
bool_t Load_AnimationBindings(BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& OutBindings, string& strOutStatus)
{
	const std::filesystem::path Path = CValtanPatternAnimationBindingDocument::Resolve_Path("Valtan");
	ifstream Input(Path, std::ios::binary);

	if (Path.empty() || !Input)
	{
		strOutStatus = "Missing Valtan pattern animation binding document: " + Path.string();
		return false;
	}

	const string Text{std::istreambuf_iterator<char>(Input), std::istreambuf_iterator<char>()};
	BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT Staged;

	if (!CValtanPatternAnimationBindingDocument::Parse_Text(Text, Staged, strOutStatus))
	{
		return false;
	}

	vector<string> DeclaredClips;

	// 판단 1. DeclaredClips에 넣을 값은 Staged.Bindings의 각 항목에서 가져온다.
	for (const BOSS_PATTERN_ANIMATION_BINDING& Binding : Staged.Bindings)
	{
		// 판단 1-1. DeclaredClips에 넣을 값은 Binding.Clips의 각 항목에서 가져온다.
		for (const BOSS_PATTERN_ANIMATION_CLIP& Clip : Binding.Clips)
		{
			DeclaredClips.push_back(Clip.strClipName);
		}
	}

	if (!CValtanPatternAnimationBindingDocument::Validate(Staged, OWNER_ARCHETYPE_ID, DeclaredClips, strOutStatus))
	{
		return false;
	}

	OutBindings = std::move(Staged);

	return true;
}

// 호출 위치 · CValtanPatternShakeCueDocument::Parse_Text
// Document.Bindings에서 strActionId 값이 ActionId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const BOSS_PATTERN_ANIMATION_BINDING* Find_ActionBinding(
	const BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& Document, const string_view ActionId)
{
	const auto Found = std::find_if(
		Document.Bindings.begin(),
		Document.Bindings.end(),
		[ActionId](const BOSS_PATTERN_ANIMATION_BINDING& Binding)
		{
			return Binding.strActionId == ActionId;
		});

	return Document.Bindings.end() == Found ? nullptr : &*Found;
}

// 호출 위치 · CValtanPatternShakeCueDocument::Parse_Text
// Binding.Clips에서 strClipOccurrenceId 값이 ClipOccurrenceId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const BOSS_PATTERN_ANIMATION_CLIP* Find_ClipOccurrence(
	const BOSS_PATTERN_ANIMATION_BINDING& Binding, const string_view ClipOccurrenceId)
{
	const auto Found = std::find_if(
		Binding.Clips.begin(),
		Binding.Clips.end(),
		[ClipOccurrenceId](const BOSS_PATTERN_ANIMATION_CLIP& Clip)
		{
			return Clip.strClipOccurrenceId == ClipOccurrenceId;
		});

	return Binding.Clips.end() == Found ? nullptr : &*Found;
}
NS_END

using namespace ValtanPatternShakeCueDocumentDetail;

NS_BEGIN(Client)
// 호출 위치 · CValtanPatternShakeCueDocument::Load_Source
// CProjectDataRoot::Resolve에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
std::filesystem::path CValtanPatternShakeCueDocument::Resolve_Path()
{
	return CProjectDataRoot::Resolve(
		std::filesystem::path(L"Animation") / L"Authored" / L"Valtan" / L"Valtan.patternshakecues.json");
}

// 호출 위치 · CValtanPatternShakeCueDocument::Load_Source
// 흔들림 큐 문서의 텍스트를 해석하고 클립·시간·반복 정책을 검사한다.
bool_t CValtanPatternShakeCueDocument::Parse_Text(
	const string_view Text,
	const CEncounterPatternReference& Encounter,
	const BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& AnimationBindings,
	VALTAN_PATTERN_SHAKE_CUE_DOCUMENT& InOutDocument,
	string& strOutStatus)
{
	// 판단 1. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (!Encounter.Is_Ready() || Encounter.Get_BossArchetypeId() != OWNER_ARCHETYPE_ID ||
		AnimationBindings.strBossArchetypeId != OWNER_ARCHETYPE_ID)
	{
		strOutStatus = "Valtan pattern Shake cues require the validated Valtan encounter.";
		return false;
	}

	DATA_JSON_VALUE Root;
	string ParseError;
	DATA_JSON_PARSE_LIMITS Limits{};
	Limits.iMaximumBytes = 512u * 1024u;
	Limits.iMaximumDepth = 8u;
	Limits.iMaximumValues = 8192u;

	// 판단 2. Read_Unsigned도 Root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(Text, Root, ParseError, Limits) ||
		!Is_ExactObject(Root, {"schema", "formatVersion", "ownerArchetypeId", "cues"}))
	{
		strOutStatus = "Valtan pattern Shake cue JSON is malformed: " + ParseError;
		return false;
	}

	const DATA_JSON_VALUE* pSchema = Root.Find("schema");
	const DATA_JSON_VALUE* pOwner = Root.Find("ownerArchetypeId");
	const DATA_JSON_VALUE* pCues = Root.Find("cues");
	uint32_t iFormatVersion = 0u;

	// 판단 3. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (nullptr == pSchema || !pSchema->Is_String() || pSchema->Get_String() != SCHEMA ||
		!Read_Unsigned(Root, "formatVersion", FORMAT_VERSION, iFormatVersion) || iFormatVersion != FORMAT_VERSION ||
		nullptr == pOwner || !pOwner->Is_String() || pOwner->Get_String() != OWNER_ARCHETYPE_ID ||
		pOwner->Get_String() != Encounter.Get_BossArchetypeId() || nullptr == pCues || !pCues->Is_Array() ||
		pCues->Get_Array().size() > MAX_CUE_COUNT)
	{
		strOutStatus = "Valtan pattern Shake cue header is invalid.";
		return false;
	}

	VALTAN_PATTERN_SHAKE_CUE_DOCUMENT Staged;
	Staged.iFormatVersion = iFormatVersion;
	Staged.strOwnerArchetypeId = pOwner->Get_String();
	Staged.Cues.reserve(pCues->Get_Array().size());
	unordered_set<string> BindingIds;
	unordered_set<string> OccurrenceIds;
	unordered_set<string> ActionClipOccurrenceTuples;
	size_t iSkippedUnimplementedPatternCount = 0u;
	size_t iSkippedSuppressedAnimationCount = 0u;

	// 판단 4. pCues->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& CueValue : pCues->Get_Array())
	{
		if (!Is_ExactObject(
				CueValue,
				{"bindingId",
				 "occurrenceId",
				 "patternId",
				 "stageId",
				 "actionId",
				 "clipOccurrenceId",
				 "shake",
				 "repeatPolicy",
				 "startMs"}))
		{
			strOutStatus = "Valtan pattern Shake cue has unexpected properties.";
			return false;
		}

		VALTAN_PATTERN_SHAKE_CUE Cue;

		// 예외 1. 바인딩·발생·패턴·단계·행동·클립 발생 ID를 읽어 어느 클립의 흔들림인지 식별한다.
		// 예외 2. 반복 정책과 시작 ms가 허용 범위여야 하고 바인딩과 발생 키는 각각 유일해야 한다. 하나라도 어긋나면 카메라
		// 흔들림 큐를 거절한다.
		if (!Read_String(CueValue, "bindingId", Cue.strBindingId) ||
			!Read_String(CueValue, "occurrenceId", Cue.strOccurrenceId) ||
			!Read_String(CueValue, "patternId", Cue.strPatternId) ||
			!Read_String(CueValue, "stageId", Cue.strStageId) || !Read_String(CueValue, "actionId", Cue.strActionId) ||
			!Read_String(CueValue, "clipOccurrenceId", Cue.strClipOccurrenceId) ||
			!Read_RepeatPolicy(CueValue, Cue.eRepeatPolicy) ||
			!Read_Unsigned(CueValue, "startMs", CEncounterPatternReference::MAX_STAGE_DURATION_MS, Cue.iStartMs) ||
			!BindingIds.insert(Cue.strBindingId).second || !OccurrenceIds.insert(Cue.strOccurrenceId).second)
		{
			strOutStatus = "Valtan pattern Shake cue identity or policy is invalid.";
			return false;
		}

		const DATA_JSON_VALUE* pShake = CueValue.Find("shake");
		string ShakeStatus;

		// 판단 4-2. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 pShake의 JSON 형식을 먼저 확인한다.
		if (nullptr == pShake || !pShake->Is_String() ||
			!CCameraShakeService::Parse_PayloadSpec(pShake->Get_String(), Cue.Spec, ShakeStatus))
		{
			strOutStatus = "Valtan pattern Shake cue spec is invalid: " + Cue.strBindingId + " (" + ShakeStatus + ")";
			return false;
		}

		Cue.strPayload = pShake->Get_String();

		/* Only an explicitly suppressed, known action (NONE + []) can leave a
		stale sound occurrence behind. Typos/unknown actions and broken active
		clip joins remain corrupt data and must preserve the previous document. */
		const BOSS_PATTERN_ANIMATION_BINDING* pAnimationBinding =
			Find_ActionBinding(AnimationBindings, Cue.strActionId);

		// 판단 4-3. pAnimationBinding의 멤버 bSuppressAnimation에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == pAnimationBinding)
		{
			strOutStatus = "Valtan pattern Shake cue action has no animation binding: " + Cue.strActionId;
			return false;
		}

		const bool_t isSuppressedAnimation = pAnimationBinding->bSuppressAnimation && pAnimationBinding->Clips.empty();

		if (pAnimationBinding->bSuppressAnimation && !pAnimationBinding->Clips.empty())
		{
			strOutStatus = "Valtan suppressed animation binding unexpectedly declares clips: " + Cue.strActionId;
			return false;
		}

		// Explicit NONE retires the entire animation tuple: its old encounter
		// stage can also have been removed (sequence.four.step-02).
		if (isSuppressedAnimation)
		{
			++iSkippedSuppressedAnimationCount;
			Staged.PreservedCues.push_back(std::move(Cue));
			continue;
		}

		const BOSS_PATTERN_ANIMATION_CLIP* pAnimationClip =
			Find_ClipOccurrence(*pAnimationBinding, Cue.strClipOccurrenceId);

		if (nullptr == pAnimationClip)
		{
			strOutStatus =
				"Valtan pattern Shake cue clip occurrence is not owned by its action: " + Cue.strOccurrenceId;
			return false;
		}

		if (VALTAN_PATTERN_SHAKE_REPEAT_POLICY::EACH_LOOP == Cue.eRepeatPolicy && !pAnimationClip->bLoop)
		{
			strOutStatus = "Valtan pattern Shake each_loop cue references a non-loop clip: " + Cue.strOccurrenceId;
			return false;
		}

		/* A pattern authored at the animation/sound-cue layer but not yet wired into
		Data/Encounters/Valtan/ValtanEncounter.json (real Server hit shape/damage/motion
		not authored yet -- e.g. VALTAN_ARENA_BREAK_33/_84) is not a corrupt document,
		just content that has not reached that layer yet. Skip only this cue instead of
		fail-closing every other real cue in the same document. */
		const ENCOUNTER_PATTERN_REFERENCE* pPattern = Encounter.Find_Pattern(Cue.strPatternId);

		if (nullptr == pPattern)
		{
			OutputDebugStringA(("[Client][Valtan] pattern Shake cue skipped -- "
								"pattern not yet in Encounter: " +
								Cue.strPatternId + "\n")
								   .c_str());
			++iSkippedUnimplementedPatternCount;
			Staged.PreservedCues.push_back(std::move(Cue));
			continue;
		}

		const auto Stage = std::find_if(
			pPattern->stages.begin(),
			pPattern->stages.end(),
			[&Cue](const ENCOUNTER_STAGE_REFERENCE& Value)
			{
				return Value.stageId == Cue.strStageId;
			});

		if (pPattern->stages.end() == Stage || Stage->actionId != Cue.strActionId || 0u == Stage->iDurationMs)
		{
			strOutStatus = "Valtan pattern Shake cue encounter tuple is invalid: " + Cue.strBindingId;
			return false;
		}

		Cue.iStageIndex = static_cast<uint32_t>(Stage - pPattern->stages.begin());
		Cue.iStageDurationMs = Stage->iDurationMs;

		const uint64_t iSegmentEndMs =
			static_cast<uint64_t>(pAnimationClip->iSourceStartMs) + static_cast<uint64_t>(pAnimationClip->iPlayMs);

		if (Cue.iStartMs < pAnimationClip->iSourceStartMs ||
			(0u != pAnimationClip->iPlayMs && Cue.iStartMs >= iSegmentEndMs))
		{
			strOutStatus = "Valtan pattern Shake cue source window is outside its clip segment: " + Cue.strOccurrenceId;
			return false;
		}

		const string Tuple = Cue.strActionId + "\n" + Cue.strClipOccurrenceId + "\n" + Cue.strOccurrenceId;

		if (!ActionClipOccurrenceTuples.insert(Tuple).second)
		{
			strOutStatus = "Duplicate Valtan action/clip/Shake cue occurrence tuple.";
			return false;
		}

		Staged.Cues.push_back(std::move(Cue));
	}

	std::sort(
		Staged.Cues.begin(),
		Staged.Cues.end(),
		[](const VALTAN_PATTERN_SHAKE_CUE& Left, const VALTAN_PATTERN_SHAKE_CUE& Right)
		{
			return std::tie(Left.strActionId, Left.strClipOccurrenceId, Left.iStartMs, Left.strOccurrenceId) <
				   std::tie(Right.strActionId, Right.strClipOccurrenceId, Right.iStartMs, Right.strOccurrenceId);
		});
	Staged.strSourceBytes = string(Text);
	InOutDocument = std::move(Staged);
	strOutStatus = "Parsed " + std::to_string(InOutDocument.Cues.size()) +
				   " clip-occurrence-qualified Valtan pattern Shake cue(s), skipped " +
				   std::to_string(iSkippedUnimplementedPatternCount) + " not-yet-implemented-pattern cue(s), " +
				   std::to_string(iSkippedSuppressedAnimationCount) + " explicitly suppressed-animation cue(s).";

	return true;
}

// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Reload_Canonical
// 흔들림 큐 원본 파일을 읽어 편집·검증 기준을 준비한다.
bool_t CValtanPatternShakeCueDocument::Load_Source(
	VALTAN_PATTERN_SHAKE_CUE_DOCUMENT& InOutDocument, string& strOutStatus)
{
	CEncounterPatternReference Encounter;

	// 판단 1. Parse_Text도 Encounter를 사용하므로 먼저 Load_EncounterReference의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Load_EncounterReference(Encounter, strOutStatus))
	{
		return false;
	}

	const std::filesystem::path Path = Resolve_Path();
	ifstream Input(Path, std::ios::binary);

	if (Path.empty() || !Input)
	{
		strOutStatus = "Missing Valtan pattern Shake cue document: " + Path.string();
		return false;
	}

	const string Text{std::istreambuf_iterator<char>(Input), std::istreambuf_iterator<char>()};
	BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT AnimationBindings;

	if (!Load_AnimationBindings(AnimationBindings, strOutStatus))
	{
		return false;
	}

	VALTAN_PATTERN_SHAKE_CUE_DOCUMENT Staged;

	if (!Parse_Text(Text, Encounter, AnimationBindings, Staged, strOutStatus))
	{
		return false;
	}

	InOutDocument = std::move(Staged);

	return true;
}
NS_END

NS_BEGIN(ValtanPatternShakeCueDocumentDetail)
// 대표 호출 위치 · CValtanPatternShakeCueDocument::Accept_Save
// 소유 보스와 포맷·큐 개수가 유효한 초안만 원본 JSON으로 직렬화한다.
bool SerializeShakeDraft(const Client::VALTAN_PATTERN_SHAKE_CUE_DOCUMENT& document, string& candidate, string& status)
{
	if (document.strOwnerArchetypeId != OWNER_ARCHETYPE_ID || document.iFormatVersion != FORMAT_VERSION ||
		document.Cues.size() + document.PreservedCues.size() > MAX_CUE_COUNT)
	{
		status = "Camera Shake draft header or count is invalid.";
		return false;
	}

	unordered_set<string> bindings, occurrences;
	ostringstream out;
	out << "{\n  \"schema\": \"lostark.valtan-pattern-shake-cues\",\n  \"formatVersion\": 1,\n  \"ownerArchetypeId\": \"BOSS_VALTAN\",\n  \"cues\": [";
	bool first = true;

	// 판단 1. {&document.Cues, &document.PreservedCues}의 각 rows를 순서대로 출력에 기록한다. 이 순서가 직렬화된 목록의 항목 순서가 된다.
	for (const auto* rows : {&document.Cues, &document.PreservedCues})
	{
		for (const auto& cue : *rows)
		{
			Client::CAMERA_SHAKE_SPEC spec;

			// 판단 1-1. bindings의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (!Is_StableId(cue.strBindingId) || !Is_StableId(cue.strOccurrenceId) || !Is_StableId(cue.strPatternId) ||
				!Is_StableId(cue.strStageId) || !Is_StableId(cue.strActionId) ||
				!Is_StableId(cue.strClipOccurrenceId) || !bindings.insert(cue.strBindingId).second ||
				!occurrences.insert(cue.strOccurrenceId).second ||
				!Client::CCameraShakeService::Parse_PayloadSpec(cue.strPayload, spec, status) ||
				cue.iStartMs > 600000u ||
				(cue.eRepeatPolicy != Client::VALTAN_PATTERN_SHAKE_REPEAT_POLICY::ONCE &&
				 cue.eRepeatPolicy != Client::VALTAN_PATTERN_SHAKE_REPEAT_POLICY::EACH_LOOP))
			{
				status = "Camera Shake draft has an invalid or duplicate cue: " + cue.strOccurrenceId + ". " + status;
				return false;
			}

			const auto quote = [](const string& value)
			{
				return "\"" + Client::CDataJson::Escape(value) + "\"";
			};

			if (!first)
			{
				out << ",";
			}

			first = false;
			out << "\n    {\"bindingId\": " << quote(cue.strBindingId)
				<< ", \"occurrenceId\": " << quote(cue.strOccurrenceId)
				<< ", \"patternId\": " << quote(cue.strPatternId) << ", \"stageId\": " << quote(cue.strStageId)
				<< ", \"actionId\": " << quote(cue.strActionId)
				<< ", \"clipOccurrenceId\": " << quote(cue.strClipOccurrenceId) << ", \"repeatPolicy\": \""
				<< (cue.eRepeatPolicy == Client::VALTAN_PATTERN_SHAKE_REPEAT_POLICY::EACH_LOOP ? "each_loop" : "once")
				<< "\", \"startMs\": " << cue.iStartMs << ", \"shake\": " << quote(cue.strPayload) << "}";
		}
	}

	out << "\n  ]\n}\n";
	candidate = out.str();

	return true;
}
NS_END

NS_BEGIN(Client)
// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Delete_SelectedStage
// Remove_ClipDraft에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
bool_t CValtanPatternShakeCueDocument::Remove_StageDraft(
	VALTAN_PATTERN_SHAKE_CUE_DOCUMENT& document, const string& patternId, const string& stageId, string& status)
{
	return Remove_ClipDraft(document, patternId, stageId, {}, status);
}

// 선택한 클립의 흔들림 큐 초안을 제거한다.
bool_t CValtanPatternShakeCueDocument::Remove_ClipDraft(
	VALTAN_PATTERN_SHAKE_CUE_DOCUMENT& document,
	const string& patternId,
	const string& stageId,
	const string& clipId,
	string& status)
{
	// 판단 1. 카메라 흔들림 클립을 지울 때도 비교할 원본 바이트가 있어야 한다. 기준본이 없으면 초안을 그대로 두고 삭제
	// 후보를 만들지 않는다.
	if (document.strSourceBytes.empty())
	{
		status = "Camera Shake source baseline is unavailable; draft preserved.";
		return false;
	}

	size_t removed = 0u;

	for (auto* rows : {&document.Cues, &document.PreservedCues})
	{
		removed += std::erase_if(
			*rows,
			[&](const auto& cue)
			{
				return cue.strPatternId == patternId && cue.strStageId == stageId &&
					   (clipId.empty() || cue.strClipOccurrenceId == clipId);
			});
	}

	if (removed)
	{
		document.bDraftDirty = true;
		++document.iDraftGeneration;
	}

	return true;
}

// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Stage_PastedStages
// 단계 복사에 포함될 흔들림 큐를 목적 단계에 맞는 초안으로 추가한다.
bool_t CValtanPatternShakeCueDocument::Append_StageCopyDraft(
	VALTAN_PATTERN_SHAKE_CUE_DOCUMENT& document,
	const vector<VALTAN_PATTERN_SHAKE_CUE>& copied,
	const VALTAN_STAGE_VIEW& source,
	const VALTAN_STAGE_VIEW& target,
	const string& patternId,
	const uint32_t stageIndex,
	string& status)
{
	// 판단 1. copied에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (copied.empty())
	{
		return true;
	}

	if (document.strSourceBytes.empty() || source.ClipOccurrences.size() != target.ClipOccurrences.size())
	{
		status = "Camera Shake copy source or clip mapping is unavailable; draft preserved.";
		return false;
	}

	auto candidate = document;

	// 판단 2. candidate.Cues에 넣을 값은 copied의 각 항목에서 가져온다.
	for (auto cue : copied)
	{
		const auto clip = std::find_if(
			source.ClipOccurrences.begin(),
			source.ClipOccurrences.end(),
			[&](const auto& row)
			{
				return row.strClipOccurrenceId == cue.strClipOccurrenceId;
			});

		if (clip == source.ClipOccurrences.end() || cue.strStageId != source.strStageId ||
			cue.strActionId != source.strActionId)
		{
			status = "Camera Shake copy references a stale source clip: " + cue.strOccurrenceId;
			return false;
		}

		const auto& mapped = target.ClipOccurrences[static_cast<size_t>(clip - source.ClipOccurrences.begin())];
		cue.strPatternId = patternId;
		cue.strStageId = target.strStageId;
		cue.strActionId = target.strActionId;
		cue.strClipOccurrenceId = mapped.strClipOccurrenceId;
		cue.iStageIndex = stageIndex;
		cue.iStageDurationMs = target.iDurationMs;
		cue.strBindingId =
			"cue.shake.composition." + target.strActionId + "." + std::to_string(candidate.Cues.size() + 1u);
		cue.strOccurrenceId = cue.strBindingId + ".occurrence.1";
		candidate.Cues.push_back(std::move(cue));
	}

	string serialized;

	if (!SerializeShakeDraft(candidate, serialized, status))
	{
		return false;
	}

	candidate.bDraftDirty = true;
	++candidate.iDraftGeneration;
	document = std::move(candidate);

	return true;
}

// 대표 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Save_Reload
// 현재 흔들림 큐 초안을 검증하고 원본 교체 전에 사용할 저장 후보로 준비한다.
bool_t CValtanPatternShakeCueDocument::Prepare_Save(
	const VALTAN_PATTERN_SHAKE_CUE_DOCUMENT& document,
	string& baseline,
	string& candidate,
	uint64_t& generation,
	string& status)
{
	baseline.clear();
	candidate.clear();
	generation = document.iDraftGeneration;

	// 판단 1. 수정하지 않은 흔들림 문서는 저장 후보가 필요 없다. 수정했으면 비교할 원본 바이트와 직렬화된 후보가 모두
	// 있어야 쓰기를 준비할 수 있다.
	if (!document.bDraftDirty)
	{
		return true;
	}

	if (document.strSourceBytes.empty())
	{
		status = "Camera Shake Save baseline is unavailable.";
		return false;
	}

	if (!SerializeShakeDraft(document, candidate, status))
	{
		return false;
	}

	baseline = document.strSourceBytes;

	return true;
}

// 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Accept_PendingSaveOwners
// 파일 저장이 확인된 흔들림 큐 후보를 새 편집 기준으로 반영한다.
bool_t CValtanPatternShakeCueDocument::Accept_Save(
	VALTAN_PATTERN_SHAKE_CUE_DOCUMENT& document, const uint64_t generation, const string& candidate, string& status)
{
	string current;

	// 판단 1. 저장 완료 사이에 편집이 더 있었는지 세대와 직렬화 바이트로 검증한다. 둘 중 하나라도 다르면 최신 흔들림
	// 초안을 저장 완료로 바꾸지 않는다.
	if (document.iDraftGeneration != generation || !SerializeShakeDraft(document, current, status) ||
		current != candidate)
	{
		status = "Camera Shake draft changed while Save completed; local edits were preserved.";
		return false;
	}

	ifstream input(Resolve_Path(), std::ios::binary);
	const string disk{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};

	if (!input || disk != candidate)
	{
		status = "Saved Camera Shake bytes changed before local accept; draft preserved.";
		return false;
	}

	document.strSourceBytes = candidate;
	document.bDraftDirty = false;

	return true;
}
NS_END
