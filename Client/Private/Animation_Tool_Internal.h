#pragma once
#include "Client_StdDefines.h"
#include "Animation_Tool.h"
#include "AnimationPreviewAssets.h"
#include "ProjectDataRoot.h"

NS_BEGIN(AnimationToolDetail)

// 정적 목록의 원본을 빌려 쓴다. 등록되지 않은 이름은 nullptr를 반환한다.
const Client::ANIMATION_PREVIEW_ASSET* Find_PreviewAsset(string_view name);

constexpr const char_t* EVENT_FILE_MAGIC = "LOSTARK_ANIM_EVENTS";
/* v6 separates position follow/snapshot from anchor/action-facing rotation. */
constexpr int32_t EVENT_FILE_VERSION = 6;
constexpr int32_t MAX_EVENT_COUNT = 100000;

/* Used when a clip carries no usable rate, which would otherwise make the
	frame <-> millisecond conversion divide by zero. */
constexpr f32_t DEFAULT_TICK_RATE = 30.f;
/* Large-named Saydon actions preview at the size the running exe admitted
	for the big Saydon boss: the catalog bodyModelPreScale over the MN_RPCT_06
	preview admission scale, so the preview matches the spawned boss. The
	catalog is required; invalid input preserves the current preview scale. */
// 대표 호출 위치 · Animation_Tool_Helpers.cpp의 AnimationToolDetail::Resolve_LargeNamePreviewScale
f32_t Large_SaydonPreviewMultiplier();

// 대표 호출 위치 · Animation_Tool_Helpers.cpp의 AnimationToolDetail::Resolve_ActionPreviewScale (name에 action->strDisplayName 전달)
f32_t Resolve_LargeNamePreviewScale(const string_view name);

// 대표 호출 위치 · Animation_Tool_KoukuPlayback.cpp의 CAnimation_Tool::Start_KoukuSaydonPatternPreview (sourceActionId에 Pattern.iSourceActionId 전달)
f32_t Resolve_ActionPreviewScale(
	const Client::KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT& reference, const uint32_t sourceActionId);

constexpr f32_t WORKBENCH_DEFAULT_WIDTH = 900.f;
constexpr f32_t WORKBENCH_DEFAULT_HEIGHT = 700.f;
constexpr f32_t WORKBENCH_FALLBACK_MIN_WIDTH = 320.f;
constexpr f32_t WORKBENCH_FALLBACK_MIN_HEIGHT = 200.f;
/* The outer Workbench may contract to a small viewport, but the three-pane
	   authoring surface keeps a commercial-editor-sized logical canvas and
	   scrolls horizontally instead of crushing Outliner and Detail to labels. */
constexpr f32_t WORKBENCH_THREE_PANE_INNER_WIDTH = 1120.f;
constexpr f32_t KOUKU_SAYDON_ACTION_LIST_DEFAULT_WIDTH = 320.f;
constexpr f32_t KOUKU_SAYDON_ACTION_LIST_MIN_WIDTH = 280.f;
constexpr f32_t KOUKU_SAYDON_ACTION_DETAIL_MIN_WIDTH = 620.f;
constexpr f32_t KOUKU_SAYDON_ACTION_SPLITTER_WIDTH = 8.f;
constexpr uint64_t VALTAN_PATTERN_CREATE_TIMEOUT_MILLISECONDS = 120000u;
constexpr std::uintmax_t VALTAN_PATTERN_CREATE_MAX_DIAGNOSTIC_BYTES = 2u * 1024u * 1024u;
constexpr array<const char_t*, 3u> VALTAN_PATTERN_CREATE_TARGET_POLICIES = {
	"NONE", "LOCK_NEAREST_ON_START", "LOCK_RANDOM_ALIVE_ON_START"};
constexpr array<const char_t*, 2u> VALTAN_PATTERN_CREATE_AIM_POLICIES = {"NONE", "LOCK_FACING_ON_START"};

// 대표 호출 위치 · Animation_Tool_PatternAuthoring.cpp의 CAnimation_Tool::Parse_ValtanPatternCreateResult
bool_t Is_LowerSha256(const string_view strValue);

