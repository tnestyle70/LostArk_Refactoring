// 발탄 이펙트 cue 문서를 해석하고 패턴·애니메이션·리소스 연결을 검증해 제품 재생과 사전 준비에 제공한다.

#include "ValtanPatternEffectCueDocument.h"
#include "Client_StdDefines.h"
#include "Loading_BossValtanAnimationBinding.h"
#include "DataJson.h"
#include "Loading_EffectCatalog.h"
#include "EncounterPatternReference.h"
#include "ProjectDataRoot.h"
#include <cctype>

NS_BEGIN(ValtanPatternEffectCueDocumentDetail)
constexpr string_view SCHEMA = "lostark.valtan-pattern-effect-cues";
constexpr string_view V1_ALIAS_SCHEMA = "lostark.valtan-pattern-effect-v1-aliases";
constexpr uint32_t V1_ALIAS_FORMAT_VERSION = 1u;
constexpr uint32_t V2_FORMAT_VERSION = 2u;
constexpr uint32_t V3_FORMAT_VERSION = 3u;
constexpr uint32_t FORMAT_VERSION = 4u;
constexpr string_view OWNER_ARCHETYPE_ID = "BOSS_VALTAN";
constexpr size_t MAX_CUE_COUNT = 512u;
constexpr f32_t MAX_POSITION_MAGNITUDE = 100000.f;
constexpr f32_t MAX_ROTATION_MAGNITUDE = 360000.f;
constexpr f32_t MAX_SCALE = 1000.f;
constexpr string_view PATTERN_TARGET_SNAPSHOT_ANCHOR = "pattern.target.snapshot";
constexpr string_view ARENA_CENTER_ANCHOR = "arena.center";
constexpr string_view ARENA_CENTER_FACING_ANCHOR = "arena.center.facing";
constexpr string_view ARENA_CENTER_TARGET_FOLLOW_ANCHOR = "arena.center.target-follow";

// 패턴 시작 시 대상을 고정하는 최근접·무작위 생존·후방 무작위 생존 정책 문자열만 허용한다.
bool_t Is_LockedPatternTargetPolicy(const string_view Policy)
{
	return Policy == "LOCK_NEAREST_ON_START" || Policy == "LOCK_RANDOM_ALIVE_ON_START" ||
		   Policy == "LOCK_RANDOM_ALIVE_BEHIND_ON_START";
}

// 판단 1. 허용한 선택 키가 실제로 있을 때만 칸을 더한다. 필수 키 누락과 오타로 생긴 낯선 키를 함께 잡는다.
bool_t Is_ExactObject(
	const DATA_JSON_VALUE& Value, const initializer_list<const char_t*> RequiredKeys, const size_t iOptionalCount = 0u)
{
	if (!Value.Is_Object() || Value.Get_Object().size() != RequiredKeys.size() + iOptionalCount)
	{
		return false;
	}

	for (const char_t* pKey : RequiredKeys)
	{
		if (nullptr == Value.Find(pKey))
		{
			return false;
		}
	}

	return true;
}

// 한 행은 하나의 시계만 사용한다. 예를 들어 단계 기준 행에 sourceStartMs를 함께 쓰면 어느 쪽도 채택하지 않는다.
bool_t Has_CueSchema(const DATA_JSON_VALUE& Value, const uint32_t iVersion)
{
	size_t iOptionalCount = nullptr != Value.Find("playbackOffsetMs") ? 1u : 0u;

	if (iVersion >= V3_FORMAT_VERSION && nullptr != Value.Find("scalePolicy"))
	{
		++iOptionalCount;
	}

	// 판단 1. V4의 단계 시계에는 클립 ID가 없다. 자연 종료라면 stageEndMs를 생략해도 된다.
	if (nullptr != Value.Find("timingBasis"))
	{
		if (nullptr != Value.Find("stageEndMs"))
		{
			++iOptionalCount;
		}

		return FORMAT_VERSION == iVersion && Is_ExactObject(
												 Value,
												 {"bindingId",
												  "occurrenceId",
												  "patternId",
												  "stageId",
												  "actionId",
												  "timingBasis",
												  "stageOffsetMs",
												  "effectAssetId",
												  "anchorSlotId",
												  "followPolicy",
												  "stopPolicy",
												  "repeatPolicy",
												  "localTransform"},
												 iOptionalCount);
	}

	// 판단 2. V1은 한 행동에 클립 하나만 허용했다. 발생 ID와 반복 정책은 변환할 때 복원한다.
	if (1u == iVersion)
	{
		return Is_ExactObject(
			Value,
			{"bindingId",
			 "patternId",
			 "stageId",
			 "actionId",
			 "effectAssetId",
			 "anchorSlotId",
			 "followPolicy",
			 "stopPolicy",
			 "startMs",
			 "endMs",
			 "localTransform"},
			iOptionalCount);
	}

	return Is_ExactObject(
		Value,
		{"bindingId",
		 "occurrenceId",
		 "patternId",
		 "stageId",
		 "actionId",
		 "clipOccurrenceId",
		 "effectAssetId",
		 "anchorSlotId",
		 "followPolicy",
		 "stopPolicy",
		 "repeatPolicy",
		 "sourceStartMs",
		 "sourceEndMs",
		 "localTransform"},
		iOptionalCount);
}

// 저장 ID는 경로나 표시 문구와 구분한다. 아래 중복 검사에서 조합 키의 구분자로 쓰는 줄바꿈도 들어올 수 없다.
bool_t Is_StableId(const string_view Value)
{
	if (Value.empty() || Value.size() > 160u)
	{
		return false;
	}

	for (const char_t Character : Value)
	{
		if (0 == std::isalnum(static_cast<unsigned char>(Character)) && Character != '_' && Character != '-' &&
			Character != '.')
		{
			return false;
		}
	}

	return true;
}

// 큐와 대체 자산 모두 문자열을 저장 ID로 쓰므로 같은 길이와 문자 제한을 적용한다.
bool_t Read_String(const DATA_JSON_VALUE& Parent, const char_t* pKey, string& strOutValue)
{
	const DATA_JSON_VALUE* pValue = Parent.Find(pKey);

	if (nullptr == pValue || !pValue->Is_String() || !Is_StableId(pValue->Get_String()))
	{
		return false;
	}

	strOutValue = pValue->Get_String();

	return true;
}

// 버전과 밀리초를 정수 그대로 읽는다. 소수점을 버리면 종료 시각과 시작 시각이 같아질 수 있다.
bool_t Read_Unsigned(const DATA_JSON_VALUE& Parent, const char_t* pKey, const uint32_t iMaximum, uint32_t& iOutValue)
{
	const DATA_JSON_VALUE* pValue = Parent.Find(pKey);

	if (nullptr == pValue || !pValue->Is_Number())
	{
		return false;
	}

	const double Number = pValue->Get_Number();

	// 판단 1. 음수·비정상 값과 호출자가 정한 상한을 벗어나는 수는 부호 없는 정수로 바꾸기 전에 거절한다.
	if (!std::isfinite(Number) || Number < 0.0 || Number > static_cast<double>(iMaximum) ||
		std::floor(Number) != Number)
	{
		return false;
	}

	iOutValue = static_cast<uint32_t>(Number);

	return true;
}

