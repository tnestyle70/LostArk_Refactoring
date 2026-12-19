#pragma once

// 발탄 패턴 음향 cue의 시간·반복 정책과 원본 검증·편집·저장 및 재생 revision 확인 인터페이스를 선언한다.

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

class CEncounterPatternReference;
struct BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT;

enum class VALTAN_PATTERN_SOUND_REPEAT_POLICY : uint8_t
{
	ONCE,
	EACH_LOOP,
};

// ValtanPatternSoundCueDocument.cpp의 CValtanPatternSoundCueDocument::Parse_Text에서 지역 선언에 쓰고, ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Apply_SoundTimelinePlacement에서 매개변수로 받는다.
struct VALTAN_PATTERN_SOUND_CUE final
{
	// 음향 바인딩 ID·발생 ID와 패턴 단계 번호 등 큐의 식별·재생 필드가 모두 일치하는지 비교한다.
	bool operator==(const VALTAN_PATTERN_SOUND_CUE& Other) const
	{
		return strBindingId == Other.strBindingId && strOccurrenceId == Other.strOccurrenceId &&
			   strPatternId == Other.strPatternId && strStageId == Other.strStageId &&
			   strActionId == Other.strActionId && strClipOccurrenceId == Other.strClipOccurrenceId &&
			   strSoundBank == Other.strSoundBank && strSoundEvent == Other.strSoundEvent &&
			   eRepeatPolicy == Other.eRepeatPolicy && iStartMs == Other.iStartMs &&
			   bHasPlaybackOffset == Other.bHasPlaybackOffset && iPlaybackOffsetMs == Other.iPlaybackOffsetMs &&
			   bHasPlaybackDuration == Other.bHasPlaybackDuration && iPlaybackDurationMs == Other.iPlaybackDurationMs &&
			   iStageDurationMs == Other.iStageDurationMs && iStageIndex == Other.iStageIndex;
	}
	string strBindingId;
	string strOccurrenceId;
	string strPatternId;
	string strStageId;
	string strActionId;
	string strClipOccurrenceId;
	string strSoundBank;
	string strSoundEvent;
	VALTAN_PATTERN_SOUND_REPEAT_POLICY eRepeatPolicy = VALTAN_PATTERN_SOUND_REPEAT_POLICY::ONCE;
	/* Clip-local millisecond offset, same meaning as
	VALTAN_PATTERN_EFFECT_CUE::iStartMs -- validated against the clip's own
	iSourceStartMs/iPlayMs segment window and the encounter stage's duration. */
	uint32_t iStartMs = 0u;
	uint32_t iPlaybackOffsetMs = 0u;
	uint32_t iPlaybackDurationMs = 0u;
	bool_t bHasPlaybackOffset = false;
	bool_t bHasPlaybackDuration = false;
	uint32_t iStageDurationMs = 0u;
	/* Resolved once at Parse_Text time (index of strStageId within the pattern's
	own stages array) so CValtan::Spawn_DuePatternSoundCues can match the live
	server stage by a cheap numeric compare against m_iServerPatternStageIndex,
	the same real invariant VALTAN_PATTERN_EFFECT_CUE::iStageIndex relies on. */
	uint32_t iStageIndex = 0u;
	/* Runtime-only immutable resolution of soundEvent through the exact
	   CharacterSoundCatalog generation read with this cue. It is never
	   serialized back to the typed source owner. */
	vector<string> ResolvedAssetIds;
};

// ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details에서 지역 선언에 쓰고, ValtanPatternSoundCueDocument.cpp의 CValtanPatternSoundCueDocument::Parse_Text에서 매개변수로 받는다.
struct VALTAN_PATTERN_SOUND_CUE_DOCUMENT final
{
	// VALTAN_PATTERN_SOUND_CUE_DOCUMENT의 iFormatVersion·strOwnerArchetypeId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const VALTAN_PATTERN_SOUND_CUE_DOCUMENT&) const = default;
	uint32_t iFormatVersion = 1u;
	string strOwnerArchetypeId;
	vector<VALTAN_PATTERN_SOUND_CUE> Cues;
};

// Animation_Tool_CompositionSounds.cpp의 CAnimation_Tool::Add_ValtanCompositionPatternSound에서 지역 선언에 쓰고, ValtanPatternSoundCueDocument.cpp의 CValtanPatternSoundCueDocument::Add_AuthoringRow에서 매개변수로 받는다.
struct VALTAN_PATTERN_SOUND_CUE_ADD_ROW final
{
	string strPatternId;
	string strStageId;
	string strActionId;
	string strClipOccurrenceId;
	string strSoundBank;
	string strSoundEvent;
	VALTAN_PATTERN_SOUND_REPEAT_POLICY eRepeatPolicy = VALTAN_PATTERN_SOUND_REPEAT_POLICY::ONCE;
	uint32_t iStartMs = 0u;
	uint32_t iPlaybackOffsetMs = 0u;
	uint32_t iPlaybackDurationMs = 0u;
	bool_t bHasPlaybackOffset = false;
	bool_t bHasPlaybackDuration = false;
};

// ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details에서 지역 선언에 쓰고, ValtanPatternSoundCueDocument.cpp의 CValtanPatternSoundCueDocument::Add_AuthoringRow에서 매개변수로 받는다.
struct VALTAN_PATTERN_SOUND_CUE_ROW_ID final
{
	// VALTAN_PATTERN_SOUND_CUE_ROW_ID의 strBindingId·strOccurrenceId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const VALTAN_PATTERN_SOUND_CUE_ROW_ID&) const = default;
	string strBindingId;
	string strOccurrenceId;
};

/* Exact identity of the independent Pattern Sound source bytes consumed by a
   CValtan presentation cache.  GameplayDataRevision does not cover this
   source owner, so command admission must compare this receipt separately. */
// ValtanBossTool.cpp의 CValtanBossTool::Start_FlowAtSlot에서 지역 선언에 쓰고, ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Start에서 매개변수로 받는다.
struct VALTAN_PATTERN_SOUND_SOURCE_RECEIPT final
{
	// 대표 호출 위치 · ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Start
	bool_t Is_Valid() const;
	// VALTAN_PATTERN_SOUND_SOURCE_RECEIPT의 strSha256·iBytes 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const VALTAN_PATTERN_SOUND_SOURCE_RECEIPT&) const = default;
	string strSha256;
	uint64_t iBytes = 0u;
};

/* Holds the Pattern Sound destination against write/delete replacement while
   Complete Play, Restart, Next or Flow submits its command.  Acquire also
   returns the exact bytes receipt of the locked file.  The Win32 state stays
   opaque so public gameplay headers do not expose HANDLE. */
class CValtanPatternSoundSourceReadAdmission final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CValtanPatternSoundSourceReadAdmission& operator=(const CValtanPatternSoundSourceReadAdmission&) = delete;
	// CValtanPatternSoundSourceReadAdmission의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	CValtanPatternSoundSourceReadAdmission() = default;
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CValtanPatternSoundSourceReadAdmission(const CValtanPatternSoundSourceReadAdmission&) = delete;
	~CValtanPatternSoundSourceReadAdmission();

	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Start_BattlePatterns (OutReceipt에 pending.sound 전달)
	// StagedReceipt의 값을 출력 참조 OutReceipt로 옮긴다.
	bool_t Acquire(VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& OutReceipt, string& strOutStatus);
	// 발탄 패턴 음향 원본을 읽도록 승인된 상태 객체가 현재 유지되고 있는지 확인한다.
	bool_t Is_Acquired() const
	{
		return nullptr != m_pState;
	}

private:
	void* m_pState = nullptr;

};

