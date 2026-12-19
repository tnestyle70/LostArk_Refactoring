#include "imgui.h"
#include "Client_StdDefines.h"
#include "Animation_Tool_Internal.h"
#include "ActionPresentationTimeline.h"
#include "ActorCatalog.h"
#include "AnimationPreviewAssets.h"
#include "Character.h"
#include "Model.h"
#include "ProjectDataRoot.h"
#include "RuntimeAssetRoot.h"
#include "SoundCueCatalog.h"
#include <charconv>
#include <cerrno>
#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <io.h>

NS_BEGIN(AnimationToolDetail)

const Client::ANIMATION_PREVIEW_ASSET* Find_PreviewAsset(const string_view name)
{
	// 판단 1. Client::ANIMATION_PREVIEW_ASSETS의 항목이 조건을 만족하면 &Asset을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const auto& Asset : Client::ANIMATION_PREVIEW_ASSETS)
	{
		if (Asset.pAssetName && name == Asset.pAssetName)
		{
			return &Asset;
		}
	}

	return nullptr;
}

// 같은 모델의 대형 연출만 보스 배율에 맞춘다. 카탈로그 값이 없으면 기존 미리보기 배율을 유지한다.
f32_t Large_SaydonPreviewMultiplier()
{
	const Client::BOSS_ACTOR_ENTRY* pBigSaydon = Client::CActorCatalog::Find_Boss("BOSS_KOUKUSAYDON_G2_BIG_SAYDON");
	const auto* asset = Find_PreviewAsset("MN_RPCT_06");

	// 판단 1. pBigSaydon->bodyModelPreScale가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (nullptr == pBigSaydon || nullptr == asset || !std::isfinite(pBigSaydon->bodyModelPreScale) ||
		pBigSaydon->bodyModelPreScale <= 0.f || asset->fPreviewScale <= 0.f)
	{
		OutputDebugStringA("[KoukuPreview] Big Saydon catalog scale is unavailable; preview scale preserved.\n");
		return 0.f;
	}

	return pBigSaydon->bodyModelPreScale / asset->fPreviewScale;
}

static char To_LowerAscii(const char c)
{
	return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
}

f32_t Resolve_LargeNamePreviewScale(const string_view name)
{
	// 판단 1. lower.find("large") != std::string::npos 조건을 만족하는 경우 Large_SaydonPreviewMultiplier()를 반환한다. 그 밖에는 1.f를 반환한다.
	if (name.find("\xEB\x8C\x80\xED\x98\x95") != string_view::npos)
	{
		return Large_SaydonPreviewMultiplier();
	}

	string lower(name);
	std::transform(lower.begin(), lower.end(), lower.begin(), To_LowerAscii);

	return lower.find("large") != string::npos ? Large_SaydonPreviewMultiplier() : 1.f;
}

// reference.Actions에서 iSourceActionId 값이 sourceActionId와 일치하는 항목을 찾는다.
f32_t Resolve_ActionPreviewScale(
	const Client::KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT& reference, const uint32_t sourceActionId)
{
	const auto action = std::ranges::find(
		reference.Actions,
		sourceActionId,
		&Client::KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE::iSourceActionId);

	return action != reference.Actions.end() ? Resolve_LargeNamePreviewScale(action->strDisplayName) : 1.f;
}

static bool Is_LowerHexDigit(const char_t Character)
{
	return (Character >= '0' && Character <= '9') || (Character >= 'a' && Character <= 'f');
}

// SHA-256 문자열이 64자리인지 확인하고 각 문자가 허용된 16진수 표기인지 검사한다.
bool_t Is_LowerSha256(const string_view strValue)
{
	return 64u == strValue.size() && std::all_of(strValue.begin(), strValue.end(), Is_LowerHexDigit);
}

static bool Is_AllowedIdCharacter(const char_t Character)
{
	return (Character >= 'a' && Character <= 'z') || (Character >= 'A' && Character <= 'Z') ||
		   (Character >= '0' && Character <= '9') || Character == '_' || Character == '-' || Character == '.';
}

// strValue의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
bool_t Is_StablePatternAuthoringId(const string_view strValue)
{
	return !strValue.empty() && strValue.size() <= 160u &&
		   std::all_of(strValue.begin(), strValue.end(), Is_AllowedIdCharacter);
}

// Path 경로를 바이너리 스트림 Stream으로 열어 읽는다.
bool_t Read_BoundedFile(
	const std::filesystem::path& Path, const std::uintmax_t iMaximumBytes, string& strOutBytes, string& strOutError)
{
	error_code Error;
	const std::uintmax_t iSize = std::filesystem::file_size(Path, Error);

	// 판단 1. CAnimation_Tool::Build_ValtanPatternCreateRequest에서 이 반환값을 받으면 strOutError 값을 갱신한다.
	if (Error || iSize > iMaximumBytes)
	{
		strOutError = Error ? "could not inspect " + Path.string() + ": " + Error.message()
							: "file exceeds the bounded diagnostic/input limit: " + Path.string();
		return false;
	}

	ifstream Stream(Path, std::ios::binary);

	if (!Stream)
	{
		strOutError = "could not open " + Path.string();
		return false;
	}

	strOutBytes.resize(static_cast<size_t>(iSize));

	if (0u != iSize && !Stream.read(strOutBytes.data(), static_cast<std::streamsize>(iSize)))
	{
		strOutError = "could not read " + Path.string();
		return false;
	}

	return true;
}