// 대표 호출 위치 · ValtanPatternEffectCueDocumentDetail::Read_Transform
// 이펙트 위치·회전·크기 설정에 필요한 세 성분을 읽어 벡터를 구성한다.
bool_t Read_Float3(
	const DATA_JSON_VALUE& Parent, const char_t* pKey, const f32_t fMaximumMagnitude, float3_t& vOutValue)
{
	const DATA_JSON_VALUE* pValue = Parent.Find(pKey);

	// 판단 1. 빠진 축을 0으로 채우면 회전이 달라지거나 배율이 사라진다. 세 축을 모두 검증한 뒤 한 번에 옮긴다.
	if (nullptr == pValue || !pValue->Is_Array() || 3u != pValue->Get_Array().size())
	{
		return false;
	}

	f32_t Components[3]{};

	for (size_t iComponent = 0u; iComponent < 3u; ++iComponent)
	{
		const DATA_JSON_VALUE& Component = pValue->Get_Array()[iComponent];

		if (!Component.Is_Number() || !std::isfinite(Component.Get_Number()) ||
			std::abs(Component.Get_Number()) > fMaximumMagnitude)
		{
			return false;
		}

		Components[iComponent] = static_cast<f32_t>(Component.Get_Number());
	}

	vOutValue = {Components[0], Components[1], Components[2]};

	return true;
}

// 앵커 기준의 위치와 회전각(도), 양수 배율을 보관한다. 월드 위치는 발생 시점의 앵커가 결정한다.
bool_t Read_Transform(const DATA_JSON_VALUE& Parent, EFFECT_TRANSFORM_DESC& OutTransform)
{
	const DATA_JSON_VALUE* pTransform = Parent.Find("localTransform");

	if (nullptr == pTransform || !Is_ExactObject(*pTransform, {"position", "rotationDegrees", "scale"}) ||
		!Read_Float3(*pTransform, "position", MAX_POSITION_MAGNITUDE, OutTransform.vPosition) ||
		!Read_Float3(*pTransform, "rotationDegrees", MAX_ROTATION_MAGNITUDE, OutTransform.vRotationDegrees) ||
		!Read_Float3(*pTransform, "scale", MAX_SCALE, OutTransform.vScale))
	{
		return false;
	}

	return OutTransform.vScale.x > 0.f && OutTransform.vScale.y > 0.f && OutTransform.vScale.z > 0.f;
}

// follow는 앵커 움직임을 계속 따르고 snapshot은 처음 구한 자세를 유지한다.
bool_t Read_FollowPolicy(const DATA_JSON_VALUE& Parent, EFFECT_FOLLOW_POLICY& eOutPolicy)
{
	const DATA_JSON_VALUE* pValue = Parent.Find("followPolicy");

	if (nullptr == pValue || !pValue->Is_String())
	{
		return false;
	}

	if ("follow" == pValue->Get_String())
	{
		eOutPolicy = EFFECT_FOLLOW_POLICY::FOLLOW;
	}
	else if ("snapshot" == pValue->Get_String())
	{
		eOutPolicy = EFFECT_FOLLOW_POLICY::SNAPSHOT;
	}
	else
	{
		return false;
	}

	return true;
}