// 대표 호출 위치 · Animation_Tool_Helpers.cpp의 AnimationToolDetail::BuildStrictValtanNativeClipInventory (strValue에 resource.strRuntimeClip 전달)
bool_t Is_StablePatternAuthoringId(const string_view strValue);

// 대표 호출 위치 · Animation_Tool_DocumentIo.cpp의 Read_CompositionAnimationDisplayNames
bool_t Read_BoundedFile(
	const std::filesystem::path& Path,
	const std::uintmax_t iMaximumBytes,
	string& strOutBytes,
	string& strOutError);

// 호출 위치 · Animation_Tool_PatternAuthoring.cpp의 CAnimation_Tool::Start_ValtanPatternCreateCommand
bool_t Resolve_PythonExecutable(std::filesystem::path& Out, string& strOutError);

// 대표 호출 위치 · Animation_Tool_CompositionSounds.cpp의 CAnimation_Tool::Add_ValtanCompositionPatternSound
string_view ValtanSoundBankForEvent(const string_view strSoundEvent);

// 대표 호출 위치 · Animation_Tool_ValtanInspector.cpp의 CAnimation_Tool::Render_ValtanPatternSoundInspector
bool_t IsValtanSoundAuthoringCandidate(const string& strSoundEvent);

// 대표 호출 위치 · Animation_Tool_CompositionSounds.cpp의 CAnimation_Tool::Add_ValtanCompositionPatternSound (반환값을 Durations에 저장)
unordered_map<string, f32_t> CollectModelClipSourceDurationSeconds(const shared_ptr<Engine::CModel>& pModel);

// Animation_Tool_ValtanComposition.cpp의 CAnimation_Tool::Resolve_ValtanCompositionNativeClipDurationMs에서 fDurationTicks·fTicksPerSecond 값을 읽는다.
struct VALTAN_NATIVE_CLIP_TIMING final
{
	f32_t fDurationTicks = 0.f;
	f32_t fTicksPerSecond = 0.f;
};

using VALTAN_NATIVE_CLIP_INVENTORY = unordered_map<string, VALTAN_NATIVE_CLIP_TIMING>;

// 대표 호출 위치 · Animation_Tool_ValtanComposition.cpp의 CAnimation_Tool::Resolve_ValtanCompositionNativeClipDurationMs
bool_t BuildStrictValtanNativeClipInventory(
	const vector<Client::COMPOSITION_ANIMATION_RESOURCE>& resources,
	VALTAN_NATIVE_CLIP_INVENTORY& Out,
	string& Status);

// 대표 호출 위치 · Animation_Tool_ValtanComposition.cpp의 CAnimation_Tool::Validate_ValtanCompositionAnimationStageMutation
bool_t SameValtanAnimationAuthoringSignature(
	const Client::VALTAN_STAGE_VIEW& Left, const Client::VALTAN_STAGE_VIEW& Right);

// 대표 호출 위치 · Animation_Tool_ValtanComposition.cpp의 CAnimation_Tool::Validate_ValtanCompositionAnimationStageMutation
bool_t ValidateValtanStageNativeAnimationWindows(
	const Client::VALTAN_STAGE_VIEW& Stage, const VALTAN_NATIVE_CLIP_INVENTORY& Inventory, string& Status);

/* Both Valtan bodies author into one document. That is only true because
	Tools/ModelAssetConverter/bake_ghost_valtan_animset.py puts the product clip
	vocabulary on the ghost rig, so a chain written on either body names clips
	the other also owns, and promote_valtan_animation_chains.py still joins this
	one document to the one presentation model it pins.

	The ghost body also keeps its own rpbf_02.ao_* clips, which the product body
	does not have. Authoring one of those into this shared document would make
	that promotion reject a clip the product model cannot play, so the clip list
	only offers the vocabulary both bodies share. */