// 0u 값이 iLength와 같은 경우 또는 iLength 값이 Buffer.size() 이상인 경우 false를 반환한다.
bool_t Resolve_PythonExecutable(std::filesystem::path& Out, string& strOutError)
{
	vector<wchar_t> Buffer(32768u, L'\0');
	const DWORD iLength =
		SearchPathW(nullptr, L"python.exe", nullptr, static_cast<DWORD>(Buffer.size()), Buffer.data(), nullptr);

	// 판단 1. CAnimation_Tool::Start_ValtanPatternCreateCommand에서 이 반환값을 받으면 m_strValtanPatternCreateStatus 값을 갱신한다.
	if (0u == iLength || iLength >= Buffer.size())
	{
		strOutError = "python.exe was not found through the developer process PATH.";
		return false;
	}

	/* SearchPathW already returns an absolute executable path.  Do not ask
		   std::filesystem to resolve the target: WindowsApps App Execution Alias
		   reparse points can fail weakly_canonical() even though CreateProcessW
		   launches them correctly. */
	Out = std::filesystem::path(Buffer.data()).lexically_normal();

	if (Out.empty())
	{
		strOutError = "the resolved Python executable path is empty.";
		Out.clear();
		return false;
	}

	/* Microsoft Store Python is exposed through WindowsApps as a zero-byte
		   App Execution Alias reparse point.  It is a valid CreateProcessW
		   target, but std::filesystem::is_regular_file() reports false and used
		   to reject every Create Pattern request before the backend started. */
	const DWORD iAttributes = GetFileAttributesW(Out.c_str());

	if (INVALID_FILE_ATTRIBUTES == iAttributes || 0u != (iAttributes & FILE_ATTRIBUTE_DIRECTORY))
	{
		strOutError = "the resolved Python executable is missing or is a directory.";
		Out.clear();
		return false;
	}

	return true;
}

// strSoundEvent의 접두사를 "G_Voltan1_"와 비교해 문자열을 분류한다.
string_view ValtanSoundBankForEvent(const string_view strSoundEvent)
{
	if (strSoundEvent.starts_with("G_Voltan1_"))
	{
		return "S_Mob_G_Voltan1";
	}

	if (strSoundEvent.starts_with("G_Voltan2_"))
	{
		return "S_Mob_G_Voltan2";
	}

	return {};
}

// Variants가 비어 있는 경우 false를 반환한다. 입력 strSoundEvent와 "Valtan"를 Client::CSoundCueCatalog::Find_Variants에 전달한다.
bool_t IsValtanSoundAuthoringCandidate(const string& strSoundEvent)
{
	if (ValtanSoundBankForEvent(strSoundEvent).empty())
	{
		return false;
	}

	const vector<string>& Variants = Client::CSoundCueCatalog::Find_Variants("Valtan", strSoundEvent);

	// 판단 1. Variants에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (Variants.empty())
	{
		return false;
	}

	for (const string& strAssetId : Variants)
	{
		const std::filesystem::path Path = Client::CRuntimeAssetRoot::Resolve(strAssetId);
		error_code Error;

		if (Path.empty() || !std::filesystem::is_regular_file(Path, Error) || Error)
		{
			return false;
		}
	}

	return true;
}

// pModel->Get_AnimationName에 animation를 인자로 전달한다.
unordered_map<string, f32_t> CollectModelClipSourceDurationSeconds(const shared_ptr<Engine::CModel>& pModel)
{
	unordered_map<string, f32_t> durations;

	// 판단 1. pModel의 멤버 Get_NumAnimations에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pModel)
	{
		return durations;
	}

	const uint32_t animationCount = pModel->Get_NumAnimations();
	durations.reserve(animationCount);

	for (uint32_t animation = 0u; animation < animationCount; ++animation)
	{
		const char_t* const clipName = pModel->Get_AnimationName(animation);
		const f32_t ticksPerSecond = pModel->Get_AnimationTickPerSecond(animation);
		f32_t positionTicks = 0.f;
		f32_t durationTicks = 0.f;

		// 판단 2. ticksPerSecond는 뒤 계산의 분모다. 0으로 나눌 수 없는 경우를 계산 전에 분리한다.
		if (nullptr == clipName || '\0' == clipName[0] || ticksPerSecond <= 0.f ||
			!pModel->Get_AnimationProgress(animation, positionTicks, durationTicks) || durationTicks <= 0.f)
		{
			continue;
		}

		const f32_t sourceDurationSeconds = durationTicks / ticksPerSecond;

		if (std::isfinite(sourceDurationSeconds) && sourceDurationSeconds > 0.f)
		{
			durations.emplace(clipName, sourceDurationSeconds);
		}
	}

	return durations;
}

// Client::CActionPresentationTimeline::Validate_AuthoredSourceWindow에 resource.fDurationTicks, resource.fTicksPerSecond, 0u를 인자로 전달한다.
bool_t BuildStrictValtanNativeClipInventory(
	const vector<Client::COMPOSITION_ANIMATION_RESOURCE>& resources, VALTAN_NATIVE_CLIP_INVENTORY& Out, string& Status)
{
	Out.clear();

	for (const auto& resource : resources)
	{
		// 판단 1. 이번 순회가 찾는 이름은 "Valtan"다. resource.strTargetAssetName가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (resource.strTargetAssetName != "Valtan")
		{
			continue;
		}

		uint32_t roundedDurationMs = 0u;

		// 판단 2. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
		if (!Is_StablePatternAuthoringId(resource.strRuntimeClip) ||
			!Client::CActionPresentationTimeline::Validate_AuthoredSourceWindow(
				resource.fDurationTicks,
				resource.fTicksPerSecond,
				0u,
				0u,
				1.f,
				roundedDurationMs) ||
			roundedDurationMs == 0u)
		{
			Status = "Valtan physical Animation metadata is invalid: " + resource.strRuntimeClip + ".";
			Out.clear();
			return false;
		}

		if (!Out.emplace(
					resource.strRuntimeClip,
					VALTAN_NATIVE_CLIP_TIMING{resource.fDurationTicks, resource.fTicksPerSecond})
				 .second)
		{
			Status = "Valtan physical Animation metadata has an ambiguous clip: " + resource.strRuntimeClip + ".";
			Out.clear();
			return false;
		}
	}

	if (Out.empty())
	{
		Status = "Valtan physical Animation metadata is unavailable; refresh Animation Resources.";
		return false;
	}

	return true;
}