// natural은 자산의 재생 길이를 사용한다. cue_end는 문서의 종료 시각이 있어야 하므로 Read_CueEnd에서 다시 검사한다.
bool_t Read_StopPolicy(const DATA_JSON_VALUE& Parent, EFFECT_STOP_POLICY& eOutPolicy)
{
	const DATA_JSON_VALUE* pValue = Parent.Find("stopPolicy");

	if (nullptr == pValue || !pValue->Is_String())
	{
		return false;
	}

	if ("natural" == pValue->Get_String())
	{
		eOutPolicy = EFFECT_STOP_POLICY::NATURAL;
	}
	else if ("cue_end" == pValue->Get_String())
	{
		eOutPolicy = EFFECT_STOP_POLICY::CUE_END;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 위치 · CValtanPatternEffectCueDocument::Load_ReadOnlyProduct
// 발탄 전투 패턴의 참조 문서를 열어 큐가 연결될 원본 패턴·단계 정보를 확보한다.
bool_t Load_EncounterReference(CEncounterPatternReference& OutEncounter, string& strOutStatus)
{
	return OutEncounter.Load(
		CProjectDataRoot::Resolve(std::filesystem::path(L"Encounters") / L"Valtan" / L"ValtanEncounter.json"),
		strOutStatus);
}

// 파일에서 읽은 경우와 편집 중인 바인딩을 전달받은 경우 모두 같은 규칙을 쓴다.
// 여기서는 선언된 이름끼리의 관계만 검증한다. 실제 모델에서 재생 가능한지는 CValtan이 확인한다.
bool_t Validate_AnimationBindings(const BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& Document, string& strOutStatus)
{
	vector<string> DeclaredClips;

	for (const BOSS_PATTERN_ANIMATION_BINDING& Binding : Document.Bindings)
	{
		for (const BOSS_PATTERN_ANIMATION_CLIP& Clip : Binding.Clips)
		{
			DeclaredClips.push_back(Clip.strClipName);
		}
	}

	return CValtanPatternAnimationBindingDocument::Validate(Document, OWNER_ARCHETYPE_ID, DeclaredClips, strOutStatus);
}

// 호출 위치 · CValtanPatternEffectCueDocument::Load_ReadOnlyProduct
// 이펙트 큐의 클립 occurrence를 원본 애니메이션 바인딩과 대응시키는 자료를 읽는다.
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

	if (!Validate_AnimationBindings(Staged, strOutStatus))
	{
		return false;
	}

	OutBindings = std::move(Staged);

	return true;
}

// 호출 위치 · CValtanPatternEffectCueDocument::Load_ReadOnlyProduct
// 선택적인 기존 V1 이펙트 이름을 현재 큐 정의가 해석할 수 있는 별칭에 반영한다.
bool_t Apply_OptionalV1Aliases(VALTAN_PATTERN_EFFECT_CUE_DOCUMENT& InOutDocument, string& strOutStatus)
{
	const std::filesystem::path Path = CValtanPatternEffectCueDocument::Resolve_V1AliasPath();
	error_code FileSystemError;
	const bool_t bExists = std::filesystem::exists(Path, FileSystemError);

	if (FileSystemError)
	{
		strOutStatus =
			"Could not inspect the optional Valtan Material V1 alias document: " + FileSystemError.message() +
			"; V0 cues remain authoritative.";
		return true;
	}

	if (!bExists)
	{
		strOutStatus = "Optional Valtan Material V1 alias document is absent; V0 cues remain authoritative.";
		return true;
	}

	ifstream Input(Path, std::ios::binary);

	if (Path.empty() || !Input)
	{
		strOutStatus = "Could not open the Valtan Material V1 alias document: " + Path.string() +
					   "; V0 cues remain authoritative.";
		return true;
	}

	const string Text{std::istreambuf_iterator<char>(Input), std::istreambuf_iterator<char>()};
	DATA_JSON_VALUE Root;
	string ParseError;
	DATA_JSON_PARSE_LIMITS Limits{};
	Limits.iMaximumBytes = 256u * 1024u;
	Limits.iMaximumDepth = 8u;
	Limits.iMaximumValues = 4096u;

	// 판단 1. 디버그용 별칭에 문제가 있어도 정상적인 기본 연출은 유지한다. 실패 사유만 남기고 별칭 적용을 건너뛴다.
	if (!CDataJson::Parse(Text, Root, ParseError, Limits) ||
		!Is_ExactObject(Root, {"schema", "formatVersion", "ownerArchetypeId", "aliases"}))
	{
		strOutStatus = "Valtan Material V1 alias JSON is malformed and was omitted: " + ParseError +
					   "; V0 cues remain authoritative.";
		return true;
	}

	const DATA_JSON_VALUE* pSchema = Root.Find("schema");
	const DATA_JSON_VALUE* pOwner = Root.Find("ownerArchetypeId");
	const DATA_JSON_VALUE* pAliases = Root.Find("aliases");
	uint32_t iFormatVersion = 0u;

	// 예외 1. 선택 기능인 V1 별칭은 스키마·버전과 소유 보스가 V0 문서와 일치해야 한다. 먼저 타입을 검사한 뒤 문자열을
	// 읽는다.
	// 예외 2. 별칭 배열이 없거나 비었거나 상한을 넘으면 V1만 생략한다. 진단을 남기고 true를 반환해 기존 V0 큐는 계속
	// 사용한다.
	if (nullptr == pSchema || !pSchema->Is_String() || pSchema->Get_String() != V1_ALIAS_SCHEMA ||
		!Read_Unsigned(Root, "formatVersion", V1_ALIAS_FORMAT_VERSION, iFormatVersion) ||
		iFormatVersion != V1_ALIAS_FORMAT_VERSION || nullptr == pOwner || !pOwner->Is_String() ||
		pOwner->Get_String() != OWNER_ARCHETYPE_ID || pOwner->Get_String() != InOutDocument.strOwnerArchetypeId ||
		nullptr == pAliases || !pAliases->Is_Array() || pAliases->Get_Array().empty() ||
		pAliases->Get_Array().size() > MAX_CUE_COUNT)
	{
		strOutStatus = "Valtan Material V1 alias header is invalid and was omitted; V0 cues remain authoritative.";
		return true;
	}

	unordered_set<string> CueEffectAssetIds;

	for (const VALTAN_PATTERN_EFFECT_CUE& Cue : InOutDocument.Cues)
	{
		CueEffectAssetIds.insert(Cue.strEffectAssetId);
	}

	unordered_map<string, string> Aliases;
	unordered_set<string> V1EffectAssetIds;
	size_t iOmittedAliasCount = 0u;

	for (const DATA_JSON_VALUE& AliasValue : pAliases->Get_Array())
	{
		if (!Is_ExactObject(AliasValue, {"effectAssetId", "v1EffectAssetId"}))
		{
			++iOmittedAliasCount;
			continue;
		}

		string EffectAssetId;
		string V1EffectAssetId;

		if (!Read_String(AliasValue, "effectAssetId", EffectAssetId) ||
			!Read_String(AliasValue, "v1EffectAssetId", V1EffectAssetId) || EffectAssetId == V1EffectAssetId ||
			!V1EffectAssetId.ends_with(".v1.unified") || !CueEffectAssetIds.contains(EffectAssetId) ||
			Aliases.contains(EffectAssetId) || V1EffectAssetIds.contains(V1EffectAssetId))
		{
			++iOmittedAliasCount;
			continue;
		}

		Aliases.emplace(EffectAssetId, V1EffectAssetId);
		V1EffectAssetIds.insert(V1EffectAssetId);
	}

	VALTAN_PATTERN_EFFECT_CUE_DOCUMENT Staged = InOutDocument;

	for (VALTAN_PATTERN_EFFECT_CUE& Cue : Staged.Cues)
	{
		const auto Found = Aliases.find(Cue.strEffectAssetId);

		if (Aliases.end() != Found)
		{
			Cue.strV1EffectAssetId = Found->second;
		}
	}

	InOutDocument = std::move(Staged);
	strOutStatus = "Applied " + std::to_string(Aliases.size()) +
				   " optional Valtan Material V1 Effect alias(es); omitted " + std::to_string(iOmittedAliasCount) +
				   " invalid alias row(s). V0 cues remain authoritative.";

	return true;
}

// each_loop는 실제 클립이 반복 재생되는지 Resolve_CueClip에서 확인한 뒤에만 허용한다.
bool_t Read_RepeatPolicy(const DATA_JSON_VALUE& Parent, VALTAN_PATTERN_EFFECT_REPEAT_POLICY& eOutPolicy)
{
	const DATA_JSON_VALUE* pValue = Parent.Find("repeatPolicy");

	if (nullptr == pValue || !pValue->Is_String())
	{
		return false;
	}

	if ("once" == pValue->Get_String())
	{
		eOutPolicy = VALTAN_PATTERN_EFFECT_REPEAT_POLICY::ONCE;
	}
	else if ("each_loop" == pValue->Get_String())
	{
		eOutPolicy = VALTAN_PATTERN_EFFECT_REPEAT_POLICY::EACH_LOOP;
	}
	else
	{
		return false;
	}

	return true;
}

// localTransform.scale은 앵커 기준 배율이다. 월드 크기 기준을 지정한 경우에만 별도 worldScale을 받는다.
bool_t Read_ScalePolicy(const DATA_JSON_VALUE& Parent, VALTAN_PATTERN_EFFECT_CUE& OutCue)
{
	const DATA_JSON_VALUE* pPolicy = Parent.Find("scalePolicy");

	// 판단 1. 생략하면 기본 소유자 배율을 유지한다. 명시가 필요한 패턴은 Read_CuePolicies에서 따로 걸러낸다.
	if (nullptr == pPolicy)
	{
		return true;
	}

	if (!pPolicy->Is_Object())
	{
		return false;
	}

	const DATA_JSON_VALUE* pKind = pPolicy->Find("kind");

	if (nullptr == pKind || !pKind->Is_String())
	{
		return false;
	}

	// 판단 2. 소유자 배율을 쓰는 행에서 worldScale까지 받으면 같은 크기 기준을 두 곳에 저장하게 된다.
	if ("OWNER_RELATIVE" == pKind->Get_String())
	{
		if (!Is_ExactObject(*pPolicy, {"kind"}))
		{
			return false;
		}

		OutCue.eScalePolicy = VALTAN_PATTERN_EFFECT_SCALE_POLICY::OWNER_RELATIVE;
		OutCue.vWorldScale = {1.f, 1.f, 1.f};
	}
	else if ("GAMEPLAY_FOOTPRINT" == pKind->Get_String() || "ARENA_ABSOLUTE" == pKind->Get_String())
	{
		if (!Is_ExactObject(*pPolicy, {"kind", "worldScale"}) ||
			!Read_Float3(*pPolicy, "worldScale", MAX_SCALE, OutCue.vWorldScale) || OutCue.vWorldScale.x <= 0.f ||
			OutCue.vWorldScale.y <= 0.f || OutCue.vWorldScale.z <= 0.f)
		{
			return false;
		}

		OutCue.eScalePolicy = "GAMEPLAY_FOOTPRINT" == pKind->Get_String()
								  ? VALTAN_PATTERN_EFFECT_SCALE_POLICY::GAMEPLAY_FOOTPRINT
								  : VALTAN_PATTERN_EFFECT_SCALE_POLICY::ARENA_ABSOLUTE;
	}
	else
	{
		return false;
	}

	OutCue.bHasExplicitScalePolicy = true;

	return true;
}

// 이 저작 문서가 관리하는 발탄 패턴 ID 목록에 포함되는지 정확한 문자열로 판정한다.
bool_t Is_ManagedPatternId(const string_view PatternId)
{
	return PatternId == "VALTAN_WHIRLWIND" || PatternId == "VALTAN_DASH_CHARGE" || PatternId == "VALTAN_FOUR_SLASH" ||
		   PatternId == "VALTAN_FIST_IN_OUT" || PatternId == "VALTAN_HIGH_JUMP" ||
		   PatternId == "VALTAN_FLOOR_WIPE_130" || PatternId == "VALTAN_ARENA_BREAK_109";
}

// 두 조회의 반환 주소는 AnimationBindings 내부 원소다. 검증 동안만 빌리고 Cue에는 ID만 남긴다.
const BOSS_PATTERN_ANIMATION_BINDING* Find_ActionBinding(
	const BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& Document, const string_view ActionId)
{
	const auto Found = std::ranges::find(Document.Bindings, ActionId, &BOSS_PATTERN_ANIMATION_BINDING::strActionId);

	return Document.Bindings.end() == Found ? nullptr : &*Found;
}

const BOSS_PATTERN_ANIMATION_CLIP* Find_ClipOccurrence(
	const BOSS_PATTERN_ANIMATION_BINDING& Binding, const string_view ClipOccurrenceId)
{
	const auto Found =
		std::ranges::find(Binding.Clips, ClipOccurrenceId, &BOSS_PATTERN_ANIMATION_CLIP::strClipOccurrenceId);

	return Binding.Clips.end() == Found ? nullptr : &*Found;
}
NS_END

using namespace ValtanPatternEffectCueDocumentDetail;

NS_BEGIN(Client)
// 대표 호출 위치 · Valtan.cpp의 CValtan::Spawn_DuePatternEffectCues
// 아레나 중심 앵커를 요구하는 큐의 입력이 갖춰졌을 때 기준 변환을 구성한다.
bool_t CValtanPatternEffectCueDocument::Try_BuildArenaCenterAnchor(
	const string_view strAnchorSlotId,
	const float3_t& vArenaCenter,
	const f32_t fLockedFacingYawDegrees,
	float4x4_t& OutAnchor)
{
	const bool_t bUsesServerFacing =
		"arena.center.facing" == strAnchorSlotId || "arena.center.target-follow" == strAnchorSlotId;

	// 판단 1. vArenaCenter.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (("arena.center" != strAnchorSlotId && !bUsesServerFacing) || !std::isfinite(vArenaCenter.x) ||
		!std::isfinite(vArenaCenter.y) || !std::isfinite(vArenaCenter.z) || !std::isfinite(fLockedFacingYawDegrees))
	{
		return false;
	}

	float4x4_t Staged{};
	DirectX::XMStoreFloat4x4(
		&Staged,
		DirectX::XMMatrixRotationY(DirectX::XMConvertToRadians(bUsesServerFacing ? fLockedFacingYawDegrees : 0.f)) *
			DirectX::XMMatrixTranslation(vArenaCenter.x, vArenaCenter.y, vArenaCenter.z));
	OutAnchor = Staged;

	return true;
}