constexpr const char_t* CUSTOM_CHAIN_CLIP_PREFIX = "mesh_";
constexpr const wchar_t* VALTAN_PATTERN_TRANSACTION_LOCK_RELATIVE =
	L"out\\ValtanPatternTransactions\\create-pattern.lock";

class SCOPED_VALTAN_PATTERN_TRANSACTION_LOCK final
{
public:
	// 호출 위치 · Animation_Tool_PatternAuthoring.cpp의 CAnimation_Tool::Save_CustomChainLibrary
	// ProjectRoot가 비어 있는 경우 false를 반환한다. WriteFile에 m_hFile, &Byte, 1u를 인자로 전달한다.
	bool_t Try_Acquire(const std::filesystem::path& ProjectRoot, string& strOutError)
	{
		if (ProjectRoot.empty())
		{
			strOutError = "project root is unavailable";
			return false;
		}
		const std::filesystem::path LockPath = ProjectRoot / VALTAN_PATTERN_TRANSACTION_LOCK_RELATIVE;
		std::error_code DirectoryError;
		std::filesystem::create_directories(LockPath.parent_path(), DirectoryError);
		if (DirectoryError)
		{
			strOutError = "lock directory creation failed: " + DirectoryError.message();
			return false;
		}
		m_hFile = CreateFileW(
			LockPath.c_str(),
			GENERIC_READ | GENERIC_WRITE,
			FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
			nullptr,
			OPEN_ALWAYS,
			FILE_ATTRIBUTE_NORMAL,
			nullptr);
		if (INVALID_HANDLE_VALUE == m_hFile)
		{
			strOutError = "lock open failed with Win32 error " + std::to_string(GetLastError());
			return false;
		}

		LARGE_INTEGER Size{};
		if (FALSE == GetFileSizeEx(m_hFile, &Size))
		{
			strOutError = "lock size query failed with Win32 error " + std::to_string(GetLastError());
			CloseHandle(m_hFile);
			m_hFile = INVALID_HANDLE_VALUE;
			return false;
		}
		// 판단 1. 범위 잠금을 적용할 파일에는 잠글 바이트가 필요하다. 새 빈 파일과 이미 사용 중인 잠금 파일을 이 지점에서 구별한다.
		if (Size.QuadPart < 1)
		{
			const char_t Byte = '\0';
			DWORD iWritten = 0u;
			LARGE_INTEGER Begin{};
			if (FALSE == SetFilePointerEx(m_hFile, Begin, nullptr, FILE_BEGIN) ||
				FALSE == WriteFile(m_hFile, &Byte, 1u, &iWritten, nullptr) || 1u != iWritten ||
				FALSE == FlushFileBuffers(m_hFile))
			{
				strOutError = "lock initialization failed with Win32 error " + std::to_string(GetLastError());
				CloseHandle(m_hFile);
				m_hFile = INVALID_HANDLE_VALUE;
				return false;
			}
		}

		if (FALSE == LockFileEx(m_hFile, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0u, 1u, 0u, &m_Overlap))
		{
			strOutError = "another Create/Project writer owns the lock (Win32 " + std::to_string(GetLastError()) + ")";
			CloseHandle(m_hFile);
			m_hFile = INVALID_HANDLE_VALUE;
			return false;
		}
		return true;
	}

private:
	HANDLE m_hFile = INVALID_HANDLE_VALUE;
	OVERLAPPED m_Overlap{};

public:
	// 객체의 수명이 끝날 때 m_hFile에 CloseHandle 적용으로 획득한 자원을 정리한다.
	~SCOPED_VALTAN_PATTERN_TRANSACTION_LOCK()
	{
		// 판단 1. CloseHandle 호출에 필요한 m_hFile의 조건을 먼저 확인한다. INVALID_HANDLE_VALUE == m_hFile인 경우에는 이 호출을 끝낸다.
		if (INVALID_HANDLE_VALUE == m_hFile)
		{
			return;
		}
		UnlockFileEx(m_hFile, 0u, 1u, 0u, &m_Overlap);
		CloseHandle(m_hFile);
	}
};

// Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Stop_ValtanPatternPreview에서 지역 선언에 쓰는 형식이다.
struct CUSTOM_CHAIN_PROFILE
{
	const char_t* pAssetName;
	const wchar_t* pFileName;
	const char_t* pFileLabel;
	const char_t* pOccurrencePrefix;
	const char_t* pWindowTitle;
	/* The clip a finished chain returns to. Both bodies answer to the same
		name once the donor is attached; naming a clip the body does not have
		leaves it frozen on its last pose instead of idling. */
	const char_t* pIdleClip;
};

constexpr array<CUSTOM_CHAIN_PROFILE, 2u> CUSTOM_CHAIN_PROFILES = {
	CUSTOM_CHAIN_PROFILE{
		"Valtan",
		L"Valtan.presentation.debug.json",
		"Data/Valtan/Valtan.presentation.debug.json",
		"valtan.debug",
		"Valtan Animation Sequence Intake",
		"mesh_idle_battle_1"},
	CUSTOM_CHAIN_PROFILE{
		"Valtan_Ghost_MN_RPBF_02",
		L"Valtan.presentation.debug.json",
		"Data/Valtan/Valtan.presentation.debug.json",
		"valtan.debug",
		"Valtan Animation Sequence Intake (Ghost body)",
		"mesh_idle_battle_1"}};

// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
const CUSTOM_CHAIN_PROFILE* Find_CustomChainProfile(const string& strAssetName);

// Animation_Tool.cpp의 CAnimation_Tool::Adopt_AssetName에서 pProfileId 값을 읽는다.
struct KOUKU_SAYDON_ACTION_PROFILE_CONTRACT final
{
	const char_t* pProfileId;
	const char_t* pCategoryLabel;
	const char_t* pModelPolicy;
	const char_t* pPreviewAssetName;
	const char_t* pModelAssetId;
};

constexpr array<KOUKU_SAYDON_ACTION_PROFILE_CONTRACT, 4u> KOUKU_SAYDON_ACTION_PROFILES = {
	KOUKU_SAYDON_ACTION_PROFILE_CONTRACT{
		"MN_RPCT_05",
		"Saydon",
		"Dedicated MN_RPCT_05 body, authored scale 1.0x",
		"MN_RPCT_05",
		"Character/KoukuSaton/MN_RPCT_05/MN_RPCT_05"},
	KOUKU_SAYDON_ACTION_PROFILE_CONTRACT{
		"MN_RPCT_06",
		"Large Saydon",
		"Dedicated MN_RPCT_06 body/skeleton; large-named action preview multiplier 100x",
		"MN_RPCT_06",
		"Character/KoukuSaton/MN_RPCT_06/MN_RPCT_06"},
	KOUKU_SAYDON_ACTION_PROFILE_CONTRACT{
		"MN_RPCT_07",
		"Kouku + Saydon",
		"Authoring profile alias on the shared MN_RPCT_05 body, scale 1.0x",
		"MN_RPCT_05",
		"Character/KoukuSaton/MN_RPCT_05/MN_RPCT_05"},
	KOUKU_SAYDON_ACTION_PROFILE_CONTRACT{
		"MN_RPCZ_00",
		"Kouku",
		"Dedicated MN_RPCZ_00 body, authored scale 1.0x",
		"MN_RPCZ_00",
		"Character/KoukuSaton/MN_RPCZ_00/MN_RPCZ_00"},
};

// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
const KOUKU_SAYDON_ACTION_PROFILE_CONTRACT* Find_KoukuSaydonActionProfile(const string_view strProfileId);

// 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Adopt_AssetName
const KOUKU_SAYDON_ACTION_PROFILE_CONTRACT* Default_KoukuSaydonActionProfileForAsset(
	const string_view strAssetName);

// 호출 위치 · Animation_Tool_ValtanComposition.cpp의 CAnimation_Tool::Play_ValtanCompositionPattern
const Client::VALTAN_PATTERN_VIEW* Find_ValtanPatternMaster(
	const Client::VALTAN_PATTERN_TREE_VIEW& View, const string_view strPatternId);