static bool Has_SameClipTiming(
	const Client::VALTAN_CLIP_OCCURRENCE_VIEW& A, const Client::VALTAN_CLIP_OCCURRENCE_VIEW& B)
{
	return A.strClipOccurrenceId == B.strClipOccurrenceId && A.strClipName == B.strClipName &&
		   A.strMappingBasis == B.strMappingBasis && A.iSourceStartMs == B.iSourceStartMs && A.iPlayMs == B.iPlayMs &&
		   A.fPlayRate == B.fPlayRate && A.bLoop == B.bLoop;
}

// 시퀀스의 역할·억제 여부와 클립 발생별 속성을 대조해 같은 애니메이션 저작 내용인지 판정한다.
bool_t SameValtanAnimationAuthoringSignature(
	const Client::VALTAN_STAGE_VIEW& Left, const Client::VALTAN_STAGE_VIEW& Right)
{
	if (Left.strSequenceRole != Right.strSequenceRole || Left.bSuppressAnimation != Right.bSuppressAnimation ||
		Left.ClipOccurrences.size() != Right.ClipOccurrences.size())
	{
		return false;
	}

	return std::equal(
		Left.ClipOccurrences.begin(),
		Left.ClipOccurrences.end(),
		Right.ClipOccurrences.begin(),
		Has_SameClipTiming);
}

// Stage.ClipOccurrences가 비어 있는 경우 false를 반환한다.
bool_t ValidateValtanStageNativeAnimationWindows(
	const Client::VALTAN_STAGE_VIEW& Stage, const VALTAN_NATIVE_CLIP_INVENTORY& Inventory, string& Status)
{
	if ("WAIT" == Stage.strSequenceRole)
	{
		if (!Stage.bSuppressAnimation || !Stage.ClipOccurrences.empty())
		{
			Status = "WAIT Stage " + Stage.strStageId +
					 " must remain Animation NONE. Create or select an ACTIVE Stage before assigning a Sequence.";
			return false;
		}

		return true;
	}

	if (Stage.bSuppressAnimation)
	{
		if (!Stage.ClipOccurrences.empty())
		{
			Status = "Animation NONE Stage " + Stage.strStageId + " cannot retain clip occurrences.";
			return false;
		}

		return true;
	}

	// 판단 1. Stage.ClipOccurrences에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (Stage.ClipOccurrences.empty())
	{
		Status = "Animation Stage " + Stage.strStageId + " has no native clip occurrence.";
		return false;
	}

	for (const Client::VALTAN_CLIP_OCCURRENCE_VIEW& Occurrence : Stage.ClipOccurrences)
	{
		const auto Native = Inventory.find(Occurrence.strClipName);

		// 판단 2. Inventory의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (Native == Inventory.end())
		{
			Status = "Animation Stage " + Stage.strStageId +
					 " references a clip absent from the physical Valtan Animation catalog: " + Occurrence.strClipName +
					 ".";
			return false;
		}

		uint32_t iRoundedRemainingMs = 0u;

		if (!Client::CActionPresentationTimeline::Validate_AuthoredSourceWindow(
				Native->second.fDurationTicks,
				Native->second.fTicksPerSecond,
				Occurrence.iSourceStartMs,
				Occurrence.iPlayMs,
				Occurrence.fPlayRate,
				iRoundedRemainingMs))
		{
			Status = "Animation Stage " + Stage.strStageId + " occurrence " + Occurrence.strClipOccurrenceId +
					 " escapes the admitted native source window for " + Occurrence.strClipName + ".";
			return false;
		}
	}

	return true;
}

// 직접 호출 · CAnimation_Tool::Render(Animation_Tool.cpp)
// CUSTOM_CHAIN_PROFILES를 순회해 조건에 맞는 항목의 &Profile를 반환한다. 찾지 못하면 nullptr다.
const CUSTOM_CHAIN_PROFILE* Find_CustomChainProfile(const string& strAssetName)
{
	// 판단 1. CUSTOM_CHAIN_PROFILES의 항목이 조건을 만족하면 &Profile을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const CUSTOM_CHAIN_PROFILE& Profile : CUSTOM_CHAIN_PROFILES)
	{
		if (strAssetName == Profile.pAssetName)
		{
			return &Profile;
		}
	}

	return nullptr;
}

// 직접 호출 · CAnimation_Tool::Adopt_AssetName(Animation_Tool.cpp)
// KOUKU_SAYDON_ACTION_PROFILES에서 찾은 항목 주소를 빌려준다. 검색이 컨테이너 끝에 도달했으면 nullptr를 반환한다.
const KOUKU_SAYDON_ACTION_PROFILE_CONTRACT* Find_KoukuSaydonActionProfile(const string_view strProfileId)
{
	const auto Found = std::ranges::find(
		KOUKU_SAYDON_ACTION_PROFILES,
		strProfileId,
		&KOUKU_SAYDON_ACTION_PROFILE_CONTRACT::pProfileId);

	return Found == KOUKU_SAYDON_ACTION_PROFILES.end() ? nullptr : &*Found;
}