// 호출 위치 · CValtanPatternEffectCueDocument::Load_ReadOnlyProduct
// CProjectDataRoot::Resolve에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
std::filesystem::path CValtanPatternEffectCueDocument::Resolve_Path()
{
	return CProjectDataRoot::Resolve(
		std::filesystem::path(L"Animation") / L"Authored" / L"Valtan" / L"Valtan.patterneffectcues.json");
}

// 호출 위치 · ValtanPatternEffectCueDocumentDetail::Apply_OptionalV1Aliases
// CProjectDataRoot::Resolve에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
std::filesystem::path CValtanPatternEffectCueDocument::Resolve_V1AliasPath()
{
	return CProjectDataRoot::Resolve(
		std::filesystem::path(L"Animation") / L"Authored" / L"Valtan" / L"Valtan.patterneffectv1aliases.json");
}

// 현재 보스 애니메이션 바인딩을 먼저 준비한 뒤 바인딩을 인자로 받는 패턴 이펙트 큐 파서에 넘긴다.
bool_t CValtanPatternEffectCueDocument::Parse_Text(
	const string_view Text,
	const CEncounterPatternReference& Encounter,
	VALTAN_PATTERN_EFFECT_CUE_DOCUMENT& InOutDocument,
	string& strOutStatus)
{
	BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT AnimationBindings;

	// 편집기가 바인딩을 직접 넘기지 않는 경로만 파일을 읽는다. 아래 오버로드가 같은 큐 검증을 맡는다.
	if (!Load_AnimationBindings(AnimationBindings, strOutStatus))
	{
		return false;
	}

	return Parse_Text(Text, Encounter, AnimationBindings, InOutDocument, strOutStatus);
}

// Parse_Text의 행 단위 변환이다. JSON 주소를 보관하지 않으므로 Root가 사라진 뒤에도 CValtan이 이 값을 쓴다.
static bool_t Read_CueFields(const DATA_JSON_VALUE& Value, const uint32_t iVersion, VALTAN_PATTERN_EFFECT_CUE& Cue)
{
	// 판단 1. 패턴과 단계는 이펙트를 허용할 시점을, 자산과 앵커는 무엇을 어디에 그릴지를 결정한다.
	if (!Read_String(Value, "bindingId", Cue.strBindingId) || !Read_String(Value, "patternId", Cue.strPatternId) ||
		!Read_String(Value, "stageId", Cue.strStageId) || !Read_String(Value, "actionId", Cue.strActionId) ||
		!Read_String(Value, "effectAssetId", Cue.strEffectAssetId) ||
		!Read_String(Value, "anchorSlotId", Cue.strAnchorSlotId) || !Read_FollowPolicy(Value, Cue.eFollowPolicy) ||
		!Read_StopPolicy(Value, Cue.eStopPolicy) || !Read_Transform(Value, Cue.LocalTransform))
	{
		return false;
	}

	// 판단 2. 기존 자료는 bindingId가 곧 발생 ID였다. 새 자료에서는 한 자산을 여러 번 쓸 수 있어 별도 ID를 읽는다.
	Cue.bUsesLegacyStageWallTime = 1u == iVersion;

	if (Cue.bUsesLegacyStageWallTime)
	{
		Cue.strOccurrenceId = Cue.strBindingId;
		return Read_Unsigned(Value, "startMs", CEncounterPatternReference::MAX_STAGE_DURATION_MS, Cue.iStartMs);
	}

	if (!Read_String(Value, "occurrenceId", Cue.strOccurrenceId) || !Read_RepeatPolicy(Value, Cue.eRepeatPolicy) ||
		(iVersion >= V3_FORMAT_VERSION && !Read_ScalePolicy(Value, Cue)))
	{
		return false;
	}

	// 판단 3. 같은 300ms라도 단계 시작 후 300ms와 원본 클립의 300ms는 다르다. 해당 시계의 값만 복사한다.
	const DATA_JSON_VALUE* pTimingBasis = Value.Find("timingBasis");
	Cue.bUsesStageClock = nullptr != pTimingBasis;

	if (Cue.bUsesStageClock)
	{
		return pTimingBasis->Is_String() && "STAGE_CLOCK" == pTimingBasis->Get_String() &&
			   Read_Unsigned(Value, "stageOffsetMs", CEncounterPatternReference::MAX_STAGE_DURATION_MS, Cue.iStartMs);
	}

	return Read_String(Value, "clipOccurrenceId", Cue.strClipOccurrenceId) &&
		   Read_Unsigned(Value, "sourceStartMs", CEncounterPatternReference::MAX_STAGE_DURATION_MS, Cue.iStartMs);
}