/* Action- and clip-occurrence-qualified boss voice/impact sound cues for
Valtan, generated by Tools/ValtanPipeline/build_valtan_pattern_sound_cues.py
from the raw extracted Valtan.animevents SOUND rows joined against
Valtan.patternbindings.json and ValtanEncounter.json (see
.md/TJ/08-25/2026-08-25_VALTAN_PATTERN_SOUND_CUE_PLAN.md section 1 for the
measured join). This class only re-validates that join at load time (clip
occurrence still exists, start time still falls inside the clip segment and
the encounter stage's own duration) -- it deliberately does not carry
CValtanPatternEffectCueDocument's Product Effect-catalog admission, Material
V1 alias, anchor-bone, or transform validation, none of which apply to a
sound cue (no spatial attachment, no GPU-prepared asset to admit ahead of
spawn -- CSoundCueCatalog::Find_Variants is already a synchronous, always-
loaded lookup). Every public load stages into a temporary document and only
replaces the caller's output after the entire contract has validated. */
class CValtanPatternSoundCueDocument final
{
public:
	// 대표 호출 위치 · ValtanPatternSoundCueDocument.cpp의 CValtanPatternSoundCueDocument::Save_Atomic (반환값을 Destination에 저장)
	// CProjectDataRoot::Resolve에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static std::filesystem::path Resolve_Path();
	// 대표 호출 위치 · ValtanPatternSoundCueDocument.cpp의 CValtanPatternSoundCueDocument::Load_Source (반환값을 Path에 저장)
	// CProjectDataRoot::Resolve에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static std::filesystem::path Resolve_PublishedPath();
	// 대표 호출 위치 · ValtanPatternSoundCueDocument.cpp의 CValtanPatternSoundCueDocument::Load_Source
	// Staged의 값을 출력 참조 InOutDocument로 옮긴다.
	static bool_t Parse_Text(
		string_view Text,
		const CEncounterPatternReference& Encounter,
		const BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& AnimationBindings,
		VALTAN_PATTERN_SOUND_CUE_DOCUMENT& InOutDocument,
		string& strOutStatus);
	static bool_t Load_Source(VALTAN_PATTERN_SOUND_CUE_DOCUMENT& InOutDocument, string& strOutStatus);
	/* Runtime joined-load variant. The document and the exact source receipt
	   commit together; both caller outputs are preserved on any failure. */
	// 대표 호출 위치 · Valtan.cpp의 CValtan::Reload_PatternSoundCues_WhileAdmitted
	// Staged의 값을 출력 참조 InOutDocument로 옮긴다.
	static bool_t Load_Source(
		VALTAN_PATTERN_SOUND_CUE_DOCUMENT& InOutDocument,
		VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& InOutReceipt,
		string& strOutStatus);
	/* Workbench owner load. Unlike the presentation-tolerant runtime Parse_Text
	   path, every source row must still join the current encounter, animation
	   occurrence, and Data/Sound Valtan event/asset catalog. */
	static bool_t Load_AuthoringSource(VALTAN_PATTERN_SOUND_CUE_DOCUMENT& InOutDocument, string& strOutStatus);
	/* Workbench CAS load. The document and exact source bytes are staged as one
	   snapshot; neither output changes when load/validation fails. */
	// 대표 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Reload_ValtanPatternSoundCues
	// Staged의 값을 출력 참조 InOutDocument로 옮긴다.
	static bool_t Load_ForAuthoring(
		VALTAN_PATTERN_SOUND_CUE_DOCUMENT& InOutDocument, string& InOutBaselineSourceBytes, string& strOutStatus);
	/* Strong save admission. The caller must provide the current CModel source
	   duration in seconds for every clip used by the current pattern binding.
	   The complete ordered action chain is resolved through
	   CActionPresentationTimeline before any cue may reach disk. */
	static bool_t Validate_Joined(
		const VALTAN_PATTERN_SOUND_CUE_DOCUMENT& Document,
		const CEncounterPatternReference& Encounter,
		const BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& AnimationBindings,
		const unordered_map<string, f32_t>& ClipSourceDurationSecondsByName,
		string& strOutStatus);
	/* Adds one strongly joined row to a staged Workbench document. IDs are
	   generated from the action-qualified clip occurrence plus the lowest free
	   deterministic authoring ordinal; callers cannot supply vector indices,
	   pointers, or arbitrary persisted IDs. Both outputs are unchanged on
	   failure. */
	// 대표 호출 위치 · Animation_Tool_CompositionSounds.cpp의 CAnimation_Tool::Add_ValtanCompositionPatternSound
	// VerifiedCandidate의 값을 출력 참조 InOutDocument로 옮긴다.
	static bool_t Add_AuthoringRow(
		VALTAN_PATTERN_SOUND_CUE_DOCUMENT& InOutDocument,
		const VALTAN_PATTERN_SOUND_CUE_ADD_ROW& Row,
		const unordered_map<string, f32_t>& ClipSourceDurationSecondsByName,
		VALTAN_PATTERN_SOUND_CUE_ROW_ID& InOutCreatedRowId,
		string& strOutStatus);
	/* Removes exactly one selected stable row. A partial/mismatched
	   bindingId+occurrenceId pair never falls back to index or first match. */
	// 대표 호출 위치 · Animation_Tool_ValtanInspector.cpp의 CAnimation_Tool::Render_ValtanPatternSoundInspector
	// Staged의 값을 출력 참조 InOutDocument로 옮긴다.
	static bool_t Remove_AuthoringRow(
		VALTAN_PATTERN_SOUND_CUE_DOCUMENT& InOutDocument,
		const VALTAN_PATTERN_SOUND_CUE_ROW_ID& RowId,
		string& strOutStatus);
	/* Serializes the already staged typed owner without touching disk. The
	   Action Composition transaction performs the exact candidate Product join
	   and commits this payload together with every other changed owner. */
	// 대표 호출 위치 · Animation_Tool_CompositionSounds.cpp의 CAnimation_Tool::Restore_ValtanCompositionSoundHistory
	static bool_t Serialize_TransactionCandidate(
		const VALTAN_PATTERN_SOUND_CUE_DOCUMENT& Document, string& strOutSerialized, string& strOutStatus);
	/* Existing rows expose soundBank, soundEvent, repeatPolicy, startMs, playback range,
	   and the joined Stage/action/clip placement within their original Pattern.
	   Inventory changes must come from Add_AuthoringRow/Remove_AuthoringRow;
	   common stable rows cannot change identity. The exact baseline returned by
	   Load_ForAuthoring must still match before staging and immediately before
	   atomic replacement; success advances it to the committed bytes and every
	   failure preserves it. There is deliberately no duration-free or CAS-free
	   save overload. An unchanged legacy row that runtime already isolates is
	   preserved field-for-field, but editing that row subjects it to the same
	   strong model timeline admission as every new edit. */
	// 호출 위치 · Animation_Tool_CompositionSounds.cpp의 CAnimation_Tool::Save_ValtanCompositionPatternSounds
	static bool_t Save_Atomic(
		const VALTAN_PATTERN_SOUND_CUE_DOCUMENT& Document,
		const unordered_map<string, f32_t>& ClipSourceDurationSecondsByName,
		string& InOutBaselineSourceBytes,
		string& strOutStatus);
};

NS_END