// 직접 호출 · CAnimation_Tool::Adopt_AssetName(Animation_Tool.cpp)
// 선택 에셋에 대응하는 쿠크 액션 프로필을 계약 표에서 찾는다. 대응 항목이 없으면 nullptr다.
const KOUKU_SAYDON_ACTION_PROFILE_CONTRACT* Default_KoukuSaydonActionProfileForAsset(const string_view strAssetName)
{
	/* MN_RPCT_05 is the default for the shared 05/07 physical body. A
		   Resource Files request can still select the exact 07 alias. */
	for (const KOUKU_SAYDON_ACTION_PROFILE_CONTRACT& Profile : KOUKU_SAYDON_ACTION_PROFILES)
	{
		if (strAssetName == Profile.pPreviewAssetName)
		{
			return &Profile;
		}
	}

	return nullptr;
}

// 직접 호출 · CAnimation_Tool::Play_ValtanCompositionPattern(Animation_Tool_ValtanComposition.cpp)
// View.Gimmicks를 FindIn에 넘긴다.
const Client::VALTAN_PATTERN_VIEW* Find_ValtanPatternMaster(
	const Client::VALTAN_PATTERN_TREE_VIEW& View, const string_view strPatternId)
{
	// 판단 1. {&View.Rotation, &View.Gimmicks}의 항목이 조건을 만족하면 &pattern을 돌려준다. 끝까지 일치하지 않을 때의 결과는
	// nullptr이다.
	for (const auto* group : {&View.Rotation, &View.Gimmicks})
	{
		for (const auto& pattern : *group)
		{
			if (pattern.bAuthoringMasterManaged && pattern.strPatternId == strPatternId)
			{
				return &pattern;
			}
		}
	}

	return nullptr;
}

// strStageKind가 "WINDUP"인 분기에서는 eOutAction에 WORLD_ENTITY_ACTION::PATTERN_WINDUP를 기록한다.
bool_t Try_ResolveValtanArenaPatternAction(
	const string_view strStageKind, LostArk::Shared::WORLD_ENTITY_ACTION& eOutAction)
{
	using LostArk::Shared::WORLD_ENTITY_ACTION;

	// 판단 1. 편집기의 단계 이름을 서버의 행동 상태로 해석한다. 예고·실행·회복 단계 중 어느 상태로 표시할지를 이 경계에서 정한다.
	if ("WINDUP" == strStageKind)
	{
		eOutAction = WORLD_ENTITY_ACTION::PATTERN_WINDUP;
	}
	else if ("ACTIVE" == strStageKind || "GROGGY" == strStageKind)
	{
		eOutAction = WORLD_ENTITY_ACTION::PATTERN_ACTIVE;
	}
	else if ("RECOVERY" == strStageKind || "PART_BREAK" == strStageKind)
	{
		eOutAction = WORLD_ENTITY_ACTION::PATTERN_RECOVERY;
	}
	else
	{
		return false;
	}

	return true;
}

// 현재 문자의 공백·탭을 건너뛰어 다음 토큰 시작 위치로 포인터를 옮긴다.
void Skip_Space(const char_t*& p)
{
	while (' ' == *p || '\t' == *p)
	{
		++p;
	}
}

bool_t Read_Quoted(const char_t*& p, string& out)
{
	Skip_Space(p);

	if ('\"' != *p)
	{
		return false;
	}

	++p;
	out.clear();

	while ('\0' != *p && '\"' != *p)
	{
		out.push_back(*p++);
	}

	// 판단 1. 문자열 끝에 닿는 것과 닫는 따옴표를 읽는 것은 다른 결과다. 닫히지 않은 토큰은 값으로 넘기지 않는다.
	if ('\"' != *p)
	{
		return false;
	}

	++p;

	return true;
}

bool_t Read_Token(const char_t*& p, string& out)
{
	Skip_Space(p);
	out.clear();

	while ('\0' != *p && ' ' != *p && '\t' != *p && '\r' != *p && '\n' != *p)
	{
		out.push_back(*p++);
	}

	return !out.empty();
}

/* key=value, where value may be quoted so paths with spaces survive. */
bool_t Read_Pair(const char_t*& p, string& key, string& value)
{
	Skip_Space(p);
	key.clear();

	while ('\0' != *p && '=' != *p && ' ' != *p && '\t' != *p && '\r' != *p && '\n' != *p)
	{
		key.push_back(*p++);
	}

	// 판단 1. 등호 앞에서 비어 있지 않은 키가 확인되어야 오른쪽 바이트를 그 키의 값으로 읽을 수 있다.
	if ('=' != *p || key.empty())
	{
		return false;
	}

	++p;

	value.clear();

	if ('\"' == *p)
	{
		++p;

		while ('\0' != *p && '\"' != *p)
		{
			value.push_back(*p++);
		}

		if ('\"' != *p)
		{
			return false;
		}

		++p;
	}
	else
	{
		while ('\0' != *p && ' ' != *p && '\t' != *p && '\r' != *p && '\n' != *p)
		{
			value.push_back(*p++);
		}
	}

	return true;
}