// 큐가 발생할 때 이펙트 자체를 몇 ms부터 재생할지는 별도 정보다. 명시한 0과 생략은 재생기에서 다른 뜻을 갖는다.
static bool_t Read_CuePolicies(
	const DATA_JSON_VALUE& CueValue, const uint32_t iVersion, VALTAN_PATTERN_EFFECT_CUE& Cue, string& strOutStatus)
{
	Cue.bHasPlaybackOffset = nullptr != CueValue.Find("playbackOffsetMs");

	if (Cue.bHasPlaybackOffset && !Read_Unsigned(CueValue, "playbackOffsetMs", 600000u, Cue.iPlaybackOffsetMs))
	{
		strOutStatus = "Valtan Effect playbackOffsetMs must be an integer from 0 to 600000.";
		return false;
	}

	// 판단 1. 단계 시계에는 애니메이션 루프 횟수가 없으므로 한 번만 발생시킨다.
	if (Cue.bUsesStageClock &&
		((EFFECT_STOP_POLICY::NATURAL != Cue.eStopPolicy && EFFECT_STOP_POLICY::CUE_END != Cue.eStopPolicy) ||
		 VALTAN_PATTERN_EFFECT_REPEAT_POLICY::ONCE != Cue.eRepeatPolicy))
	{
		strOutStatus = "STAGE_CLOCK Valtan Effect cue requires natural or cue_end with once repeat.";
		return false;
	}

	// 판단 2. 관리 대상 패턴에서 크기 기준을 생략하면 소유자 배율을 잘못 적용해 판정 영역과 연출이 달라질 수 있다.
	if (iVersion >= V3_FORMAT_VERSION && Is_ManagedPatternId(Cue.strPatternId) && !Cue.bHasExplicitScalePolicy)
	{
		strOutStatus = "Managed Valtan pattern Effect cue requires explicit scalePolicy: " + Cue.strBindingId;
		return false;
	}

	return true;
}

// 같은 동작에 같은 원본 클립을 두 번 배치할 수 있다. 이름 대신 해당 행동의 clipOccurrenceId로 재생 구간을 찾는다.
static bool_t Resolve_CueClip(
	const BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& AnimationBindings,
	VALTAN_PATTERN_EFFECT_CUE& Cue,
	const BOSS_PATTERN_ANIMATION_CLIP*& pOutClip,
	string& strOutStatus)
{
	const BOSS_PATTERN_ANIMATION_BINDING* pAnimationBinding = Find_ActionBinding(AnimationBindings, Cue.strActionId);

	// 판단 1. 단계 시계는 행동만 있어도 된다. 애니메이션이 없는 행동에서도 단계 시작에 맞춰 연출할 수 있다.
	if (Cue.bUsesStageClock)
	{
		if (nullptr == pAnimationBinding)
		{
			strOutStatus = "STAGE_CLOCK Valtan Effect cue requires its owning action binding: " + Cue.strActionId;
			return false;
		}

		pOutClip = nullptr;
		return true;
	}

	// 판단 2. V1에 클립 ID가 없으므로 후보가 하나일 때만 보완한다. 여러 개 중 첫 클립을 임의로 고르지 않는다.
	if (nullptr == pAnimationBinding || pAnimationBinding->bSuppressAnimation ||
		(Cue.bUsesLegacyStageWallTime && 1u != pAnimationBinding->Clips.size()))
	{
		strOutStatus =
			Cue.bUsesLegacyStageWallTime
				? "Valtan pattern Effect cue v1 cannot migrate an ordered multi-clip action: " + Cue.strActionId
				: "Valtan pattern Effect cue action has no animation binding: " + Cue.strActionId;
		return false;
	}

	if (Cue.bUsesLegacyStageWallTime)
	{
		Cue.strClipOccurrenceId = pAnimationBinding->Clips.front().strClipOccurrenceId;
	}

	pOutClip = Find_ClipOccurrence(*pAnimationBinding, Cue.strClipOccurrenceId);

	if (nullptr == pOutClip)
	{
		strOutStatus = "Valtan pattern Effect cue clip occurrence is not owned by its action: " + Cue.strOccurrenceId;
		return false;
	}

	// 판단 3. 한 번만 재생하는 클립에는 다음 바퀴의 시작 시각이 존재하지 않는다.
	if (!Cue.bUsesLegacyStageWallTime && VALTAN_PATTERN_EFFECT_REPEAT_POLICY::EACH_LOOP == Cue.eRepeatPolicy &&
		!pOutClip->bLoop)
	{
		strOutStatus = "Valtan each_loop Effect cue references a non-loop clip: " + Cue.strOccurrenceId;
		return false;
	}

	return true;
}

static bool_t Validate_CueAnchor(
	const ENCOUNTER_PATTERN_REFERENCE& Pattern, const VALTAN_PATTERN_EFFECT_CUE& Cue, string& strOutStatus)
{
	// 판단 1. 지도와 서버가 확정한 대상·착지점은 발생 당시 위치를 보관한다. 추적할 본이 없으므로 FOLLOW를 거부한다.
	if (Cue.strAnchorSlotId == "map" && Cue.eFollowPolicy != EFFECT_FOLLOW_POLICY::SNAPSHOT)
	{
		strOutStatus = "Valtan map Effect cue requires snapshot follow: " + Cue.strBindingId;
		return false;
	}

	if (Cue.strAnchorSlotId.starts_with("pattern.target.") && Cue.strAnchorSlotId != PATTERN_TARGET_SNAPSHOT_ANCHOR)
	{
		strOutStatus = "Valtan pattern Effect cue uses an unknown reserved target anchor: " + Cue.strBindingId;
		return false;
	}

	if (Cue.strAnchorSlotId == PATTERN_TARGET_SNAPSHOT_ANCHOR &&
		(Cue.eFollowPolicy != EFFECT_FOLLOW_POLICY::SNAPSHOT || !Is_LockedPatternTargetPolicy(Pattern.targetPolicy)))
	{
		strOutStatus =
			"Valtan pattern target Effect cue requires snapshot follow and a locked Server target: " + Cue.strBindingId;
		return false;
	}

	if (Cue.strAnchorSlotId.starts_with("pattern.landing.") &&
		(Cue.strAnchorSlotId != "pattern.landing.snapshot" || Cue.eFollowPolicy != EFFECT_FOLLOW_POLICY::SNAPSHOT ||
		 !Pattern.serverMotion.has_value() ||
		 (Pattern.serverMotion->kind != "LEAP_TO_ANCHOR" && Pattern.serverMotion->kind != "LEAP_TO_TARGET")))
	{
		strOutStatus = "Valtan landing Effect cue requires snapshot follow and a Server leap: " + Cue.strBindingId;
		return false;
	}

	return true;
}

