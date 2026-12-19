#pragma once

// 발탄 전투 오브젝트의 사건별 음향 연결 문서와 검증·편집·저장 교체 인터페이스를 선언한다.

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

// Animation_Tool_ValtanInspector.cpp의 CAnimation_Tool::Render_ValtanPresentationLanes에서 iPlaybackOffsetMs·strSoundEvent 필드에 값을 기록한다.
// Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Append_ValtanCombatObjectPreviewSounds에서 ResolvedAssetIds·iPlaybackOffsetMs 값을 읽는다.
struct VALTAN_COMBAT_OBJECT_SOUND_CUE final
{
	string strBindingId;
	string strCombatObjectArchetypeId;
	/* Exactly one semantic Server event identity is authored. Damage-backed
	   pulses use hitId; visual-only terminal pulses use presentationEventId. */
	string strHitId;
	string strPresentationEventId;
	string strSoundBank;
	string strSoundEvent;
	/* Skip source audio lead-in; the Server semantic event time is unchanged. */
	uint32_t iPlaybackOffsetMs = 0u;
	/* Runtime-only assets pinned from the exact admitted catalog snapshot. */
	vector<string> ResolvedAssetIds;
};

// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Restore_EditHistory에서 bDraftDirty·iDraftGeneration 필드에 값을 기록한다.
// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Restore_EditHistory에서 iDraftGeneration·strSourceBytes 값을 읽는다.
struct VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT final
{
	uint32_t iFormatVersion = 0u;
	string strOwnerArchetypeId;
	vector<VALTAN_COMBAT_OBJECT_SOUND_CUE> Cues;
	string strSourceBytes;
	uint64_t iDraftGeneration = 0u;
	bool_t bDraftDirty = false;
};

/* Opaque recovery state for a joined Workbench Save. Once Begin returns
   true, the caller must resolve the replacement exactly once with Commit or
   Rollback. The previous source remains recoverable until then. */
class VALTAN_COMBAT_OBJECT_SOUND_CUE_SOURCE_REPLACEMENT final
{
	friend class CValtanCombatObjectSoundCueDocument;

public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	VALTAN_COMBAT_OBJECT_SOUND_CUE_SOURCE_REPLACEMENT& operator=(
		const VALTAN_COMBAT_OBJECT_SOUND_CUE_SOURCE_REPLACEMENT&) = delete;
	// 새 값을 직접 복제하지 않고 각 멤버의 이동 연산에 맡긴다. 호출자는 이동해 얻은 객체를 이어서 사용한다.
	VALTAN_COMBAT_OBJECT_SOUND_CUE_SOURCE_REPLACEMENT& operator=(
		VALTAN_COMBAT_OBJECT_SOUND_CUE_SOURCE_REPLACEMENT&&) noexcept = default;

private:
	std::filesystem::path Destination;
	std::filesystem::path Rollback;
	bool_t bHadPrevious = false;
	bool_t bActive = false;

public:
	// VALTAN_COMBAT_OBJECT_SOUND_CUE_SOURCE_REPLACEMENT의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	VALTAN_COMBAT_OBJECT_SOUND_CUE_SOURCE_REPLACEMENT() = default;
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	VALTAN_COMBAT_OBJECT_SOUND_CUE_SOURCE_REPLACEMENT(const VALTAN_COMBAT_OBJECT_SOUND_CUE_SOURCE_REPLACEMENT&) =
		delete;
	// 새 값을 직접 복제하지 않고 각 멤버의 이동 연산에 맡긴다. 호출자는 이동해 얻은 객체를 이어서 사용한다.
	VALTAN_COMBAT_OBJECT_SOUND_CUE_SOURCE_REPLACEMENT(VALTAN_COMBAT_OBJECT_SOUND_CUE_SOURCE_REPLACEMENT&&) noexcept =
		default;
};

/* Joins a presentation-only Sound binding to one Server-owned semantic event.
The combat object Product document proves either the hitId or the
presentationEventId tuple exists; the Server still transmits only that stable
identity and never learns an asset path. */
class CValtanCombatObjectSoundCueDocument final
{
public:
	static std::filesystem::path Resolve_Path();
	static std::filesystem::path Resolve_CombatObjectProductPath();

	static bool_t Parse_Text(
		string_view strCueText,
		string_view strCombatObjectProductText,
		VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT& inOutDocument,
		string& strOutStatus);

	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Reload_Canonical (반환값을 bStagedCombatObjectSoundsReady에 저장)
	static bool_t Load_Source(VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT& inOutDocument, string& strOutStatus);
	// Only stages memory; the canonical owner transaction owns disk replacement.
	// 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_CombatObjectSoundDetails (bindingId에 cue.strBindingId 전달)
	static bool_t Update_CueDraft(
		VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT& document,
		const string& bindingId,
		const string& soundEvent,
		uint32_t playbackOffsetMs,
		string& status);
	// 대표 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Save_Reload
	static bool_t Prepare_Save(
		const VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT& document,
		string& baseline,
		string& candidate,
		uint64_t& generation,
		string& status);
	// 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Accept_PendingSaveOwners
	static bool_t Accept_Save(
		VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT& document,
		uint64_t generation,
		const string& candidate,
		string& status);
	static bool_t Validate_SourceDraft(const VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT& document, string& strOutStatus);
	/* Recoverable whole-file replacement used by the Workbench's joined Save.
	   Begin validates and promotes the Sound source while retaining its exact
	   previous bytes. Commit discards that recovery copy only after the
	   gameplay Product save succeeds; Rollback restores it when a later domain
	   fails. */
	static bool_t Begin_SourceReplacement(
		const VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT& document,
		VALTAN_COMBAT_OBJECT_SOUND_CUE_SOURCE_REPLACEMENT& transaction,
		string& strOutStatus);
	static bool_t Commit_SourceReplacement(
		VALTAN_COMBAT_OBJECT_SOUND_CUE_SOURCE_REPLACEMENT& transaction, string& strOutStatus);
	static bool_t Rollback_SourceReplacement(
		VALTAN_COMBAT_OBJECT_SOUND_CUE_SOURCE_REPLACEMENT& transaction, string& strOutStatus);
	/* Whole-file atomic replace. Validation runs before the destination is
	   touched, so malformed joins or missing catalog assets preserve the
	   previous admitted source. Standalone callers use the same recoverable
	   primitive and immediately commit it. */
	static bool_t Save_Source(const VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT& document, string& strOutStatus);
};

NS_END