// text가 비어 있는 경우 false를 반환한다.
bool_t Parse_Integer(const string& text, int32_t& outValue)
{
	// 판단 1. text에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (text.empty())
	{
		return false;
	}

	const char_t* begin = text.data();
	const char_t* end = begin + text.size();
	const auto result = std::from_chars(begin, end, outValue);

	return std::errc{} == result.ec && result.ptr == end;
}

// text가 비어 있는 경우 false를 반환한다.
bool_t Parse_Float(const string& text, f32_t& outValue)
{
	// 판단 1. text에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (text.empty())
	{
		return false;
	}

	char_t* pEnd = nullptr;
	outValue = std::strtof(text.c_str(), &pEnd);

	return pEnd == text.c_str() + text.size() && std::isfinite(outValue);
}

// 공백 뒤에 문자열 종료나 줄 끝이 아닌 문자가 남아 있는지 검사한다.
bool_t Has_RemainingToken(const char_t* p)
{
	Skip_Space(p);
	return '\0' != *p && '\r' != *p && '\n' != *p;
}

// text에서 "\"\r\n"에 포함된 문자가 처음 나타나는 위치를 찾아 입력이 허용되는지 판정한다.
bool_t Is_SafeQuotedText(const string& text)
{
	return string::npos == text.find_first_of("\"\r\n");
}

bool_t Parse_CommaSeparatedStableTokens(const string& Text, vector<string>& Out)
{
	Out.clear();
	size_t iStart = 0u;

	while (iStart <= Text.size())
	{
		const size_t iComma = Text.find(',', iStart);
		const string Token = Text.substr(iStart, string::npos == iComma ? string::npos : iComma - iStart);

		// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
		if (!Is_StablePatternAuthoringId(Token))
		{
			return false;
		}

		Out.push_back(Token);

		if (Out.size() > 64u || string::npos == iComma)
		{
			break;
		}

		iStart = iComma + 1u;
	}

	return !Out.empty() && Out.size() <= 64u;
}

bool_t Parse_CommaSeparatedNonnegativeSeconds(const string& Text, vector<f32_t>& Out)
{
	Out.clear();
	size_t iStart = 0u;

	while (iStart <= Text.size())
	{
		const size_t iComma = Text.find(',', iStart);
		const string Token = Text.substr(iStart, string::npos == iComma ? string::npos : iComma - iStart);
		f32_t fSeconds = 0.f;

		// 판단 1. Out.push_back도 fSeconds를 사용하므로 먼저 Parse_Float의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!Parse_Float(Token, fSeconds) || fSeconds < 0.f || fSeconds > 600.f)
		{
			return false;
		}

		Out.push_back(fSeconds);

		if (Out.size() > 64u || string::npos == iComma)
		{
			break;
		}

		iStart = iComma + 1u;
	}

	return !Out.empty() && Out.size() <= 64u;
}

static bool_t Read_SequenceHeader(
	string& Status,
	ifstream& Stream,
	const char_t* const pExpectedMagic,
	const int32_t iExpectedVersion,
	int32_t& iOutCount)
{
	string Line;

	// 판단 1. Load_ValtanCompositionSequenceLibrary에서 이 반환값을 받으면 Staged.reserve 단계에 들어가기 전에 반환한다.
	if (!std::getline(Stream, Line))
	{
		return false;
	}

	const char_t* p = Line.c_str();
	string Magic;
	string Version;
	string Owner;
	string Count;
	int32_t iVersion = 0;

	if (!Read_Token(p, Magic) || !Read_Token(p, Version) || !Read_Quoted(p, Owner) || !Read_Token(p, Count) ||
		Has_RemainingToken(p) || !Parse_Integer(Version, iVersion) || !Parse_Integer(Count, iOutCount) ||
		Magic != pExpectedMagic || iVersion != iExpectedVersion || "Valtan" != Owner || iOutCount < 1 ||
		iOutCount > 4096)
	{
		Status = string(pExpectedMagic) + " header is malformed or does not name Valtan.";
		return false;
	}

	return true;
}