// 서버가 아레나 중앙까지 이동한 뒤 현재 단계에서 매 틱 조준하면 중심은 고정하고 방향만 갱신한다.
static bool_t Can_FollowStageTarget(const ENCOUNTER_PATTERN_REFERENCE& Pattern, const string_view StageId)
{
	bool_t bReachedCenter = false;

	for (const ENCOUNTER_STAGE_REFERENCE& Stage : Pattern.stages)
	{
		if ("TO_ARENA_CENTER" == Stage.motionKind)
		{
			bReachedCenter = true;
		}

		// 판단 1. 현재 단계까지의 이동만 인정한다. 뒤 단계의 이동을 근거로 앞 단계에서 추적할 수 없다.
		if (Stage.stageId == StageId)
		{
			return bReachedCenter && "NEAREST_EACH_TICK" == Stage.aimTargetPolicy;
		}
	}

	return false;
}

// JSON 단계 ID를 서버 패턴의 단계 인덱스와 길이로 바꾼다. 대상과 이동 정책도 같은 패턴에서 읽는다.
static bool_t Resolve_CueStage(
	const CEncounterPatternReference& Encounter, VALTAN_PATTERN_EFFECT_CUE& Cue, string& strOutStatus)
{
	const ENCOUNTER_PATTERN_REFERENCE* pPattern = Encounter.Find_Pattern(Cue.strPatternId);

	if (nullptr == pPattern)
	{
		strOutStatus = "Valtan pattern Effect cue pattern is unknown: " + Cue.strPatternId;
		return false;
	}

	if (!Validate_CueAnchor(*pPattern, Cue, strOutStatus))
	{
		return false;
	}

	// 판단 1. 중앙에 고정하는 경우와 조준 방향까지 쓰는 경우를 구분한다. 서버가 제공하지 않는 자세는 만들지 않는다.
	if (Cue.strAnchorSlotId.starts_with("arena.center"))
	{
		const bool_t bFixedCenter = Cue.strAnchorSlotId == ARENA_CENTER_ANCHOR;
		const bool_t bFixedFacing = Cue.strAnchorSlotId == ARENA_CENTER_FACING_ANCHOR;
		const bool_t bTargetFollow = Cue.strAnchorSlotId == ARENA_CENTER_TARGET_FOLLOW_ANCHOR;
		const bool_t bHasFixedCenterMotion =
			pPattern->serverMotion.has_value() &&
			(pPattern->serverMotion->kind == "LEAP_TO_ANCHOR" || pPattern->serverMotion->kind == "LEAP_TO_TARGET");
		const bool_t bHasCenterApproach = pPattern->serverMotion.has_value() &&
										  pPattern->serverMotion->kind == "LEAP_TO_ANCHOR" &&
										  pPattern->serverMotion->bMoveToAnchorBeforeTakeoff;
		const bool_t bExactFixedCenter =
			bFixedCenter && bHasFixedCenterMotion && Cue.eFollowPolicy == EFFECT_FOLLOW_POLICY::SNAPSHOT;
		const bool_t bExactFixedFacing =
			bFixedFacing && bHasCenterApproach && Cue.eFollowPolicy == EFFECT_FOLLOW_POLICY::SNAPSHOT &&
			pPattern->targetPolicy == "LOCK_RANDOM_ALIVE_ON_START" && pPattern->aimPolicy == "LOCK_FACING_ON_START";
		const bool_t bStageCenterFollow = Can_FollowStageTarget(*pPattern, Cue.strStageId);
		const bool_t bExactTargetFollow =
			bTargetFollow && Cue.eFollowPolicy == EFFECT_FOLLOW_POLICY::FOLLOW &&
			(bStageCenterFollow || (bHasCenterApproach && pPattern->targetPolicy == "LOCK_RANDOM_ALIVE_ON_START" &&
									pPattern->aimPolicy == "TRACK_TARGET_EACH_TICK"));

		if (!bExactFixedCenter && !bExactFixedFacing && !bExactTargetFollow)
		{
			strOutStatus =
				"Valtan arena-center Effect cue requires its exact fixed/follow Server contract: " + Cue.strBindingId;
			return false;
		}
	}

	// 판단 2. 단계 기준 시작은 단계 종료 전에 있어야 한다. 클립 시각은 배속을 반영해야 하므로 여기서 직접 비교하지 않는다.
	const auto Stage = std::ranges::find(pPattern->stages, Cue.strStageId, &ENCOUNTER_STAGE_REFERENCE::stageId);

	if (pPattern->stages.end() == Stage || Stage->actionId != Cue.strActionId || 0u == Stage->iDurationMs ||
		((Cue.bUsesLegacyStageWallTime || Cue.bUsesStageClock) && Cue.iStartMs >= Stage->iDurationMs))
	{
		strOutStatus = "Valtan pattern Effect cue encounter tuple is invalid: " + Cue.strBindingId;
		return false;
	}

	Cue.iStageIndex = static_cast<uint32_t>(Stage - pPattern->stages.begin());
	Cue.iStageDurationMs = Stage->iDurationMs;

	return true;
}

static bool_t Read_CueEnd(
	const DATA_JSON_VALUE& CueValue,
	const BOSS_PATTERN_ANIMATION_CLIP* pAnimationClip,
	VALTAN_PATTERN_EFFECT_CUE& Cue,
	string& strOutStatus)
{
	const bool_t bLegacy = Cue.bUsesLegacyStageWallTime;
	const bool_t bStageClock = Cue.bUsesStageClock;
	const char_t* pEndKey = bLegacy ? "endMs" : (bStageClock ? "stageEndMs" : "sourceEndMs");
	const DATA_JSON_VALUE* pEndMs = CueValue.Find(pEndKey);

	// 판단 1. 자연 종료는 리소스 재생기가 끝을 정한다. iEndMs에 복사한 시작값을 길이 0으로 해석하지 않도록 표시한다.
	if (EFFECT_STOP_POLICY::NATURAL == Cue.eStopPolicy)
	{
		if ((nullptr == pEndMs && !bStageClock) || (nullptr != pEndMs && !pEndMs->Is_Null()))
		{
			strOutStatus = "Natural Valtan pattern Effect cue requires a null source end.";
			return false;
		}

		Cue.iEndMs = Cue.iStartMs;
		Cue.bHasSourceEnd = false;
	}
	// 판단 2. 직접 끝내는 구간에는 시작보다 늦은 끝이 필요하다. V1에만 단계 길이를 상한으로 쓴다.
	else if (
		nullptr == pEndMs || !Read_Unsigned(CueValue, pEndKey, bLegacy ? Cue.iStageDurationMs : 600000u, Cue.iEndMs) ||
		Cue.iEndMs <= Cue.iStartMs)
	{
		strOutStatus = "cue_end Valtan pattern Effect cue has an invalid source end.";
		return false;
	}
	else
	{
		Cue.bHasSourceEnd = true;
	}

	// 판단 3. Resolve_CueClip에서 찾은 실제 구간 [시작, 끝)과 비교한다. iPlayMs가 0이면 모델에서 나중에 길이를 얻는다.
	// EACH_LOOP는 한 바퀴 안에서 종료한다. ONCE는 다음 구간까지 남은 연출을 재생할 수 있다.
	if (!bLegacy && !bStageClock)
	{
		const uint64_t iSegmentEndMs =
			static_cast<uint64_t>(pAnimationClip->iSourceStartMs) + static_cast<uint64_t>(pAnimationClip->iPlayMs);

		if (Cue.iStartMs < pAnimationClip->iSourceStartMs ||
			(0u != pAnimationClip->iPlayMs &&
			 (Cue.iStartMs >= iSegmentEndMs ||
			  (Cue.bHasSourceEnd && VALTAN_PATTERN_EFFECT_REPEAT_POLICY::EACH_LOOP == Cue.eRepeatPolicy &&
			   Cue.iEndMs > iSegmentEndMs))))
		{
			strOutStatus =
				"Valtan pattern Effect cue source window is outside its clip segment: " + Cue.strOccurrenceId;
			return false;
		}
	}

	return true;
}