// 대표 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Apply_ValtanPatternMasterPose
bool_t Try_ResolveValtanArenaPatternAction(
	const string_view strStageKind, LostArk::Shared::WORLD_ENTITY_ACTION& eOutAction);

// 대표 호출 위치 · Animation_Tool_Helpers.cpp의 AnimationToolDetail::Read_Pair
void Skip_Space(const char_t*& p);

// 대표 호출 위치 · Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Load_ClipMap
// 출력 out의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
bool_t Read_Quoted(const char_t*& p, string& out);

// 대표 호출 위치 · Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Load_ClipMap
// 출력 out의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
bool_t Read_Token(const char_t*& p, string& out);

/* key=value, where value may be quoted so paths with spaces survive. */
// 대표 호출 위치 · Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Load_ClipMap
// 출력 key의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
bool_t Read_Pair(const char_t*& p, string& key, string& value);

// 대표 호출 위치 · Animation_Tool_Helpers.cpp의 AnimationToolDetail::Load_ValtanCompositionSequenceLibrary (outValue에 Sequence.iSequenceIndex 전달)
bool_t Parse_Integer(const string& text, int32_t& outValue);

// 대표 호출 위치 · Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Load_EventsFromPath
bool_t Parse_Float(const string& text, f32_t& outValue);

// 대표 호출 위치 · Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Load_EventsFromPath
bool_t Has_RemainingToken(const char_t* p);

// 대표 호출 위치 · Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Validate_Events (text에 event.clipName 전달)
bool_t Is_SafeQuotedText(const string& text);

// 호출 위치 · Animation_Tool_Helpers.cpp의 AnimationToolDetail::Load_ValtanCompositionSequenceLibrary
// 출력 Out의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
bool_t Parse_CommaSeparatedStableTokens(const string& Text, vector<string>& Out);

// 호출 위치 · Animation_Tool_Helpers.cpp의 AnimationToolDetail::Load_ValtanCompositionSequenceLibrary
// 출력 Out의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
bool_t Parse_CommaSeparatedNonnegativeSeconds(const string& Text, vector<f32_t>& Out);

// 대표 호출 위치 · Animation_Tool_ValtanComposition.cpp의 CAnimation_Tool::Get_ValtanCompositionSequences
// Staged의 값을 출력 참조 Out로 옮긴다.
bool_t Load_ValtanCompositionSequenceLibrary(
	vector<Client::CAnimation_Tool::COMPOSITION_SEQUENCE_VIEW>& Out, string& Status);

// 호출 위치 · Animation_Tool_Helpers.cpp의 AnimationToolDetail::Load_KoukuSaydonCompositionSequenceLibrary (strProfileId에 Profile.pProfileId 전달)
// Client::CKoukuSaydonAnimationActionDocument::Resolve_ActionCategory에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
const char_t* Resolve_ActionCompositionCategory(
	const string_view strProfileId, const string_view strDisplayName);

// 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Get_ActionCompositionSequenceCatalog
bool_t Load_KoukuSaydonCompositionSequenceLibrary(
	vector<Client::CAnimation_Tool::COMPOSITION_SEQUENCE_VIEW>& Out, string& Status);

// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render_AnimationList
bool_t Contains_NoCase(const char_t* pText, const char_t* pNeedle);

/* Start_Animation cuts straight to the new clip's first frame, which is what
	   the product Valtan still does. The preview blends the way CCharacter
	   already does so the animator judges motion rather than the seam. The
	   blend snapshot has to be taken before the track reset overwrites the
	   bones, hence the two calls in this order. Clips repeated back to back
	   keep their hard restart: the pose is identical, so there is nothing to
	   blend, and a re-strike is meant to read as a new strike. */
// 대표 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Activate_ValtanPatternPreviewItem
bool_t Start_PreviewClip(
	const shared_ptr<Engine::CModel>& pModel, const char_t* pClipName, const bool_t bLoop, const f32_t fBlendSeconds);

NS_END
using namespace AnimationToolDetail;