bool_t Load_ValtanCompositionSequenceLibrary(
	vector<Client::CAnimation_Tool::COMPOSITION_SEQUENCE_VIEW>& Out, string& Status)
{
	using SEQUENCE_VIEW = Client::CAnimation_Tool::COMPOSITION_SEQUENCE_VIEW;
	using CLIP_VIEW = Client::CAnimation_Tool::COMPOSITION_SEQUENCE_CLIP_VIEW;
	const std::filesystem::path Root = Client::CProjectDataRoot::Resolve(L"Animation/Reference/Valtan");
	const std::filesystem::path SequencePath = Root / L"Valtan.clipseq";
	const std::filesystem::path CutPath = Root / L"Valtan.clipcuts";
	ifstream SequenceFile(SequencePath, std::ios::binary);
	ifstream CutFile(CutPath, std::ios::binary);

	if (Root.empty() || !SequenceFile || !CutFile)
	{
		Status = "Valtan Sequence library is missing its .clipseq or .clipcuts source.";
		return false;
	}

	int32_t iSequenceCount = 0;

	// 판단 1. std::getline도 SequenceFile를 사용하므로 먼저 Read_SequenceHeader의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Read_SequenceHeader(Status, SequenceFile, "LOSTARK_CLIP_SEQ", 2, iSequenceCount))
	{
		return false;
	}

	vector<SEQUENCE_VIEW> Staged;
	Staged.reserve(static_cast<size_t>(iSequenceCount));
	map<pair<int32_t, int32_t>, size_t> SequenceByKey;
	string Line;

	for (int32_t iRow = 0; iRow < iSequenceCount; ++iRow)
	{
		if (!std::getline(SequenceFile, Line))
		{
			Status = "Valtan.clipseq ended before its declared row count.";
			return false;
		}

		const char_t* p = Line.c_str();
		string Action;
		string DisplayName;
		int32_t iAction = 0;

		if (!Read_Token(p, Action) || !Read_Quoted(p, DisplayName) || !Parse_Integer(Action, iAction) || iAction <= 0 ||
			!Is_SafeQuotedText(DisplayName) || DisplayName.empty())
		{
			Status = "Valtan.clipseq contains a malformed action identity/name row.";
			return false;
		}

		SEQUENCE_VIEW Sequence;
		Sequence.iSkillId = iAction;
		bool_t bSawSequence = false;
		bool_t bSawMode = false;
		bool_t bSawClips = false;
		vector<string> Clips;
		string Key;
		string Value;

		while (Read_Pair(p, Key, Value))
		{
			if ("seq" == Key && !bSawSequence)
			{
				bSawSequence = Parse_Integer(Value, Sequence.iSequenceIndex) && Sequence.iSequenceIndex >= 0;
			}
			else if ("mode" == Key && !bSawMode)
			{
				bSawMode = "COMBO" == Value || "HOLD" == Value || "SEQUENCE" == Value;
				Sequence.strMode = Value;
			}
			else if ("clips" == Key && !bSawClips)
			{
				bSawClips = Parse_CommaSeparatedStableTokens(Value, Clips);
			}
			else
			{
				Status = "Valtan.clipseq contains a duplicate or unknown field.";
				return false;
			}
		}

		if (Has_RemainingToken(p) || !bSawSequence || !bSawMode || !bSawClips ||
			!SequenceByKey.emplace(pair{Sequence.iSkillId, Sequence.iSequenceIndex}, Staged.size()).second)
		{
			Status = "Valtan.clipseq sequence row is incomplete or duplicated.";
			return false;
		}

		Sequence.strDisplayName = std::move(DisplayName);
		Sequence.strStableId =
			"Valtan:" + std::to_string(Sequence.iSkillId) + ":" + std::to_string(Sequence.iSequenceIndex);
		Sequence.strCategory = "Valtan";
		Sequence.strProfileId = "Valtan";
		Sequence.bValtanPatternCompatible = true;
		Sequence.Clips.reserve(Clips.size());

		// 판단 2. Sequence.Clips에 넣을 값은 Clips의 각 항목에서 가져온다.
		for (string& Clip : Clips)
		{
			CLIP_VIEW View;
			View.strClipName = std::move(Clip);
			Sequence.Clips.push_back(std::move(View));
		}

		Staged.push_back(std::move(Sequence));
	}

	while (std::getline(SequenceFile, Line))
	{
		if (Line.find_first_not_of(" \t\r\n") != string::npos)
		{
			Status = "Valtan.clipseq contains rows beyond its declared count.";
			return false;
		}
	}

	int32_t iCutCount = 0;

	if (!Read_SequenceHeader(Status, CutFile, "LOSTARK_CLIP_CUTS", 1, iCutCount) || iCutCount != iSequenceCount)
	{
		Status = "Valtan.clipcuts does not match the Sequence catalog count.";
		return false;
	}

	map<pair<int32_t, int32_t>, vector<f32_t>> CutsByKey;

	for (int32_t iRow = 0; iRow < iCutCount; ++iRow)
	{
		if (!std::getline(CutFile, Line))
		{
			Status = "Valtan.clipcuts ended before its declared row count.";
			return false;
		}

		const char_t* p = Line.c_str();
		string Action;
		int32_t iAction = 0;
		int32_t iSequence = -1;
		bool_t bSawSequence = false;
		bool_t bSawCuts = false;
		vector<f32_t> Cuts;

		if (!Read_Token(p, Action) || !Parse_Integer(Action, iAction) || iAction <= 0)
		{
			Status = "Valtan.clipcuts contains a malformed action identity.";
			return false;
		}

		string Key;
		string Value;

		while (Read_Pair(p, Key, Value))
		{
			if ("seq" == Key && !bSawSequence)
			{
				bSawSequence = Parse_Integer(Value, iSequence) && iSequence >= 0;
			}
			else if ("cuts" == Key && !bSawCuts)
			{
				bSawCuts = Parse_CommaSeparatedNonnegativeSeconds(Value, Cuts);
			}
			else
			{
				Status = "Valtan.clipcuts contains a duplicate or unknown field.";
				return false;
			}
		}

		// 판단 3. CutsByKey의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (Has_RemainingToken(p) || !bSawSequence || !bSawCuts ||
			!CutsByKey.emplace(pair{iAction, iSequence}, std::move(Cuts)).second)
		{
			Status = "Valtan.clipcuts row is incomplete or duplicated.";
			return false;
		}
	}

	for (SEQUENCE_VIEW& Sequence : Staged)
	{
		const auto Cuts = CutsByKey.find({Sequence.iSkillId, Sequence.iSequenceIndex});

		// 판단 4. CutsByKey의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (Cuts == CutsByKey.end() || Cuts->second.size() != Sequence.Clips.size())
		{
			Status = "Valtan Sequence has no exact per-clip source timing: " + std::to_string(Sequence.iSkillId) + "/" +
					 std::to_string(Sequence.iSequenceIndex) + ".";
			return false;
		}

		vector<CLIP_VIEW> TimedClips;
		TimedClips.reserve(Sequence.Clips.size());

		for (size_t iClip = 0u; iClip < Sequence.Clips.size(); ++iClip)
		{
			/* Extracted 0.000 cuts are explicit skipped source steps, not a
				   malformed Sequence and not a zero-duration authoring slot. Keep
				   the exact positional join above, then omit only those markers from
				   the model-independent composition view. */
			if (Cuts->second[iClip] <= 0.f)
			{
				continue;
			}

			CLIP_VIEW Clip = std::move(Sequence.Clips[iClip]);
			Clip.iDurationMs = static_cast<uint32_t>(std::llround(static_cast<double>(Cuts->second[iClip]) * 1000.0));

			if (0u == Clip.iDurationMs)
			{
				Status = "Valtan Sequence contains a positive cut below one millisecond: " +
						 std::to_string(Sequence.iSkillId) + "/" + std::to_string(Sequence.iSequenceIndex) + ".";
				return false;
			}

			Clip.bUsesNativeDuration = false;
			TimedClips.push_back(std::move(Clip));
		}

		// 판단 5. TimedClips에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
		if (TimedClips.empty())
		{
			Status = "Valtan Sequence contains only skipped source steps: " + std::to_string(Sequence.iSkillId) + "/" +
					 std::to_string(Sequence.iSequenceIndex) + ".";
			return false;
		}

		Sequence.Clips = std::move(TimedClips);
	}

	Out = std::move(Staged);
	Status = "Loaded " + std::to_string(Out.size()) +
			 " exact Valtan source Sequences from .clipseq + .clipcuts (model-independent).";

	return true;
}