static bool_t Compare_CueOrder(const VALTAN_PATTERN_EFFECT_CUE& Left, const VALTAN_PATTERN_EFFECT_CUE& Right)
{
	return std::tie(Left.strActionId, Left.strClipOccurrenceId, Left.iStartMs, Left.strOccurrenceId) <
		   std::tie(Right.strActionId, Right.strClipOccurrenceId, Right.iStartMs, Right.strOccurrenceId);
}

// Parse_Text에서 소유하는 Root 안의 배열을 잠시 빌린다. 실제 문서에는 버전과 소유자 ID, 변환된 큐 값만 남긴다.
// 어느 단계에서든 실패하면 nullptr를 돌려주고 호출자가 임시 문서 전체를 폐기한다.
static const DATA_JSON_VALUE::ARRAY* Read_CueHeader(
	const DATA_JSON_VALUE& Root, const string_view EncounterOwner, VALTAN_PATTERN_EFFECT_CUE_DOCUMENT& Staged)
{
	// 판단 1. 속성 이름이 같아도 다른 종류의 문서일 수 있으므로 큐 스키마부터 확인한다.
	string Schema;

	if (!Read_String(Root, "schema", Schema) || Schema != SCHEMA)
	{
		return nullptr;
	}

	// 판단 2. 같은 시간 값도 버전에 따라 의미가 다르다. 정수로 읽은 뒤 행 해석을 지원하는 버전만 허용한다.
	if (!Read_Unsigned(Root, "formatVersion", FORMAT_VERSION, Staged.iFormatVersion))
	{
		return nullptr;
	}

	switch (Staged.iFormatVersion)
	{
	case 1u:                // 단일 클립과 단계 경과 시간
	case V2_FORMAT_VERSION: // 클립 발생 ID와 원본 시각
	case V3_FORMAT_VERSION: // 배율 정책 추가
	case FORMAT_VERSION:    // STAGE_CLOCK도 선택 가능
		break;
	default:
		return nullptr;
	}

	// 판단 3. 발탄용 문서이고 현재 전투의 보스와도 일치해야 다음 단계에서 패턴 ID를 연결할 수 있다.
	if (!Read_String(Root, "ownerArchetypeId", Staged.strOwnerArchetypeId) ||
		Staged.strOwnerArchetypeId != OWNER_ARCHETYPE_ID || Staged.strOwnerArchetypeId != EncounterOwner)
	{
		return nullptr;
	}

	// 판단 4. 빈 문서로 기존 재생 목록을 지우거나 허용 개수보다 많은 큐를 할당하지 않도록 예약 전에 검사한다.
	const DATA_JSON_VALUE* pCues = Root.Find("cues");

	if (nullptr == pCues || !pCues->Is_Array())
	{
		return nullptr;
	}

	const DATA_JSON_VALUE::ARRAY& Rows = pCues->Get_Array();

	if (Rows.empty() || Rows.size() > MAX_CUE_COUNT)
	{
		return nullptr;
	}

	return &Rows;
}