// 호출 위치 · AnimationToolDetail::Load_KoukuSaydonCompositionSequenceLibrary
// strProfileId, strDisplayName를 Client::CKoukuSaydonAnimationActionDocument의 Resolve_ActionCategory에 넘겨 그 결과를 반환한다.
const char_t* Resolve_ActionCompositionCategory(const string_view strProfileId, const string_view strDisplayName)
{
	/* RPCZ contains both ordinary and explicitly designer-labelled large
		   Kouku actions. RPCT_07 is the Kouku/Saydon combined planner body and
		   remains under Kouku; the 05/06 bodies carry Saydon and large-Saydon
		   authored names. Never infer a category from a model file scan. */
	return Client::CKoukuSaydonAnimationActionDocument::Resolve_ActionCategory(strProfileId, strDisplayName);
}

// SourceClips 항목을 정렬해 후속 작업에 넘긴다.
bool_t Load_KoukuSaydonCompositionSequenceLibrary(
	vector<Client::CAnimation_Tool::COMPOSITION_SEQUENCE_VIEW>& Out, string& Status)
{
	using SEQUENCE_VIEW = Client::CAnimation_Tool::COMPOSITION_SEQUENCE_VIEW;
	using CLIP_VIEW = Client::CAnimation_Tool::COMPOSITION_SEQUENCE_CLIP_VIEW;
	using BINDING_KEY = tuple<uint32_t, string, string>;

	vector<SEQUENCE_VIEW> Staged;

	for (const KOUKU_SAYDON_ACTION_PROFILE_CONTRACT& Profile : KOUKU_SAYDON_ACTION_PROFILES)
	{
		const std::filesystem::path ReferencePath =
			Client::CKoukuSaydonAnimationActionDocument::Resolve_ReferencePath(Profile.pProfileId);
		const std::filesystem::path AuthoredPath =
			Client::CKoukuSaydonAnimationActionDocument::Resolve_AuthoredPath(Profile.pProfileId);
		string ReferenceBytes;
		string AuthoredBytes;

		if (ReferencePath.empty() || AuthoredPath.empty() ||
			!Read_BoundedFile(ReferencePath, 16u * 1024u * 1024u, ReferenceBytes, Status) ||
			!Read_BoundedFile(AuthoredPath, 8u * 1024u * 1024u, AuthoredBytes, Status))
		{
			Status = "Action Composition catalog could not read " + string(Profile.pProfileId) + ": " + Status;
			return false;
		}

		Client::KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT Reference;
		Client::KOUKU_SAYDON_ANIMATION_ACTION_AUTHORED_DOCUMENT Authored;

		if (!Client::CKoukuSaydonAnimationActionDocument::Parse_ReferenceText(ReferenceBytes, Reference, Status) ||
			!Client::CKoukuSaydonAnimationActionDocument::Parse_AuthoredText(AuthoredBytes, Authored, Status))
		{
			Status = "Action Composition catalog rejected " + string(Profile.pProfileId) + ": " + Status;
			return false;
		}

		/* This browser is model-independent, so its exact typed source documents
			   provide the bounded candidate clip set. Physical CModel admission still
			   happens after the profile is opened in Animation Tool. */
		vector<string> SourceClips;

		// 판단 1. SourceClips에 넣을 값은 Reference.Actions의 각 항목에서 가져온다.
		for (const Client::KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE& Action : Reference.Actions)
		{
			// 판단 1-1. SourceClips에 넣을 값은 Action.Stages의 각 항목에서 가져온다.
			for (const Client::KOUKU_SAYDON_ANIMATION_ACTION_STAGE_REFERENCE& Stage : Action.Stages)
			{
				// 판단 1-1-1. SourceClips에 넣을 값은 Stage.Slots의 각 항목에서 가져온다.
				for (const Client::KOUKU_SAYDON_ANIMATION_ACTION_SLOT_REFERENCE& Slot : Stage.Slots)
				{
					SourceClips.push_back(Slot.strRuntimeClip);
				}
			}
		}

		for (const Client::KOUKU_SAYDON_ANIMATION_ACTION_BINDING& Binding : Authored.Bindings)
		{
			SourceClips.push_back(Binding.strRuntimeClip);
		}

		std::sort(SourceClips.begin(), SourceClips.end());
		SourceClips.erase(std::unique(SourceClips.begin(), SourceClips.end()), SourceClips.end());

		if (!Client::CKoukuSaydonAnimationActionDocument::Validate_Authored(
				Authored,
				Reference,
				Profile.pProfileId,
				Profile.pModelAssetId,
				SourceClips,
				Status))
		{
			Status = "Action Composition catalog rejected " + string(Profile.pProfileId) + ": " + Status;
			return false;
		}

		map<BINDING_KEY, const Client::KOUKU_SAYDON_ANIMATION_ACTION_BINDING*> BindingBySlot;

		for (const Client::KOUKU_SAYDON_ANIMATION_ACTION_BINDING& Binding : Authored.Bindings)
		{
			BindingBySlot.emplace(
				BINDING_KEY{Binding.iSourceActionId, Binding.strStageId, Binding.strSlotId},
				&Binding);
		}

		for (const Client::KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE& Action : Reference.Actions)
		{
			if ("REVIEW_CANDIDATE" != Action.strReviewStatus ||
				Action.iSourceActionId > static_cast<uint32_t>((numeric_limits<int32_t>::max)()))
			{
				continue;
			}

			SEQUENCE_VIEW Sequence;
			Sequence.iSkillId = static_cast<int32_t>(Action.iSourceActionId);
			Sequence.iSequenceIndex = 0;
			Sequence.strStableId = string(Profile.pProfileId) + ":" + std::to_string(Action.iSourceActionId);
			Sequence.strCategory = Resolve_ActionCompositionCategory(Profile.pProfileId, Action.strDisplayName);
			Sequence.strProfileId = Profile.pProfileId;
			Sequence.strDisplayName = Action.strDisplayName;
			Sequence.strMode = "ACTION";
			Sequence.bValtanPatternCompatible = false;

			for (const Client::KOUKU_SAYDON_ANIMATION_ACTION_STAGE_REFERENCE& Stage : Action.Stages)
			{
				for (const Client::KOUKU_SAYDON_ANIMATION_ACTION_SLOT_REFERENCE& Slot : Stage.Slots)
				{
					const auto Binding =
						BindingBySlot.find(BINDING_KEY{Action.iSourceActionId, Stage.strStageId, Slot.strSlotId});
					CLIP_VIEW Clip;

					// 판단 2. BindingBySlot의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 Clip.strClipName에 Slot.strRuntimeClip 값을 저장한다.
					if (Binding == BindingBySlot.end())
					{
						Clip.strClipName = Slot.strRuntimeClip;
						Clip.iDurationMs = Slot.iPlayMs;
					}
					else
					{
						Clip.strClipName = Binding->second->strRuntimeClip;
						Clip.iDurationMs = Binding->second->iPlayMs;
					}

					Clip.bUsesNativeDuration = false;
					Sequence.Clips.push_back(std::move(Clip));
				}
			}

			/* HOLDOUT and slot-less planner rows stay in their owning Animation
				   Tool for inspection; they are not meaningful selectable Sequences. */
			if (!Sequence.Clips.empty())
			{
				Staged.push_back(std::move(Sequence));
			}
		}
	}

	Out.insert(Out.end(), std::make_move_iterator(Staged.begin()), std::make_move_iterator(Staged.end()));

	return true;
}