// 저작 미리보기와 제품 로더가 공유한다. 입력 JSON과 연결 문서를 전부 확인하기 전에는 호출자의 기존 큐를 보존한다.
bool_t CValtanPatternEffectCueDocument::Parse_Text(
	const string_view Text,
	const CEncounterPatternReference& Encounter,
	const BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT& AnimationBindings,
	VALTAN_PATTERN_EFFECT_CUE_DOCUMENT& InOutDocument,
	string& strOutStatus)
{
	// 판단 1. 다른 보스의 문서도 공통 필드가 같을 수 있어 대상 보스를 먼저 대조한다.
	if (!Encounter.Is_Ready() || Encounter.Get_BossArchetypeId() != OWNER_ARCHETYPE_ID ||
		AnimationBindings.strBossArchetypeId != OWNER_ARCHETYPE_ID)
	{
		strOutStatus = "Valtan pattern Effect cues require the validated Valtan encounter.";
		return false;
	}

	DATA_JSON_VALUE Root;
	string ParseError;
	DATA_JSON_PARSE_LIMITS Limits{};
	Limits.iMaximumBytes = 1024u * 1024u;
	Limits.iMaximumDepth = 16u;
	Limits.iMaximumValues = 16384u;

	// 판단 2. 파일 크기·중첩·값 개수를 제한하고 헤더를 확인한 뒤 버전에 맞는 행 해석을 선택한다.
	if (!CDataJson::Parse(Text, Root, ParseError, Limits) ||
		!Is_ExactObject(Root, {"schema", "formatVersion", "ownerArchetypeId", "cues"}))
	{
		strOutStatus = "Valtan pattern Effect cue JSON is malformed: " + ParseError;
		return false;
	}

	VALTAN_PATTERN_EFFECT_CUE_DOCUMENT Staged;
	const DATA_JSON_VALUE::ARRAY* pRows = Read_CueHeader(Root, Encounter.Get_BossArchetypeId(), Staged);

	if (nullptr == pRows)
	{
		strOutStatus = "Valtan pattern Effect cue header is invalid.";
		return false;
	}

	string AnimationStatus;

	if (!Validate_AnimationBindings(AnimationBindings, AnimationStatus))
	{
		strOutStatus = "Valtan pattern Effect cue animation join is invalid: " + AnimationStatus;
		return false;
	}

	const uint32_t iFormatVersion = Staged.iFormatVersion;
	Staged.Cues.reserve(pRows->size());
	unordered_set<string> BindingIds;
	unordered_set<string> OccurrenceIds;
	unordered_set<string> EncounterTuples;
	unordered_set<string> EffectAssetIds;
	unordered_set<string> ActionClipOccurrenceTuples;

	// 판단 3. 한 행이라도 잘못 연결되면 문서 전체를 거절한다. 앞쪽에서 읽은 큐와 중복 검사 집합은 이 호출 안에서 폐기한다.
	for (const DATA_JSON_VALUE& CueValue : *pRows)
	{
		if (!Has_CueSchema(CueValue, iFormatVersion))
		{
			strOutStatus = "Valtan pattern Effect cue has unexpected properties.";
			return false;
		}

		VALTAN_PATTERN_EFFECT_CUE Cue;

		if (!Read_CueFields(CueValue, iFormatVersion, Cue) || !BindingIds.insert(Cue.strBindingId).second)
		{
			strOutStatus = "Valtan pattern Effect cue identity, policy, or transform is invalid.";
			return false;
		}

		if (!Read_CuePolicies(CueValue, iFormatVersion, Cue, strOutStatus))
		{
			return false;
		}

		if (!OccurrenceIds.insert(Cue.strOccurrenceId).second)
		{
			strOutStatus = "Duplicate Valtan pattern Effect cue occurrence identity.";
			return false;
		}

		// 판단 3-1. 원본 클립과 서버 단계가 확정되어야 각 시계의 종료 한계를 검사할 수 있다.
		const BOSS_PATTERN_ANIMATION_CLIP* pAnimationClip = nullptr;

		if (!Resolve_CueClip(AnimationBindings, Cue, pAnimationClip, strOutStatus) ||
			!Resolve_CueStage(Encounter, Cue, strOutStatus) ||
			!Read_CueEnd(CueValue, pAnimationClip, Cue, strOutStatus))
		{
			return false;
		}

		// 판단 3-2. V1은 단계와 자산의 재사용도 막는다. 새 형식은 같은 자산이라도 발생 ID가 다르면 별도 큐다.
		if (!Cue.bUsesLegacyStageWallTime && !Cue.bUsesStageClock)
		{
			const string Tuple = Cue.strActionId + "\n" + Cue.strClipOccurrenceId + "\n" + Cue.strOccurrenceId;

			if (!ActionClipOccurrenceTuples.insert(Tuple).second)
			{
				strOutStatus = "Duplicate Valtan action/clip/cue occurrence tuple.";
				return false;
			}
		}
		else if (Cue.bUsesLegacyStageWallTime)
		{
			const string Tuple = Cue.strPatternId + "\n" + Cue.strStageId + "\n" + Cue.strActionId;

			if (!EncounterTuples.insert(Tuple).second || !EffectAssetIds.insert(Cue.strEffectAssetId).second)
			{
				strOutStatus = "Duplicate Valtan pattern Effect v1 encounter or target identity.";
				return false;
			}
		}
		else
		{
			const string Tuple = Cue.strActionId + "\nSTAGE_CLOCK\n" + Cue.strOccurrenceId;

			if (!ActionClipOccurrenceTuples.insert(Tuple).second)
			{
				strOutStatus = "Duplicate Valtan action/stage-clock/cue occurrence tuple.";
				return false;
			}
		}

		Staged.Cues.push_back(std::move(Cue));
	}

	// 같은 시각의 큐도 발생 ID까지 비교해 입력 순서와 무관하게 같은 순서로 넘긴다.
	std::sort(Staged.Cues.begin(), Staged.Cues.end(), Compare_CueOrder);
	InOutDocument = std::move(Staged);
	strOutStatus =
		"Parsed " + std::to_string(InOutDocument.Cues.size()) + " presentation-qualified Valtan pattern Effect cue(s).";

	return true;
}

// 대표 호출 위치 · ValtanPatternTree.cpp의 CValtanPatternTree::Load_FromAuthoringPaths
// 편집 없이 조회할 제품 이펙트 큐 자료를 불러와 재생 참조를 준비한다.
bool_t CValtanPatternEffectCueDocument::Load_ReadOnlyProduct(
	VALTAN_PATTERN_EFFECT_CUE_DOCUMENT& InOutDocument, string& strOutStatus)
{
	CEncounterPatternReference Encounter;

	// 판단 1. 편집기의 제품 조회도 동일한 전투 정의와 클립 배치를 사용해야 재생할 수 없는 단계를 잘못 표시하지 않는다.
	if (!Load_EncounterReference(Encounter, strOutStatus))
	{
		return false;
	}

	const std::filesystem::path Path = Resolve_Path();
	ifstream Input(Path, std::ios::binary);

	if (Path.empty() || !Input)
	{
		strOutStatus = "Missing Valtan pattern Effect cue document: " + Path.string();
		return false;
	}

	const string Text{std::istreambuf_iterator<char>(Input), std::istreambuf_iterator<char>()};
	BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT AnimationBindings;

	if (!Load_AnimationBindings(AnimationBindings, strOutStatus))
	{
		return false;
	}

	VALTAN_PATTERN_EFFECT_CUE_DOCUMENT Staged;

	if (!Parse_Text(Text, Encounter, AnimationBindings, Staged, strOutStatus))
	{
		return false;
	}
#ifdef _DEBUG
	string V1AliasStatus;
	Apply_OptionalV1Aliases(Staged, V1AliasStatus);
	if (!V1AliasStatus.empty())
	{
		OutputDebugStringA(("[Client][Valtan] optional Material V1 alias stage: " + V1AliasStatus + "\n").c_str());
	}
#endif
	InOutDocument = std::move(Staged);

	return true;
}

// 대표 호출 위치 · Loading_EffectTargets.cpp의 CLevel_Loading::Advance_TargetEffectPreparation
bool_t CValtanPatternEffectCueDocument::Load_ForProductPrewarm(
	VALTAN_PATTERN_EFFECT_CUE_DOCUMENT& InOutDocument, string& strOutStatus)
{
	// 판단 1. 기본 자산이 목록에서 빠지면 문서 전체를 보류한다. 선택 자산만 빠졌다면 해당 별칭만 비우고 기본 연출을 쓴다.
	VALTAN_PATTERN_EFFECT_CUE_DOCUMENT Staged;

	if (!Load_ReadOnlyProduct(Staged, strOutStatus))
	{
		return false;
	}

	size_t iOmittedV1AliasCount = 0u;

	for (VALTAN_PATTERN_EFFECT_CUE& Cue : Staged.Cues)
	{
		if (!CEffectCatalog::Contains(Cue.strEffectAssetId))
		{
			strOutStatus =
				"Valtan pattern Effect cue target is absent from the runtime catalog: " + Cue.strEffectAssetId;
			return false;
		}

		if (!Cue.strV1EffectAssetId.empty() && !CEffectCatalog::Contains(Cue.strV1EffectAssetId))
		{
			OutputDebugStringA(
				("[Client][Valtan] optional Material V1 alias omitted because its target is absent from the runtime catalog: " +
				 Cue.strV1EffectAssetId + "; V0 remains authoritative.\n")
					.c_str());
			Cue.strV1EffectAssetId.clear();
			++iOmittedV1AliasCount;
		}
	}

	InOutDocument = std::move(Staged);
	size_t iV1AliasCount = 0u;

	for (const VALTAN_PATTERN_EFFECT_CUE& Cue : InOutDocument.Cues)
	{
		if (!Cue.strV1EffectAssetId.empty())
		{
			++iV1AliasCount;
		}
	}

	strOutStatus = "Loaded " + std::to_string(InOutDocument.Cues.size()) +
				   " runtime-admitted Valtan pattern Effect cue(s) with " + std::to_string(iV1AliasCount) +
				   " Material V1 alias(es); omitted " + std::to_string(iOmittedV1AliasCount) +
				   " unavailable optional alias target(s).";

	return true;
}
NS_END