// pText가 null인 경우 false를 반환한다.
bool_t Contains_NoCase(const char_t* pText, const char_t* pNeedle)
{
	if (nullptr == pText)
	{
		return false;
	}

	// 판단 1. 빈 검색어는 첫 위치에서 이미 일치한다. 실제 검색어가 있을 때만 원문을 한 글자씩 옮겨 비교한다.
	if ('\0' == pNeedle[0])
	{
		return true;
	}

	for (const char_t* p = pText; *p != '\0'; ++p)
	{
		const char_t* a = p;
		const char_t* b = pNeedle;

		while (*a != '\0' && *b != '\0' &&
			   tolower(static_cast<unsigned char>(*a)) == tolower(static_cast<unsigned char>(*b)))
		{
			++a;
			++b;
		}

		if ('\0' == *b)
		{
			return true;
		}
	}

	return false;
}

/* Start_Animation cuts straight to the new clip's first frame, which is what
	   the product Valtan still does. The preview blends the way CCharacter
	   already does so the animator judges motion rather than the seam. The
	   blend snapshot has to be taken before the track reset overwrites the
	   bones, hence the two calls in this order. Clips repeated back to back
	   keep their hard restart: the pose is identical, so there is nothing to
	   blend, and a re-strike is meant to read as a new strike. */
// pModel가 null인 경우 또는 pClipName가 null인 경우 false를 반환한다. pModel에 Set_Animation를 전달한다. 이 단계에 사용하는 인자는 pClipName, bLoop, fBlendSeconds이다.
bool_t Start_PreviewClip(
	const shared_ptr<Engine::CModel>& pModel, const char_t* pClipName, const bool_t bLoop, const f32_t fBlendSeconds)
{
	// 판단 1. pModel의 멤버 Set_Animation에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pModel || nullptr == pClipName)
	{
		return false;
	}

	if (fBlendSeconds > 0.f)
	{
		pModel->Set_Animation(pClipName, bLoop, fBlendSeconds);
	}

	return pModel->Start_Animation(pClipName, bLoop);
}

NS_END
