// 쿠크 연출 모델과 Action 바인딩을 준비하고 재생 자원을 수집하며 게시본·draft의 revision과 실행 승인을 맞춘다.

#include "Loading_BossKoukuSaydon.h"
#include "Client_StdDefines.h"
#include "Loading_BossPrototype.h"
#include "KoukuSaydonAnimationBlend.h"
#include "KoukuSaydonCompositionDocument.h"
#include "ActorCatalog.h"
#include "DataJson.h"
#include "GameInstance.h"
#include "Model.h"
#include "KoukuSaydon.h"
#include "Body_KoukuSaydon.h"
#include "NetworkManager.h"
#include "KoukuSaydonPresentationPlayer.h"
#include "ProjectDataRoot.h"
#include "RuntimeAssetRoot.h"

NS_BEGIN(Client)

constexpr string_view KOUKU_PRESENTATION = "boss.koukusaydon.g1.kouku.client.v1";
// 카탈로그에서 같은 레이드의 보스 ID와 표현 계약을 확인한다.
constexpr string_view KOUKU_FAMILY_ARCHETYPE_PREFIX = "BOSS_KOUKUSAYDON_";
constexpr string_view KOUKU_FAMILY_PRESENTATION_PREFIX = "boss.koukusaydon.";
constexpr string_view KOUKU_FAMILY_PRESENTATION_SUFFIX = ".client.v1";
constexpr string_view BINDING_SCHEMA = "lostark.kouku-saydon-pattern-bindings";
constexpr uint32_t BINDING_VERSION = 1u;
constexpr std::uintmax_t MAX_BINDING_BYTES = 8u * 1024u * 1024u;

static mutex g_KoukuAssetMutex;
static unordered_map<uint32_t, unordered_set<string>> g_ReadyByLevel;
/* archetypeId -> actionId -> admitted clip row. Keyed per body because the
same Product document serves every arena boss and each body owns only the
rows whose clip exists on its rig. */
static unordered_map<string, unordered_map<string, KOUKU_SAYDON_ACTION_PRESENTATION>> g_ActionPresentationsByArchetype;
using ATTACHMENT_GRIPS = unordered_map<string, PLAYER_HAND_GRIP_LOCAL_OFFSET>;
static unordered_map<string, ATTACHMENT_GRIPS> g_AttachmentGripsByArchetype;
static unordered_map<string, uint32_t> g_BindingSourceRevisions;
// The same immutable source backs every model-filtered canonical cache.
// Admission compares bytes once, then keeps the prepared clip rows in place.
static unordered_map<string, shared_ptr<const string>> g_CanonicalBindingSources;
static shared_ptr<const string> g_LastCanonicalBindingSource;
// Loading_BossKoukuSaydon.cpp의 CLoading_BossKoukuSaydon::Prepare_ProductBindings에서 actions·archetypes 필드에 값을 기록한다.
// Loading_BossKoukuSaydon.cpp의 CLoading_BossKoukuSaydon::Prepare_ProductBindings에서 archetypes·presentationStatus 값을 읽는다.
struct BINDING_PREPARATION
{
	uint32_t levelIndex = 0u, sourceRevision = 0u;
	shared_ptr<const string> source;
	shared_ptr<const KOUKU_SAYDON_DRAFT_PRODUCT> draft;
	vector<string> archetypes;
	size_t nextArchetype = 0u;
	bool reusesActive = false;
	bool presentationValid = false;
	string presentationStatus;
	decltype(g_ActionPresentationsByArchetype) actions;
	decltype(g_AttachmentGripsByArchetype) grips;
	decltype(g_BindingSourceRevisions) revisions;
	decltype(g_CanonicalBindingSources) sources;
};
static unique_ptr<BINDING_PREPARATION> g_BindingPreparation;
static shared_ptr<const KOUKU_SAYDON_DRAFT_PRODUCT> g_PreparedDraft, g_AdmittedDraft;
static uint32_t g_AdmittedRunEpoch = 0u, g_AdmittedSourceRevision = 0u, g_PreparedAuthorizedEpoch = 0u;
static bool g_RunAdmissionFailed = false;
static string g_Status = "KoukuSaydon presentation has not been loaded.";

// 대표 호출 위치 · Load_PresentationBindings (type에 DATA_JSON_TYPE::STRING 전달)
// 바인딩 문서에서 이름과 타입이 모두 맞는 필수 필드의 주소를 빌려준다.
static const DATA_JSON_VALUE* Required(const DATA_JSON_VALUE& object, const char* name, const DATA_JSON_TYPE type)
{
	const DATA_JSON_VALUE* value = object.Find(name);

	return nullptr != value && value->Get_Type() == type ? value : nullptr;
}

// 호출 위치 · Load_PresentationBindings
// 바인딩 JSON이 기대하는 키 집합과 일치하는지 검사한다.
static bool Has_ExactProperties(const DATA_JSON_VALUE& object, const initializer_list<string_view> names)
{
	if (!object.Is_Object() || object.Get_Object().size() != names.size())
	{
		return false;
	}

	return std::all_of(
		names.begin(),
		names.end(),
		[&object](const string_view name)
		{
			return nullptr != object.Find(name);
		});
}

// 호출 위치 · Load_PresentationBindings
// 지원하는 바인딩 문서 형태인지 필수 속성과 선택 가능한 속성을 대조한다.
static bool Has_BindingDocumentProperties(const DATA_JSON_VALUE& root)
{
	const initializer_list<string_view> required =
		{"schema", "formatVersion", "bossArchetypeId", "sourceRevision", "bindings"};
	const initializer_list<string_view> optional = {
		"patterns",
		"lightResourceRevision",
		"folders",
		"bundles",
		"fearPresentations",
		"attachmentGrips",
		"targetedCombatVisuals"};

	// 판단 1. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 root의 JSON 형식을 먼저 확인한다.
	if (!root.Is_Object())
	{
		return false;
	}

	for (const auto key : required)
	{
		if (!root.Find(key))
		{
			return false;
		}
	}

	// 판단 2. root.Get_Object()의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const auto& [key, value] : root.Get_Object())
	{
		if (std::find(required.begin(), required.end(), key) == required.end() &&
			std::find(optional.begin(), optional.end(), key) == optional.end())
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · Load_PresentationBindings
// 에셋·동작 조회 키로 쓸 토큰이 허용 문자와 길이 조건을 충족하는지 확인한다.
static bool Is_StableToken(const string_view value)
{
	if (value.empty() || value.size() > 255u || value == "." || value == "..")
	{
		return false;
	}

	return std::all_of(
		value.begin(),
		value.end(),
		[](const unsigned char c)
		{
			return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' ||
				   c == '.';
		});
}

// 대표 호출 위치 · Load_PresentationBindings (out에 row.iStartOffsetMs 전달)
// JSON 숫자가 32비트 부호 없는 정수로 표현 가능할 때만 변환한다.
static bool Try_U32(const DATA_JSON_VALUE& value, const uint32_t maximum, uint32_t& out)
{
	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value.Is_Number())
	{
		return false;
	}

	const double number = value.Get_Number();

	// 판단 2. number가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(number) || number < 0.0 || number > static_cast<double>(maximum) || std::floor(number) != number)
	{
		return false;
	}

	out = static_cast<uint32_t>(number);

	return true;
}

// 대표 호출 위치 · CLoading_BossKoukuSaydon::Ensure_Prototypes (clip에 actor->presentationClips.idle 전달)
// 준비된 모델이 지정한 이름의 클립을 보유하는지 확인한다.
static bool Has_Clip(const Engine::CModel& model, const string_view clip)
{
	for (uint32_t index = 0u; index < model.Get_NumAnimations(); ++index)
	{
		const char* name = model.Get_AnimationName(index);

		if (nullptr != name && clip == name)
		{
			return true;
		}
	}

	return false;
}

// 호출 위치 · Load_PresentationBindings (clip에 row.strClip 전달)
// 모델에서 같은 이름의 클립을 찾아 길이와 초당 틱 수로 재생 길이를 밀리초로 환산한다.
static bool Try_GetClipDurationMs(const Engine::CModel& model, const string_view clip, double& outDurationMs)
{
	for (uint32_t index = 0; index < model.Get_NumAnimations(); ++index)
	{
		const char* name = model.Get_AnimationName(index);

		if (!name || clip != name)
		{
			continue;
		}

		float cursor = 0.f, duration = 0.f;
		const float ticksPerSecond = model.Get_AnimationTickPerSecond(index);

		// 판단 1. duration가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!model.Get_AnimationProgress(index, cursor, duration) || !std::isfinite(duration) || duration <= 0.f ||
			!std::isfinite(ticksPerSecond) || ticksPerSecond <= 0.f)
		{
			return false;
		}

		outDurationMs = double(duration) * 1000.0 / ticksPerSecond;
		return true;
	}

	return false;
}

// 대표 호출 위치 · Load_PresentationBindings
// 기준 바인딩 저작본을 읽어 보스 원형별 애니메이션 연결 정보를 준비한다.
static bool Read_CanonicalBindingSource(shared_ptr<const string>& out, string& status)
{
	const auto path = CProjectDataRoot::Resolve(
		std::filesystem::path(L"Animation/Authored/KoukuSaydon") / L"KoukuSaydon.patternbindings.json");
	error_code error;
	const auto bytes = std::filesystem::file_size(path, error);

	if (path.empty() || error || !bytes || bytes > MAX_BINDING_BYTES)
	{
		status = "KoukuSaydon Product animation binding is missing or oversized.";
		return false;
	}

	const auto before = std::filesystem::last_write_time(path, error);

	if (error)
	{
		status = "KoukuSaydon Product animation binding timestamp is unavailable.";
		return false;
	}

	ifstream input(path, std::ios::binary);
	string text(static_cast<size_t>(bytes), '\0');
	input.read(text.data(), static_cast<std::streamsize>(bytes));

	if (!input || input.peek() != std::char_traits<char>::eof())
	{
		status = "KoukuSaydon Product animation binding changed during read.";
		return false;
	}

	const auto after = std::filesystem::last_write_time(path, error);

	// 판단 1. 파일 크기만으로 같은 저장본을 보장할 수 없어 읽기 전후 마지막 수정 시각과 끝까지 읽었는지 확인한다. 그 사이 변경된 내용을 정본 바인딩으로 캐시하지 않는다.
	if (error || before != after)
	{
		status = "KoukuSaydon Product animation binding changed during read.";
		return false;
	}

	// Equality, rather than timestamp/size alone, rejects edited contents even
	// when an authoring save preserves those two metadata fields.
	if (!g_LastCanonicalBindingSource || *g_LastCanonicalBindingSource != text)
	{
		g_LastCanonicalBindingSource = std::make_shared<const string>(std::move(text));
	}

	out = g_LastCanonicalBindingSource;

	return true;
}

// 대표 호출 위치 · CLoading_BossKoukuSaydon::Admit_RunProduct
// 지정 레벨의 준비 목록에서 기준 바인딩을 제공할 수 있는 원형 ID를 수집한다.
static vector<string> Ready_CanonicalBindingArchetypes(const uint32_t levelIndex)
{
	vector<string> result;
	const auto ready = g_ReadyByLevel.find(levelIndex);

	// 판단 1. ready가 g_ReadyByLevel의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (ready != g_ReadyByLevel.end())
	{
		// 판단 1-1. result에 넣을 값은 ready->second의 각 항목에서 가져온다.
		for (const auto& archetype : ready->second)
		{
			if (archetype.starts_with(KOUKU_FAMILY_ARCHETYPE_PREFIX))
			{
				result.push_back(archetype);
			}
		}
	}

	std::sort(result.begin(), result.end());

	return result;
}

// 대표 호출 위치 · CLoading_BossKoukuSaydon::Admit_RunProduct
// 후속 재생이 사용할 기준 바인딩이 이미 준비되어 있는지 확인한다.
static bool Have_PreparedCanonicalBindings(
	const uint32_t levelIndex, const uint32_t sourceRevision, const string& source)
{
	const auto ready = g_ReadyByLevel.find(levelIndex);

	// 판단 1. g_ReadyByLevel의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (!sourceRevision || ready == g_ReadyByLevel.end())
	{
		return false;
	}

	bool any = false;

	for (const auto& archetype : ready->second)
	{
		if (!archetype.starts_with(KOUKU_FAMILY_ARCHETYPE_PREFIX))
		{
			continue;
		}

		const auto revision = g_BindingSourceRevisions.find(archetype);
		const auto bytes = g_CanonicalBindingSources.find(archetype);

		if (revision == g_BindingSourceRevisions.end() || revision->second != sourceRevision ||
			bytes == g_CanonicalBindingSources.end() || !bytes->second || *bytes->second != source ||
			!g_ActionPresentationsByArchetype.contains(archetype) || !g_AttachmentGripsByArchetype.contains(archetype))
		{
			return false;
		}

		any = true;
	}

	return any;
}

// 대표 호출 위치 · CLoading_BossKoukuSaydon::Admit_RunProduct
// staged의 값을 출력 참조 out로 옮긴다.
static bool Load_PresentationBindings(
	const Engine::CModel& model,
	unordered_map<string, KOUKU_SAYDON_ACTION_PRESENTATION>& out,
	string& outStatus,
	uint32_t& outRevision,
	ATTACHMENT_GRIPS& outGrips,
	const uint32_t expectedRevision = 0u,
	const string* supplied = nullptr,
	const bool canonical = false,
	shared_ptr<const string>* outCanonicalSource = nullptr)
{
	if (!supplied && !canonical && g_AdmittedDraft)
	{
		supplied = &g_AdmittedDraft->PresentationJson;
	}

	shared_ptr<const string> canonicalSource;
	string_view text;

	if (supplied)
	{
		if (supplied->empty() || supplied->size() > MAX_BINDING_BYTES)
		{
			outStatus = "Draft animation binding is empty or oversized.";
			return false;
		}

		text = *supplied;
	}
	else
	{
		if (!Read_CanonicalBindingSource(canonicalSource, outStatus))
		{
			return false;
		}

		text = *canonicalSource;
	}

	DATA_JSON_VALUE root;
	string parseError;

	// 판단 1. Required도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(text, root, parseError) || !Has_BindingDocumentProperties(root))
	{
		outStatus = "KoukuSaydon Product animation binding is malformed: " + parseError;
		return false;
	}

	const DATA_JSON_VALUE* schema = Required(root, "schema", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* version = Required(root, "formatVersion", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* archetype = Required(root, "bossArchetypeId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* sourceRevision = Required(root, "sourceRevision", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* bindings = Required(root, "bindings", DATA_JSON_TYPE::ARRAY);

	// Animation and presentation readers consume the same Product document.
	// Its optional light pin must not reject all otherwise valid animations.
	const DATA_JSON_VALUE* lightRevision = root.Find("lightResourceRevision");
	uint32_t parsedVersion = 0u;
	uint32_t parsedRevision = 0u;
	uint32_t parsedLightRevision = 0u;

	// 판단 1-1. 쿠크 애니메이션은 스키마·버전·보스 원형과 예상 리비전이 맞는 바인딩 배열에서 읽는다.
	// 라이트 리비전까지 확인해 서로 다른 게시본의 자료가 섞이지 않게 한다.
	if (nullptr == schema || schema->Get_String() != BINDING_SCHEMA || nullptr == version ||
		!Try_U32(*version, BINDING_VERSION, parsedVersion) || parsedVersion != BINDING_VERSION ||
		nullptr == archetype || archetype->Get_String() != BossPrototype::KOUKU_ARCHETYPE ||
		nullptr == sourceRevision || !Try_U32(*sourceRevision, (numeric_limits<uint32_t>::max)(), parsedRevision) ||
		0u == parsedRevision || (expectedRevision != 0u && parsedRevision != expectedRevision) ||
		(nullptr != lightRevision &&
		 (!Try_U32(*lightRevision, (numeric_limits<uint32_t>::max)(), parsedLightRevision) ||
		  0u == parsedLightRevision)) ||
		nullptr == bindings || bindings->Get_Array().empty() || bindings->Get_Array().size() > 16384u)
	{
		outStatus = "KoukuSaydon Product animation binding header is invalid.";
		return false;
	}

	unordered_map<string, KOUKU_SAYDON_ACTION_PRESENTATION> staged;
	size_t skipped = 0u;
	unordered_set<string> duplicates;

	// 판단 2. bindings->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& value : bindings->Get_Array())
	{
		const auto hasAnimationFields = [&value]()
		{
			const initializer_list<string_view> required = {
				"actionId",
				"occurrenceId",
				"clip",
				"startOffsetMs",
				"sourceStartMs",
				"playMs",
				"playRate",
				"endPolicy"};
			const initializer_list<string_view> optional = {
				"unblendedBoneContact",
				"animationRootVerticalScale",
				"blendInMs",
				"blendFromClip",
				"blendFromSourceMs",
				"holdAtWindowEnd",
				"sourceEndMs",
				"animationBlendWindows"};

			// 판단 2-1. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
			if (!value.Is_Object())
			{
				return false;
			}

			for (auto name : required)
			{
				if (!value.Find(name))
				{
					return false;
				}
			}

			for (const auto& [key, field] : value.Get_Object())
			{
				if (std::find(required.begin(), required.end(), key) == required.end() &&
					std::find(optional.begin(), optional.end(), key) == optional.end())
				{
					return false;
				}
			}

			return true;
		};

		if (!hasAnimationFields())
		{
			outStatus = "KoukuSaydon Product animation row has unexpected fields.";
			++skipped;
			continue;
		}

		const DATA_JSON_VALUE* action = Required(value, "actionId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* occurrence = Required(value, "occurrenceId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* clip = Required(value, "clip", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* startOffset = Required(value, "startOffsetMs", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* sourceStart = Required(value, "sourceStartMs", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* playMs = Required(value, "playMs", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* playRate = Required(value, "playRate", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* endPolicy = Required(value, "endPolicy", DATA_JSON_TYPE::STRING);
		KOUKU_SAYDON_ACTION_PRESENTATION row;
		const DATA_JSON_VALUE* unblended = value.Find("unblendedBoneContact");
		const auto* verticalScale = value.Find("animationRootVerticalScale");
		const auto* holdAtEnd = value.Find("holdAtWindowEnd");
		const auto* sourceEnd = value.Find("sourceEndMs");

		// 판단 2-2. 한 애니메이션 행의 행동·발생·클립과 원본/재생 시간, 끝 정책·포즈 유지, 실제 모델 클립을 확인한다.
		// 지원하지 않는 행은 누락 수를 늘리고 다음 행을 계속 읽는다.
		if (nullptr == action || !Is_StableToken(action->Get_String()) || nullptr == occurrence ||
			!Is_StableToken(occurrence->Get_String()) || nullptr == clip || !Is_StableToken(clip->Get_String()) ||
			nullptr == startOffset || !Try_U32(*startOffset, 600000u, row.iStartOffsetMs) || nullptr == sourceStart ||
			!Try_U32(*sourceStart, 600000u, row.iSourceStartMs) ||
			(sourceEnd && !Try_U32(*sourceEnd, 600000u, row.iSourceEndMs)) || nullptr == playMs ||
			!Try_U32(*playMs, 600000u, row.iPlayMs) || 0u == row.iPlayMs || nullptr == playRate ||
			!playRate->Is_Number() || !std::isfinite(playRate->Get_Number()) || playRate->Get_Number() < 0.1 ||
			playRate->Get_Number() > 4.0 || nullptr == endPolicy ||
			(endPolicy->Get_String() != "EXACT" && endPolicy->Get_String() != "HOLD_LAST_POSE" &&
			 endPolicy->Get_String() != "LOOP_TO_WINDOW") ||
			(holdAtEnd && !holdAtEnd->Is_Boolean()) || !Has_Clip(model, clip->Get_String()) ||
			(unblended && !unblended->Is_Boolean()) ||
			(verticalScale && (!verticalScale->Is_Number() || !std::isfinite(verticalScale->Get_Number()) ||
							   verticalScale->Get_Number() < 0.0 || verticalScale->Get_Number() > 1.0)))
		{
			outStatus = "KoukuSaydon Product animation row is invalid or unsupported.";
			++skipped;
			continue;
		}

		row.strActionId = action->Get_String();
		row.strOccurrenceId = occurrence->Get_String();
		row.strClip = clip->Get_String();
		row.fPlayRate = static_cast<f32_t>(playRate->Get_Number());
		row.fAnimationRootVerticalScale = verticalScale ? static_cast<f32_t>(verticalScale->Get_Number()) : 1.f;
		row.bUnblendedBoneContact = unblended && unblended->Get_Boolean();
		row.bLoopToWindow = endPolicy->Get_String() == "LOOP_TO_WINDOW";
		row.bHoldAtWindowEnd = (holdAtEnd && holdAtEnd->Get_Boolean()) || endPolicy->Get_String() == "HOLD_LAST_POSE";
		double nativeDurationMs = 0.0, sampledSourceMs = 0.0;

		// 판단 2-2. Has_Clip도 model를 사용하므로 먼저 Try_GetClipDurationMs의 결과를 확인한다. 이 항목은 건너뛴다.
		if (!Try_GetClipDurationMs(model, row.strClip, nativeDurationMs) ||
			(endPolicy->Get_String() != "HOLD_LAST_POSE" && row.iSourceStartMs >= nativeDurationMs) ||
			!CKoukuSaydonCompositionDocument::Try_SampleAnimationSourceMs(
				row.iSourceStartMs,
				row.iSourceEndMs,
				0.0,
				row.fPlayRate,
				nativeDurationMs,
				row.bLoopToWindow,
				sampledSourceMs))
		{
			outStatus = "KoukuSaydon Product animation source range is invalid: " + row.strActionId;
			++skipped;
			continue;
		}

		const auto* blendMs = value.Find("blendInMs");
		const auto* blendClip = value.Find("blendFromClip");
		const auto* blendSource = value.Find("blendFromSourceMs");

		if (blendMs || blendClip || blendSource)
		{
			if (!blendMs || !Try_U32(*blendMs, 1000u, row.iBlendInMs) || !row.iBlendInMs ||
				row.iBlendInMs > row.iPlayMs || !blendClip || !blendClip->Is_String() ||
				!Has_Clip(model, blendClip->Get_String()) || !blendSource || !blendSource->Is_Number() ||
				!std::isfinite(blendSource->Get_Number()) || blendSource->Get_Number() < 0.0 ||
				blendSource->Get_Number() > 600000.0)
			{
				outStatus = "KoukuSaydon Product animation transition is invalid.";
				++skipped;
				continue;
			}

			double previousDurationMs = 0.0;

			if (!Try_GetClipDurationMs(model, blendClip->Get_String(), previousDurationMs))
			{
				outStatus = "KoukuSaydon Product animation transition clip is invalid.";
				++skipped;
				continue;
			}

			row.strBlendFromClip = blendClip->Get_String();
			// Publisher samples the previous cropped range at its actual
			// transition boundary. Preserve the legacy native-end clamp when
			// an older Product row stores an uncapped previous source time.
			row.fBlendFromSourceMs = float((std::min)(previousDurationMs, blendSource->Get_Number()));
		}

		if (const auto* windows = value.Find("animationBlendWindows"))
		{
			if (!CKoukuSaydonAnimationBlend::Read_ProductWindows(*windows, row.AnimationBlendWindows, outStatus) ||
				!CKoukuSaydonAnimationBlend::Validate_ModelWindows(model, row.AnimationBlendWindows, outStatus))
			{
				++skipped;
				continue;
			}
		}

		const string actionId = row.strActionId;

		// 판단 2-3. staged의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 staged.erase을 호출한다.
		if (duplicates.contains(actionId) || !staged.emplace(actionId, std::move(row)).second)
		{
			staged.erase(actionId);
			duplicates.insert(actionId);
			outStatus = "KoukuSaydon Product animation actionId is duplicated.";
			++skipped;
			continue;
		}
	}

	ATTACHMENT_GRIPS stagedGrips;

	if (const auto* grips = root.Find("attachmentGrips"))
	{
		const auto* patterns = Required(root, "patterns", DATA_JSON_TYPE::ARRAY);

		// 판단 3. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 grips의 JSON 형식을 먼저 확인한다.
		if (!grips->Is_Array() || grips->Get_Array().size() > 4096u || !patterns)
		{
			outStatus = "KoukuSaydon attachmentGrips requires bounded rows and Product patterns.";
			return false;
		}

		// 판단 4. grips->Get_Array()에서 id에 대응하는 항목을 찾기 위해 grip를 하나씩 대조한다.
		for (const auto& grip : grips->Get_Array())
		{
			if (!Has_ExactProperties(grip, {"patternId", "attachmentSlot", "gripLocalOffset"}))
			{
				outStatus = "KoukuSaydon attachment grip fields are malformed.";
				return false;
			}

			const auto* id = Required(grip, "patternId", DATA_JSON_TYPE::STRING);
			const auto* slot = Required(grip, "attachmentSlot", DATA_JSON_TYPE::STRING);
			const auto* offset = Required(grip, "gripLocalOffset", DATA_JSON_TYPE::ARRAY);

			// 판단 4-1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
			if (!id || !Is_StableToken(id->Get_String()) || !slot || slot->Get_String() != "BOSS_LEFT_HAND" ||
				!offset || offset->Get_Array().size() != 3u ||
				std::count_if(
					patterns->Get_Array().begin(),
					patterns->Get_Array().end(),
					[&](const auto& pattern)
					{
						const auto* patternId = Required(pattern, "patternId", DATA_JSON_TYPE::STRING);

						return patternId && patternId->Get_String() == id->Get_String();
					}) != 1)
			{
				outStatus = "KoukuSaydon attachment grip has an invalid pattern, slot or offset.";
				return false;
			}

			float components[3]{};

			for (size_t i = 0; i < 3u; ++i)
			{
				const auto& number = offset->Get_Array()[i];

				// 판단 4-2. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 number의 JSON 형식을 먼저 확인한다.
				if (!number.Is_Number() || !std::isfinite(number.Get_Number()) ||
					std::abs(number.Get_Number()) > CPlayerHandGripTransform::MAX_GRIP_OFFSET_COMPONENT_M)
				{
					outStatus = "KoukuSaydon gripLocalOffset must contain finite metre components within +/-10.";
					return false;
				}

				components[i] = static_cast<float>(number.Get_Number());
			}

			const PLAYER_HAND_GRIP_LOCAL_OFFSET parsed{components[0], components[1], components[2]};

			// 판단 4-3. stagedGrips의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (!stagedGrips.emplace(id->Get_String(), parsed).second)
			{
				outStatus = "KoukuSaydon attachment grip patternId is duplicated.";
				return false;
			}
		}
	}

	outGrips = std::move(stagedGrips);
	out = std::move(staged);
	outRevision = parsedRevision;

	if (outCanonicalSource)
	{
		*outCanonicalSource = std::move(canonicalSource);
	}

	outStatus = "Loaded " + std::to_string(out.size()) + " KoukuSaydon Product animation action(s), skipped " +
				std::to_string(skipped) + " invalid row(s).";

	return true;
}

// 호출 위치 · CLoading_BossKoukuSaydon::Is_ArenaBossArchetype (presentationId에 actor->clientPresentationId 전달)
// 지정한 연출 ID가 쿠크 연출 패밀리에 속하는지 검사한다.
static bool Is_FamilyPresentationId(const string_view presentationId)
{
	return presentationId.size() > KOUKU_FAMILY_PRESENTATION_PREFIX.size() + KOUKU_FAMILY_PRESENTATION_SUFFIX.size() &&
		   presentationId.starts_with(KOUKU_FAMILY_PRESENTATION_PREFIX) &&
		   presentationId.ends_with(KOUKU_FAMILY_PRESENTATION_SUFFIX);
}

// 호출 위치 · CLoader::Ready_For_KoukuSaydonArena(Loader.cpp)
// 새 레벨 로드 시 해당 레벨에 사용할 쿠크 연출 리소스 준비 상태를 시작한다.
void CLoading_BossKoukuSaydon::Begin_LevelLoad(const uint32_t iLevelIndex)
{
	scoped_lock lock{g_KoukuAssetMutex};
	g_ReadyByLevel.erase(iLevelIndex);
	g_ActionPresentationsByArchetype.clear();
	g_AttachmentGripsByArchetype.clear();
	g_BindingSourceRevisions.clear();
	g_CanonicalBindingSources.clear();
	g_LastCanonicalBindingSource.reset();
	g_BindingPreparation.reset();
	g_PreparedDraft.reset();
	g_AdmittedDraft.reset();
	g_AdmittedRunEpoch = g_AdmittedSourceRevision = g_PreparedAuthorizedEpoch = 0u;
	g_RunAdmissionFailed = false;
	g_Status = "KoukuSaydon presentation is waiting for Product admission.";
}

// 호출 위치 · CCharacter::Apply_MazePresentation(Character.cpp)
HRESULT CLoading_BossKoukuSaydon::Ensure_MazeHammerPrototype(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, const uint32_t iLevelIndex)
{
	if (!pDevice || !pContext || iLevelIndex >= ETOUI(LEVEL::END))
	{
		return E_INVALIDARG;
	}

	scoped_lock lock{g_KoukuAssetMutex};
	auto& ready = g_ReadyByLevel[iLevelIndex];
	constexpr const char* key = "avatar.kouku-saydon.maze-hammer";

	if (ready.contains(key))
	{
		return S_FALSE;
	}

	Engine::MODEL_ASSET_LOAD_DESC load;
	string status;

	if (!CActorCatalog::Build_ModelLoadDescription(
			"Effect/KoukuSaydon/WorldObjects/WhirlwindHammer/WhirlwindHammer.wmodel",
			load,
			status))
	{
		return Fail_Loading("KoukuSaydon", g_Status, "Card maze hammer material input failed: " + status);
	}

	// The same world-object mesh is 56.016 cm long. The hand bone already
	// carries the class cm-to-m conversion; only the world's authored x2 remains.
	auto model = Engine::CModel::Create(pDevice, pContext, MODEL::NONANIM, load, XMMatrixScaling(2.f, 2.f, 2.f));

	if (!model || !model->Get_NumMeshes())
	{
		return Fail_Loading("KoukuSaydon", g_Status, "Card maze hammer model failed.");
	}

	vector<pair<wstring, unique_ptr<Engine::CPrototype>>> staged;
	staged.emplace_back(KOUKU_MAZE_HAMMER_PROTOTYPE_TAG, std::move(model));

	// 판단 1. 미로 기믹의 망치 모델을 사용할 수 있도록 레벨의 원형 등록 상태를 준비한다.
	if (FAILED(CGameInstance::Get().Add_Prototypes(iLevelIndex, std::move(staged))))
	{
		return Fail_Loading("KoukuSaydon", g_Status, "Card maze hammer prototype commit failed.");
	}

	ready.insert(key);

	return S_OK;
}

// 호출 위치 · CClientReplication::Create_Character(ClientReplication.cpp)
HRESULT CLoading_BossKoukuSaydon::Ensure_ClownBodyPrototype(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, const uint32_t iLevelIndex)
{
	/* Polymorph 4134 is the player's MN_RPCZ_00-1 madness doll. Its
	100-bone body embeds its original and offline-tuned clips with variant material;
	the existing MN_RPCZ_00 boss remains a separate catalog presentation. */
	constexpr string_view CLOWN_BODY_ASSET = "Character/KoukuSaton/MN_RPCZ_00-1/MN_RPCZ_00-1.wmodel";
	constexpr f32_t CLOWN_BODY_PRE_SCALE = 0.017f * 0.709f;
	constexpr string_view CLOWN_READY_KEY = "avatar.kouku-saydon.clown";
	constexpr const char_t* CLOWN_IDLE_CLIP = "rpcz00p_idle_battle_1";
	constexpr const char_t* CLOWN_RUN_CLIP = "rpcz00p_run_battle_1";

	/* The held WP_MN_RHKP_07 and Q's fm_g_rhkp_01 are the same mesh in
	different cook bases. Q's centimetre mesh at StartSize 2 matches this
	metre-authored hand-frame cook, but its source anchor omits the Mario
	body-part shrink. Cancel that shrink in this Mario-only weapon so it
	keeps Q's observed size while following the actual hand. The authored Q
	hides its duplicate mesh emitters and retains its charge/swing/hit FX.
	Keep the measured hand-frame pitch: 220 degrees raises the hammer head
	30 degrees above forward in rpcz00p_idle_battle_1. */
	constexpr string_view CLOWN_HAMMER_ASSET = "Character/Monster/MarioOriginal/REUP/WP_MN_RHKP_07_Static.wmodel";
	constexpr f32_t CLOWN_HAMMER_PRE_SCALE = 1.313f * (2.3730526f / 1.5f);
	constexpr f32_t CLOWN_HAMMER_PITCH_DEGREES = 220.f;
	constexpr f32_t CLOWN_HAMMER_YAW_DEGREES = 0.f;
	constexpr f32_t CLOWN_HAMMER_ROLL_DEGREES = 0.f;

	if (nullptr == pDevice || nullptr == pContext || iLevelIndex >= ETOUI(LEVEL::END))
	{
		return E_INVALIDARG;
	}

	scoped_lock lock{g_KoukuAssetMutex};
	auto& ready = g_ReadyByLevel[iLevelIndex];

	if (ready.contains(string(CLOWN_READY_KEY)))
	{
		return S_FALSE;
	}

	Engine::MODEL_ASSET_LOAD_DESC bodyLoad;
	string materialStatus;

	if (!CActorCatalog::Build_ModelLoadDescription(CLOWN_BODY_ASSET, bodyLoad, materialStatus))
	{
		return Fail_Loading("KoukuSaydon", g_Status, "KoukuSaydon clown material input failed: " + materialStatus);
	}

	/* CCharacter turns every playable body with the same -90 degree admission
	yaw (see CLoading_Character); the avatar follows that so it
	faces where the class body faced. */
	unique_ptr<Engine::CModel> body = Engine::CModel::Create(
		pDevice,
		pContext,
		MODEL::ANIM,
		bodyLoad,
		XMMatrixScaling(CLOWN_BODY_PRE_SCALE, CLOWN_BODY_PRE_SCALE, CLOWN_BODY_PRE_SCALE) *
			XMMatrixRotationY(XMConvertToRadians(-90.f)));

	if (nullptr == body || 0u == body->Get_NumMeshes() || 0u == body->Get_SkeletonHash() || !body->Has_Animations())
	{
		return Fail_Loading("KoukuSaydon", g_Status, "KoukuSaydon clown body has no usable animated geometry.");
	}

	if (!Has_Clip(*body, CLOWN_IDLE_CLIP) || !Has_Clip(*body, CLOWN_RUN_CLIP))
	{
		return Fail_Loading("KoukuSaydon", g_Status, "KoukuSaydon clown body is missing its idle/run clips.");
	}

	/* Without the model the doll mimes its own swing clip. The socket bone is
	checked before the body is moved from. A class weapon is a static part on
	the static shader, so the hammer is admitted exactly that way; the rigged
	original would be refused as NONANIM and take the body down with it. */
	if (!body->Has_Bone(KOUKU_CLOWN_HAMMER_SOCKET_BONE))
	{
		return Fail_Loading("KoukuSaydon", g_Status, "KoukuSaydon clown body has no right-hand bone for the hammer.");
	}

	const std::filesystem::path hammerPath = CRuntimeAssetRoot::Resolve(CLOWN_HAMMER_ASSET);

	if (hammerPath.empty())
	{
		return Fail_Loading("KoukuSaydon", g_Status, "KoukuSaydon clown hammer asset path is invalid.");
	}

	unique_ptr<Engine::CModel> hammer = Engine::CModel::Create(
		pDevice,
		pContext,
		MODEL::NONANIM,
		hammerPath.string().c_str(),
		XMMatrixRotationRollPitchYaw(
			XMConvertToRadians(CLOWN_HAMMER_PITCH_DEGREES),
			XMConvertToRadians(CLOWN_HAMMER_YAW_DEGREES),
			XMConvertToRadians(CLOWN_HAMMER_ROLL_DEGREES)) *
			XMMatrixScaling(CLOWN_HAMMER_PRE_SCALE, CLOWN_HAMMER_PRE_SCALE, CLOWN_HAMMER_PRE_SCALE));

	if (nullptr == hammer || 0u == hammer->Get_NumMeshes())
	{
		return Fail_Loading("KoukuSaydon", g_Status, "KoukuSaydon clown hammer static cook did not load.");
	}

	vector<pair<wstring, unique_ptr<Engine::CPrototype>>> staged;
	staged.emplace_back(KOUKU_CLOWN_BODY_PROTOTYPE_TAG, std::move(body));
	staged.emplace_back(KOUKU_CLOWN_HAMMER_PROTOTYPE_TAG, std::move(hammer));

	// 판단 1. 광대 몸체를 복제할 수 있도록 해당 레벨에 모델 원형을 준비한다.
	if (FAILED(CGameInstance::Get().Add_Prototypes(iLevelIndex, std::move(staged))))
	{
		return Fail_Loading("KoukuSaydon", g_Status, "KoukuSaydon clown body prototype commit failed.");
	}

	ready.insert(string(CLOWN_READY_KEY));
	g_Status = "KoukuSaydon clown body admitted.";

	return S_OK;
}

// 호출 위치 · CLoading_BossKoukuSaydon::Get_ModelPrototypeTag
// 복제된 보스의 원형 ID가 쿠크 전투 아레나용 모델에 해당하는지 검사한다.
bool_t CLoading_BossKoukuSaydon::Is_ArenaBossArchetype(const string_view archetypeId)
{
	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (!archetypeId.starts_with(KOUKU_FAMILY_ARCHETYPE_PREFIX) || !Is_StableToken(archetypeId))
	{
		return false;
	}

	const BOSS_ACTOR_ENTRY* actor = CActorCatalog::Find_Boss(archetypeId);

	return nullptr != actor && Is_FamilyPresentationId(actor->clientPresentationId);
}

// 호출 위치 · CClientReplication::Apply_WorldEntitySpawn(ClientReplication.cpp)
HRESULT CLoading_BossKoukuSaydon::Ensure_Prototypes(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const uint32_t iLevelIndex,
	const string_view archetypeId)
{
	if (nullptr == pDevice || nullptr == pContext || iLevelIndex >= ETOUI(LEVEL::END) ||
		!Is_ArenaBossArchetype(archetypeId))
	{
		return E_INVALIDARG;
	}

	scoped_lock lock{g_KoukuAssetMutex};
	auto& ready = g_ReadyByLevel[iLevelIndex];

	if (ready.contains(string(archetypeId)))
	{
		return S_FALSE;
	}

	const bool_t isGateOneKouku = archetypeId == BossPrototype::KOUKU_ARCHETYPE;
	const BOSS_ACTOR_ENTRY* actor = CActorCatalog::Find_Boss(archetypeId);

	if (nullptr == actor ||
		(isGateOneKouku && (actor->clientPresentationId != KOUKU_PRESENTATION || !actor->weaponModel.empty() ||
							0.f != actor->weaponModelPreScale)) ||
		(!actor->weaponModel.empty() && actor->weaponModelPreScale <= 0.f))
	{
		return Fail_Loading("KoukuSaydon", g_Status, "No exact embedded-body KoukuSaydon boss catalog row exists.");
	}

	Engine::MODEL_ASSET_LOAD_DESC bodyLoad;
	string materialStatus;

	if (!CActorCatalog::Build_ModelLoadDescription(actor->bodyModel, bodyLoad, materialStatus))
	{
		return Fail_Loading("KoukuSaydon", g_Status, "KoukuSaydon body material input failed: " + materialStatus);
	}

	const f32_t scale = actor->bodyModelPreScale;
	unique_ptr<Engine::CModel> body =
		Engine::CModel::Create(pDevice, pContext, MODEL::ANIM, bodyLoad, XMMatrixScaling(scale, scale, scale));

	if (nullptr == body || 0u == body->Get_NumMeshes() || 0u == body->Get_SkeletonHash() || !body->Has_Animations())
	{
		return Fail_Loading("KoukuSaydon", g_Status, "KoukuSaydon embedded body has no usable animated geometry.");
	}

	if (!actor->animationSetId.empty() && actor->animationSetId != actor->bodyModel)
	{
		const auto donorPath = CRuntimeAssetRoot::Resolve(actor->animationSetId);

		if (donorPath.empty())
		{
			return Fail_Loading("KoukuSaydon", g_Status, "KoukuSaydon animation donor path is invalid.");
		}

		const auto donor = Engine::CModel::Create(
			pDevice,
			pContext,
			MODEL::ANIM,
			donorPath.string().c_str(),
			XMMatrixScaling(scale, scale, scale));

		// Attach validates the full skeleton identity and every duplicate clip before mutation.
		// Body geometry and its embedded gameplay clips remain on this same prototype.
		if (!donor || !donor->Has_Animations() || FAILED(body->Attach_AnimationSet(*donor)))
		{
			return Fail_Loading(
				"KoukuSaydon",
				g_Status,
				"KoukuSaydon animation donor does not match its body: " + actor->animationSetId);
		}
	}

	if (!Has_Clip(*body, actor->presentationClips.idle))
	{
		return Fail_Loading("KoukuSaydon", g_Status, "KoukuSaydon body is missing the catalog idle clip.");
	}

	/* The weapon is a second animated model following the body's source clock
	and socket bone. Its own pre-transform converts the weapon's authored
	units; the socket bone matrix later adds the body's pre-transform. */
	unique_ptr<Engine::CModel> weapon;

	if (!actor->weaponModel.empty())
	{
		if (!body->Has_Bone(Get_WeaponSocketBone()))
		{
			return Fail_Loading(
				"KoukuSaydon",
				g_Status,
				"KoukuSaydon body has no weapon socket bone for its catalog weapon.");
		}

		Engine::MODEL_ASSET_LOAD_DESC weaponLoad;

		if (!CActorCatalog::Build_ModelLoadDescription(actor->weaponModel, weaponLoad, materialStatus))
		{
			return Fail_Loading("KoukuSaydon", g_Status, "KoukuSaydon weapon material input failed: " + materialStatus);
		}

		/* The catalog rotation turns the weapon's authored axes onto the
		socket's before the scale; the scale is uniform, so the order only
		documents the intent. */
		const f32_t weaponScale = actor->weaponModelPreScale;
		const float3_t& weaponRotation = actor->weaponModelPreRotationDegrees;
		weapon = Engine::CModel::Create(
			pDevice,
			pContext,
			MODEL::ANIM,
			weaponLoad,
			XMMatrixRotationRollPitchYaw(
				XMConvertToRadians(weaponRotation.x),
				XMConvertToRadians(weaponRotation.y),
				XMConvertToRadians(weaponRotation.z)) *
				XMMatrixScaling(weaponScale, weaponScale, weaponScale));

		if (nullptr == weapon || 0u == weapon->Get_NumMeshes())
		{
			return Fail_Loading("KoukuSaydon", g_Status, "KoukuSaydon weapon has no usable geometry.");
		}
	}

	/* One Product binding document serves every arena boss; the loader keeps
	only the rows whose clip exists on this body, so a Saydon pattern never
	resolves on the Kouku rig and vice versa. */
	unordered_map<string, KOUKU_SAYDON_ACTION_PRESENTATION> bindings;
	string bindingStatus;
	uint32_t bindingRevision = 0u;
	ATTACHMENT_GRIPS grips;
	shared_ptr<const string> canonicalSource;

	if (!Load_PresentationBindings(
			*body,
			bindings,
			bindingStatus,
			bindingRevision,
			grips,
			0u,
			nullptr,
			false,
			&canonicalSource))
	{
		// A missing action document must not remove the boss body and other tools.
		bindingStatus = "Animation bindings unavailable; boss body remains usable: " + bindingStatus;
		OutputDebugStringA(("[KoukuSaydonPresentation] " + bindingStatus + "\n").c_str());
	}

	bindingStatus = string(archetypeId) + ": " + bindingStatus;

	vector<pair<wstring, unique_ptr<Engine::CPrototype>>> staged;
	staged.emplace_back(Get_ModelPrototypeTag(archetypeId), std::move(body));

	if (nullptr != weapon)
	{
		staged.emplace_back(Get_WeaponModelPrototypeTag(archetypeId), std::move(weapon));
	}

	// 판단 1. 망치·광대 모델만 먼저 준비되는 레벨도 있다. 첫 보스 모델과 함께 부모·몸체 원형을 등록한다.
	// 이후 쿠크와 대형 세이튼은 각자의 catalog 모델로 같은 두 원형을 독립 복제한다.
	const bool firstBoss = std::none_of(
		ready.begin(),
		ready.end(),
		[](const string& key)
		{
			return key.starts_with(KOUKU_FAMILY_ARCHETYPE_PREFIX);
		});

	if (firstBoss)
	{
		staged.emplace_back(Get_GameObjectPrototypeTag(), CKoukuSaydon::Create(pDevice, pContext));
		staged.emplace_back(CBody_KoukuSaydon::PrototypeTag, CBody_KoukuSaydon::Create(pDevice, pContext));
	}

	for (const auto& [tag, prototype] : staged)
	{
		if (tag.empty() || nullptr == prototype)
		{
			return Fail_Loading("KoukuSaydon", g_Status, "KoukuSaydon presentation prototype creation failed.");
		}
	}

	if (FAILED(CGameInstance::Get().Add_Prototypes(iLevelIndex, std::move(staged))))
	{
		return Fail_Loading("KoukuSaydon", g_Status, "KoukuSaydon presentation prototype commit failed.");
	}

	g_ActionPresentationsByArchetype[string(archetypeId)] = std::move(bindings);
	g_AttachmentGripsByArchetype[string(archetypeId)] = std::move(grips);
	g_BindingSourceRevisions[string(archetypeId)] = bindingRevision;
	g_CanonicalBindingSources[string(archetypeId)] = std::move(canonicalSource);
	ready.insert(string(archetypeId));
	g_Status = std::move(bindingStatus);

	return S_OK;
}

// 호출 위치 · CClientReplication::Apply_WorldSnapshot(ClientReplication.cpp)
// 원형·액션 식별자로 준비된 바인딩을 찾아 실행할 애니메이션 정보를 출력한다.
bool_t CLoading_BossKoukuSaydon::Try_Resolve_Action(
	const string_view archetypeId,
	const string_view actionId,
	KOUKU_SAYDON_ACTION_PRESENTATION& outPresentation,
	const uint32_t expectedSourceRevision)
{
	scoped_lock lock{g_KoukuAssetMutex};

	if (g_RunAdmissionFailed)
	{
		return false;
	}

	if (expectedSourceRevision && g_BindingSourceRevisions[string(archetypeId)] != expectedSourceRevision)
	{
		return false;
	}

	const auto owner = g_ActionPresentationsByArchetype.find(string(archetypeId));

	// 판단 1. g_ActionPresentationsByArchetype의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (owner == g_ActionPresentationsByArchetype.end())
	{
		return false;
	}

	const auto found = owner->second.find(string(actionId));

	if (found == owner->second.end())
	{
		return false;
	}

	outPresentation = found->second;

	return true;
}

// 호출 위치 · CClientReplication::Apply_PlayerSnapshot(ClientReplication.cpp)
// 무기 등 부착물의 손잡이에 사용할 본·보정 정보를 기준 바인딩에서 조회한다.
bool_t CLoading_BossKoukuSaydon::Try_Resolve_AttachmentGrip(
	const string_view archetypeId,
	const string_view patternId,
	const LostArk::Shared::PLAYER_ATTACHMENT_SLOT slot,
	PLAYER_HAND_GRIP_LOCAL_OFFSET& outOffset,
	const uint32_t expectedSourceRevision)
{
	if (slot != LostArk::Shared::PLAYER_ATTACHMENT_SLOT::BOSS_LEFT_HAND)
	{
		return false;
	}

	scoped_lock lock{g_KoukuAssetMutex};

	if (g_RunAdmissionFailed)
	{
		return false;
	}

	const auto revision = g_BindingSourceRevisions.find(string(archetypeId));

	// 판단 1. g_BindingSourceRevisions의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (revision == g_BindingSourceRevisions.end() || !revision->second ||
		(expectedSourceRevision && revision->second != expectedSourceRevision))
	{
		return false;
	}

	const auto owner = g_AttachmentGripsByArchetype.find(string(archetypeId));

	// 판단 2. g_AttachmentGripsByArchetype의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (owner == g_AttachmentGripsByArchetype.end())
	{
		return false;
	}

	const auto found = owner->second.find(string(patternId));

	if (found == owner->second.end())
	{
		return false;
	}

	outOffset = found->second;

	return true;
}

// CClientReplication이 스폰에 실패하면 가장 최근에 남긴 준비·승인 사유를 읽는다.
const string& CLoading_BossKoukuSaydon::Get_Status()
{
	return g_Status;
}

// 호출 위치 · CKoukuSaydonBossTool::Play_Draft(KoukuSaydonBossTool.cpp)
shared_ptr<const Client::KOUKU_SAYDON_DRAFT_PRODUCT> CLoading_BossKoukuSaydon::Prepare_DraftProduct(
	const string& presentationJson,
	const string& encounterJson,
	const string& gameplayRows,
	const uint32_t sourceRevision,
	string& status)
{
	auto candidate = std::make_shared<KOUKU_SAYDON_DRAFT_PRODUCT>();
	candidate->PresentationJson = presentationJson;
	candidate->EncounterJson = encounterJson;
	candidate->iSourceRevision = sourceRevision;

	if (!sourceRevision || !CNetworkManager::Compute_KoukuDraftRowsRevision(gameplayRows, candidate->RowsRevision) ||
		!CKoukuSaydonPresentationPlayer::Validate_DraftProductJson(presentationJson, sourceRevision, status))
	{
		if (status.empty())
		{
			status = "Draft gameplay/presentation identity is invalid.";
		}

		return {};
	}

	// draft 준비와 의존 자원 수집은 게시 encounter와 같은 제한으로 후보만 검증한다.
	DATA_JSON_VALUE root;
	DATA_JSON_PARSE_LIMITS limits;
	string error;
	limits.iMaximumBytes = 64u * 1024u * 1024u;
	limits.iMaximumValues = 4'000'000u;

	// 판단 1. encounterJson에서 처리할 원소가 하나도 없을 때 반환할 값은 {}이다. 이 경우 순회를 시작할 필요가 없다.
	if (encounterJson.empty())
	{
		status = "Draft encounter is empty.";
		return {};
	}

	if (encounterJson.size() > limits.iMaximumBytes)
	{
		status = "Draft encounter exceeds the 64 MiB limit.";
		return {};
	}

	// 판단 2. Required도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 찾지 못한 경우에는 {}를 돌려준다.
	if (!CDataJson::Parse(encounterJson, root, error, limits))
	{
		status = "Draft encounter is invalid: " + error;
		return {};
	}

	const auto* patterns = Required(root, "patterns", DATA_JSON_TYPE::ARRAY);

	// 판단 3. patterns의 멤버 Get_Array에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!patterns || patterns->Get_Array().empty() || patterns->Get_Array().size() > 4096u)
	{
		status = "Draft encounter has no bounded pattern closure.";
		return {};
	}

	vector<string> identities;

	// 판단 4. identities에 넣을 값은 patterns->Get_Array()의 각 항목에서 가져온다.
	for (const auto& pattern : patterns->Get_Array())
	{
		const auto* identity = Required(pattern, "patternId", DATA_JSON_TYPE::STRING);

		// 판단 4-1. identity의 멤버 Get_String에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!identity)
		{
			status = "Draft encounter pattern identity is missing.";
			return {};
		}

		identities.push_back(identity->Get_String());
	}

	KOUKU_SAYDON_PLAY_RESOURCES resources;

	if (!Collect_CompletePlayResources(identities, {}, sourceRevision, resources, status, candidate))
	{
		return {};
	}

	status = "Immutable draft Product parsed; canonical files are unchanged.";

	return candidate;
}

bool CLoading_BossKoukuSaydon::Stage_DraftProduct(shared_ptr<const KOUKU_SAYDON_DRAFT_PRODUCT> draft, string& status)
{
	if (!draft || !draft->iSourceRevision || !draft->RowsRevision.Is_Valid())
	{
		status = "Draft Product is not prepared.";
		return false;
	}

	scoped_lock lock{g_KoukuAssetMutex};
	g_PreparedDraft = std::move(draft);
	g_PreparedAuthorizedEpoch = 0u;
	status = "Draft Product staged for exact Server hash admission.";

	return true;
}

// 호출 위치 · CLevel_KoukuSaydonArena::Update_AdmittedPresentation(Level_KoukuSaydonArena.cpp)
// 편집 초안 제품의 식별·revision을 검사해 연출 재생에서 사용할 수 있는지 판정한다.
bool CLoading_BossKoukuSaydon::Authorize_DraftProduct(
	const LostArk::Shared::GameplayDataRevision& rowsRevision, const uint32_t runEpoch, string& status)
{
	scoped_lock lock{g_KoukuAssetMutex};

	if (g_AdmittedDraft && rowsRevision == g_AdmittedDraft->RowsRevision && runEpoch == g_AdmittedRunEpoch)
	{
		return true;
	}

	if (!rowsRevision.Is_Valid() || !runEpoch || runEpoch <= g_AdmittedRunEpoch || !g_PreparedDraft ||
		rowsRevision != g_PreparedDraft->RowsRevision)
	{
		status = "Own accepted draft hash/epoch does not match the staged Product.";
		return false;
	}

	g_PreparedAuthorizedEpoch = runEpoch;
	status.clear();

	return true;
}

// 호출 위치 · CLevel_KoukuSaydonArena::Prepare_CompletePlayResources(Level_KoukuSaydonArena.cpp)
// 준비된 레벨 원형과 정확한 sourceRevision을 확인한다. 필요한 바인딩이 모두 준비됐을 때만 ready를 true로 전달한다.
bool CLoading_BossKoukuSaydon::Prepare_ProductBindings(
	const uint32_t levelIndex,
	const uint32_t sourceRevision,
	bool& ready,
	string& status,
	shared_ptr<const KOUKU_SAYDON_DRAFT_PRODUCT> draft)
{
	ready = false;
	scoped_lock lock{g_KoukuAssetMutex};
	const auto archetypes = Ready_CanonicalBindingArchetypes(levelIndex);

	if (!sourceRevision || archetypes.empty())
	{
		status = "Animation preparation requires an exact revision and prepared boss models.";
		return false;
	}

	if (draft && (draft->iSourceRevision != sourceRevision || !draft->RowsRevision.Is_Valid()))
	{
		status = "Draft animation preparation has no exact source/hash identity.";
		return false;
	}

	shared_ptr<const string> source;

	if (draft)
	{
		source = shared_ptr<const string>(draft, &draft->PresentationJson);
	}
	else if (!Read_CanonicalBindingSource(source, status))
	{
		return false;
	}

	if (!g_BindingPreparation || g_BindingPreparation->levelIndex != levelIndex ||
		g_BindingPreparation->sourceRevision != sourceRevision || g_BindingPreparation->archetypes != archetypes ||
		g_BindingPreparation->draft != draft)
	{
		auto staged = std::make_unique<BINDING_PREPARATION>();
		staged->levelIndex = levelIndex;
		staged->sourceRevision = sourceRevision;
		staged->source = source;
		staged->draft = draft;
		staged->archetypes = archetypes;
		// Animation/resource readiness must not admit a Product that its actual Effect reader rejects.
		// Cache this result per preparation, including failure, rather than parsing every READY frame.
		staged->presentationValid = CKoukuSaydonPresentationPlayer::Validate_ProductJson(
			*source,
			sourceRevision,
			staged->presentationStatus,
			!draft);
		staged->reusesActive = !draft && Have_PreparedCanonicalBindings(levelIndex, sourceRevision, *source);

		if (staged->reusesActive)
		{
			staged->nextArchetype = archetypes.size();
		}
		else
		{
			staged->actions = g_ActionPresentationsByArchetype;
			staged->grips = g_AttachmentGripsByArchetype;
			staged->revisions = g_BindingSourceRevisions;
			staged->sources = g_CanonicalBindingSources;
		}

		g_BindingPreparation = std::move(staged);
	}

	auto& staged = *g_BindingPreparation;

	if (!draft && *source != *staged.source)
	{
		status = "Canonical animation source changed during preparation. Prepare the saved Product again.";
		return false;
	}

	if (!staged.presentationValid)
	{
		status = "Product presentation preparation preserved the active cache: " + staged.presentationStatus;
		return false;
	}

	// 판단 1. staged.nextArchetype를 staged.archetypes의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (staged.nextArchetype < staged.archetypes.size())
	{
		// Reusing a GPU model does not make its old revision's clip cache ready.
		// Validate one model per PREPARING frame, without touching the live run.
		const auto& archetype = staged.archetypes[staged.nextArchetype];
		const auto model = std::dynamic_pointer_cast<Engine::CModel>(
			CGameInstance::Get().Clone_Prototype(levelIndex, Get_ModelPrototypeTag(archetype)));

		uint32_t revision = 0u;
		unordered_map<string, KOUKU_SAYDON_ACTION_PRESENTATION> rows;
		ATTACHMENT_GRIPS grips;

		if (!model || !Load_PresentationBindings(
						  *model,
						  rows,
						  status,
						  revision,
						  grips,
						  sourceRevision,
						  staged.source.get(),
						  true))
		{
			status = "Animation preparation preserved the active cache: " + status;
			return false;
		}

		staged.actions[archetype] = std::move(rows);
		staged.grips[archetype] = std::move(grips);
		staged.revisions[archetype] = revision;
		staged.sources[archetype] = draft ? shared_ptr<const string>{} : staged.source;
		++staged.nextArchetype;
		status = "Preparing animation bindings " + std::to_string(staged.nextArchetype) + "/" +
				 std::to_string(staged.archetypes.size());
		return true;
	}

	ready = true;
	status = "Animation bindings are staged for the exact selected Product.";

	return true;
}

// 호출 위치 · CLoading_BossKoukuSaydon::Reload_ProductBindings
// 현재 실행에서 사용할 제품과 실행 세대를 검증하고 수락된 정보만 보관한다. 원본 revision은 호출자가 전달한 값과 대조한다.
bool CLoading_BossKoukuSaydon::Admit_RunProduct(
	const uint32_t levelIndex,
	const uint32_t sourceRevision,
	const LostArk::Shared::GameplayDataRevision& rowsRevision,
	const uint32_t runEpoch,
	string& status)
{
	scoped_lock lock{g_KoukuAssetMutex};
	const auto fail = [&](const string& reason)
	{
		g_RunAdmissionFailed = true;
		status = reason;
		return false;
	};

	if (!sourceRevision)
	{
		return fail("Admitted Product source revision is missing.");
	}

	shared_ptr<const KOUKU_SAYDON_DRAFT_PRODUCT> candidate;

	if (rowsRevision.Is_Valid())
	{
		if (g_AdmittedDraft && runEpoch == g_AdmittedRunEpoch && rowsRevision == g_AdmittedDraft->RowsRevision &&
			sourceRevision == g_AdmittedDraft->iSourceRevision)
		{
			candidate = g_AdmittedDraft;
		}
		else if (
			g_PreparedDraft && runEpoch == g_PreparedAuthorizedEpoch && runEpoch > g_AdmittedRunEpoch &&
			rowsRevision == g_PreparedDraft->RowsRevision && sourceRevision == g_PreparedDraft->iSourceRevision)
		{
			candidate = g_PreparedDraft;
		}
		else
		{
			return fail("Admitted draft hash/source is unavailable locally; previous caches are preserved.");
		}

		if (!runEpoch)
		{
			return fail("Draft admission requires the Server run epoch.");
		}
	}

	const auto commitAdmission = [&]()
	{
		g_AdmittedDraft = candidate;
		g_AdmittedRunEpoch = runEpoch;
		g_AdmittedSourceRevision = sourceRevision;
		g_RunAdmissionFailed = false;
		status = g_Status = "Product animation bindings admitted for the exact run.";
		return true;
	};

	if (g_BindingPreparation && g_BindingPreparation->levelIndex == levelIndex &&
		g_BindingPreparation->sourceRevision == sourceRevision && g_BindingPreparation->draft == candidate)
	{
		auto& prepared = *g_BindingPreparation;

		if (!prepared.presentationValid || prepared.nextArchetype != prepared.archetypes.size() ||
			Ready_CanonicalBindingArchetypes(levelIndex) != prepared.archetypes)
		{
			return fail("Animation Product reached admission before its preparation barrier completed.");
		}

		// Draft bytes are owned by the exact immutable pointer whose hash/epoch
		// was authorized above. Canonical files also need a final freshness read.
		auto source = prepared.source;

		if (!candidate)
		{
			if (!Read_CanonicalBindingSource(source, status))
			{
				return fail(status);
			}

			if (*source != *prepared.source)
			{
				return fail(
					"Canonical animation source changed after READY; the previous cache is preserved. Prepare the saved Product again.");
			}
		}

		if (prepared.reusesActive)
		{
			if (!Have_PreparedCanonicalBindings(levelIndex, sourceRevision, *source))
			{
				return fail(
					"Prepared canonical animation cache changed before admission; the previous cache is preserved.");
			}
		}
		else
		{
			g_ActionPresentationsByArchetype = std::move(prepared.actions);
			g_AttachmentGripsByArchetype = std::move(prepared.grips);
			g_BindingSourceRevisions = std::move(prepared.revisions);
			g_CanonicalBindingSources = std::move(prepared.sources);
		}

		g_BindingPreparation.reset();
		return commitAdmission();
	}

	const bool retained = !g_RunAdmissionFailed && sourceRevision == g_AdmittedSourceRevision &&
						  candidate == g_AdmittedDraft && (!candidate || runEpoch == g_AdmittedRunEpoch);

	// Later occurrences keep the immutable admitted pin; they must not copy every
	// archetype's validated rows just to update the room occurrence epoch.
	if (retained)
	{
		return commitAdmission();
	}

	if (!candidate && !g_AdmittedDraft)
	{
		shared_ptr<const string> canonicalSource;

		// 판단 1. Have_PreparedCanonicalBindings도 canonicalSource를 사용하므로 먼저 Read_CanonicalBindingSource의 결과를
		// 확인한다. 이 경우에는 fail(status)를 반환한다.
		if (!Read_CanonicalBindingSource(canonicalSource, status))
		{
			return fail(status);
		}

		if (Have_PreparedCanonicalBindings(levelIndex, sourceRevision, *canonicalSource))
		{
			return commitAdmission();
		}
	}

	// Standalone/late-observer admission without a Complete Play barrier keeps
	// the existing recovery path. A prepared raid never reparses at first combat.
	auto staged = g_ActionPresentationsByArchetype;
	auto stagedGrips = g_AttachmentGripsByArchetype;
	auto revisions = g_BindingSourceRevisions;
	auto sources = g_CanonicalBindingSources;
	const auto ready = g_ReadyByLevel.find(levelIndex);

	// 판단 2. ready가 g_ReadyByLevel의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (ready != g_ReadyByLevel.end())
	{
		for (const auto& archetype : ready->second)
		{
			if (!archetype.starts_with(KOUKU_FAMILY_ARCHETYPE_PREFIX))
			{
				continue;
			}

			const auto model = std::dynamic_pointer_cast<Engine::CModel>(
				CGameInstance::Get().Clone_Prototype(levelIndex, Get_ModelPrototypeTag(archetype)));

			uint32_t revision = 0u;
			unordered_map<string, KOUKU_SAYDON_ACTION_PRESENTATION> rows;
			ATTACHMENT_GRIPS grips;
			shared_ptr<const string> canonicalSource;

			if (!model || !Load_PresentationBindings(
							  *model,
							  rows,
							  status,
							  revision,
							  grips,
							  sourceRevision,
							  candidate ? &candidate->PresentationJson : nullptr,
							  !candidate,
							  &canonicalSource))
			{
				return fail("Product animation admission preserved the previous cache: " + status);
			}

			staged[archetype] = std::move(rows);
			stagedGrips[archetype] = std::move(grips);
			revisions[archetype] = revision;
			sources[archetype] = std::move(canonicalSource);
		}
	}

	g_ActionPresentationsByArchetype = std::move(staged);
	g_AttachmentGripsByArchetype = std::move(stagedGrips);
	g_BindingSourceRevisions = std::move(revisions);
	g_CanonicalBindingSources = std::move(sources);

	return commitAdmission();
}

// 호출 위치 · CClientReplication::Update(ClientReplication.cpp)
// 저장한 source revision과 run epoch가 지금 요청한 값과 일치하는지 잠금 안에서 확인한다.
bool CLoading_BossKoukuSaydon::Matches_AdmittedRun(
	const uint32_t sourceRevision, const LostArk::Shared::GameplayDataRevision& rowsRevision, const uint32_t runEpoch)
{
	scoped_lock lock{g_KoukuAssetMutex};

	return !g_RunAdmissionFailed && sourceRevision == g_AdmittedSourceRevision && runEpoch == g_AdmittedRunEpoch &&
		   rowsRevision == (g_AdmittedDraft ? g_AdmittedDraft->RowsRevision : LostArk::Shared::GameplayDataRevision{});
}

// 현재 실행에 허용된 초안 제품을 식별 정보에 맞춰 조회한다.
shared_ptr<const Client::KOUKU_SAYDON_DRAFT_PRODUCT> CLoading_BossKoukuSaydon::Get_AdmittedDraftProduct()
{
	scoped_lock lock{g_KoukuAssetMutex};

	return g_AdmittedDraft;
}

// 호출 위치 · CLoading_BossKoukuSaydon::Prepare_DraftProduct
// row에서 key로 지정한 필드를 문자열 형식으로 조회한 뒤 그 값으로 검사를 진행한다.
bool CLoading_BossKoukuSaydon::Collect_CompletePlayResources(
	const vector<string>& patternIds,
	const vector<string>& bundleIds,
	const uint32_t sourceRevision,
	KOUKU_SAYDON_PLAY_RESOURCES& output,
	string& status,
	shared_ptr<const KOUKU_SAYDON_DRAFT_PRODUCT> draft)
{
	try
	{
		if (!sourceRevision || (patternIds.empty() && bundleIds.empty()))
		{
			throw runtime_error("Complete Play requires a pinned, nonempty selection.");
		}

		const auto text = [](const DATA_JSON_VALUE& row, const char* key) -> const string&
		{
			const auto* value = Required(row, key, DATA_JSON_TYPE::STRING);

			// 판단 1. value의 멤버 Get_String에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
			if (!value)
			{
				throw runtime_error(string("Missing dependency identity: ") + key);
			}

			return value->Get_String();
		};
		const auto array = [](const DATA_JSON_VALUE& row, const char* key) -> const auto&
		{
			const auto* value = Required(row, key, DATA_JSON_TYPE::ARRAY);

			// 판단 2. value의 멤버 Get_Array에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (!value || value->Get_Array().size() > 16384u)
			{
				throw runtime_error(string("Invalid dependency array: ") + key);
			}

			return value->Get_Array();
		};
		const auto read = [&](const wchar_t* relative, const char* schema, uint32_t version)
		{
			string data;
			const auto path = CProjectDataRoot::Resolve(relative);

			if (draft)
			{
				if (draft->iSourceRevision != sourceRevision || !draft->RowsRevision.Is_Valid())
				{
					throw runtime_error("Draft dependency identity does not match its selected run.");
				}

				data =
					string_view(schema) == "lostark.encounter-profile" ? draft->EncounterJson : draft->PresentationJson;

				if (data.empty())
				{
					throw runtime_error("Draft dependency document is empty.");
				}

				if (data.size() > 64u * 1024u * 1024u)
				{
					throw runtime_error("Draft dependency document exceeds the 64 MiB limit.");
				}
			}
			else
			{
				error_code error;
				const auto bytes = std::filesystem::file_size(path, error);

				if (error || !bytes || bytes > 64u * 1024u * 1024u)
				{
					throw runtime_error("Missing/oversized Complete Play dependency document: " + path.string());
				}

				ifstream input(path, std::ios::binary);
				data.resize(size_t(bytes));
				input.read(data.data(), std::streamsize(bytes));

				if (!input || input.peek() != std::char_traits<char>::eof())
				{
					throw runtime_error("Complete Play dependency document changed during read: " + path.string());
				}
			}

			DATA_JSON_VALUE root;
			DATA_JSON_PARSE_LIMITS limits;
			string errorText;
			limits.iMaximumBytes = 64u * 1024u * 1024u;
			limits.iMaximumValues = 4'000'000u;
			uint32_t revision = 0u, parsedVersion = 0u;

			if (!CDataJson::Parse(data, root, errorText, limits) || text(root, "schema") != schema ||
				!root.Find("sourceRevision") || !Try_U32(*root.Find("sourceRevision"), UINT32_MAX, revision) ||
				revision != sourceRevision || !root.Find("formatVersion") ||
				!Try_U32(*root.Find("formatVersion"), version, parsedVersion) || parsedVersion != version)
			{
				throw runtime_error(
					"Complete Play dependency document revision/header mismatch: " + path.string() + "; " + errorText);
			}

			return root;
		};
		const auto encounter =
			read(L"Encounters/KoukuSaydon/KoukuSaydonEncounter.json", "lostark.encounter-profile", 4u);
		const auto presentation = read(
			L"Animation/Authored/KoukuSaydon/KoukuSaydon.patternbindings.json",
			"lostark.kouku-saydon-pattern-bindings",
			1u);
		map<string, const DATA_JSON_VALUE*> patterns, visuals, fears, presentationPatterns, bundles;
		const auto index = [&](const DATA_JSON_VALUE& root, const char* field, const char* key, auto& target)
		{
			if (!root.Find(field))
			{
				return;
			}

			for (const auto& row : array(root, field))
			{
				// 판단 3. target의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 같은 키를 다시 넣으려 하면 예외를 전달한다.
				if (!target.emplace(text(row, key), &row).second)
				{
					throw runtime_error("Duplicate Complete Play dependency: " + text(row, key));
				}
			}
		};

		index(encounter, "patterns", "patternId", patterns);
		index(encounter, "bundles", "bundleId", bundles);
		index(presentation, "patterns", "patternId", presentationPatterns);
		index(presentation, "targetedCombatVisuals", "clientVisualId", visuals);
		index(presentation, "fearPresentations", "presentationId", fears);
		set<string> pending(patternIds.begin(), patternIds.end()), visited, v1, worlds, actors;
		set<pair<string, string>> v2;
		bool usesCardMaze = false;
		set<string> selectedVisuals, selectedFears;
		map<string, vector<string>> worldSpawns;
		map<string, set<string>> patternChildren;
		set<string>* currentChildren = nullptr;
		const auto addPattern = [&](const string& id)
		{
			pending.insert(id);

			if (currentChildren)
			{
				currentChildren->insert(id);
			}
		};
		const auto addEffect = [&](const DATA_JSON_VALUE& row)
		{
			if (text(row, "kind") != "EFFECT")
			{
				return;
			}

			const auto& id = text(row, "assetId");
			const auto& kind = text(row, "resourceKind");

			// 판단 4. 빈 ID로는 대상을 지정할 수 없다. 호출자에게 예외를 전달한다.
			if (id.empty())
			{
				throw runtime_error("Empty Complete Play Effect ID.");
			}

			if (kind == "V1_EFFECT" || kind == "V1_ELEMENT")
			{
				v1.insert(id);
			}
			else if (kind == "GROUP" || kind == "LEAF")
			{
				v2.emplace(kind, id);
			}
			else
			{
				throw runtime_error("Unsupported Complete Play Effect kind: " + kind);
			}
		};

		for (const auto& id : bundleIds)
		{
			const auto found = bundles.find(id);

			// 판단 5. bundles의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 호출자에게 예외로 전달한다.
			if (found == bundles.end())
			{
				throw runtime_error("Missing Complete Play Bundle: " + id);
			}

			for (const auto& member : array(*found->second, "members"))
			{
				pending.insert(text(member, "patternId"));
			}
		}

		// Traverse only typed Product identity fields. This includes all branches
		// and every future row, without filtering against stage time or duration.
		function<void(const DATA_JSON_VALUE&)> dependencies;
		dependencies = [&](const DATA_JSON_VALUE& value)
		{
			// 판단 6. value의 JSON 태그를 검사한 뒤 Get_Array로 값을 읽는다.
			if (value.Is_Array())
			{
				for (const auto& child : value.Get_Array())
				{
					dependencies(child);
				}

				return;
			}

			if (!value.Is_Object())
			{
				return;
			}

			for (const auto& [key, child] : value.Get_Object())
			{
				if (key == "patternId" || key == "clonePatternId")
				{
					if (child.Is_String() && !child.Get_String().empty())
					{
						addPattern(child.Get_String());
					}
				}
				else if (key == "patternIds" || key == "directionPatternIds")
				{
					// 판단 7. 뒤의 JSON 접근은 배열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
					if (!child.Is_Array())
					{
						throw runtime_error("Invalid child pattern dependency array.");
					}

					// 판단 8. child.Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
					for (const auto& id : child.Get_Array())
					{
						if (!id.Is_String() || id.Get_String().empty())
						{
							throw runtime_error("Invalid child pattern identity.");
						}

						addPattern(id.Get_String());
					}
				}
				else if (
					key == "sequenceInstanceId" || key == "worldSequenceInstanceId" || key == "targetWorldInstanceId" ||
					key == "motionInstanceId")
				{
					if (child.Is_String() && !child.Get_String().empty())
					{
						worlds.insert(child.Get_String());
					}
				}
				else if (
					key == "fixedVisualId" || key == "trackingVisualId" || key == "clientVisualId" ||
					key == "selectedEffectVisualId")
				{
					if (child.Is_String() && !child.Get_String().empty())
					{
						selectedVisuals.insert(child.Get_String());
					}
				}
				else if (key == "visualIds")
				{
					if (!child.Is_Array())
					{
						throw runtime_error("Invalid targeted visual dependencies.");
					}

					for (const auto& id : child.Get_Array())
					{
						if (!id.Is_String())
						{
							throw runtime_error("Invalid targeted visual identity.");
						}

						selectedVisuals.insert(id.Get_String());
					}
				}
				else if (key == "presentationId")
				{
					if (child.Is_String() && !child.Get_String().empty())
					{
						selectedFears.insert(child.Get_String());
					}
				}

				dependencies(child);
			}
		};

		while (!pending.empty())
		{
			const auto id = *pending.begin();
			pending.erase(pending.begin());

			if (!visited.insert(id).second)
			{
				continue;
			}

			if (visited.size() > 4096u)
			{
				throw runtime_error("Complete Play pattern closure exceeds its bounded capacity.");
			}

			const auto source = patterns.find(id), visual = presentationPatterns.find(id);

			// 판단 9. patterns의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
			if (source == patterns.end() || visual == presentationPatterns.end())
			{
				throw runtime_error("Missing published Complete Play child pattern: " + id);
			}

			currentChildren = &patternChildren[id];
			dependencies(*source->second);

			if (source->second->Find("mechanicTriggers"))
			{
				for (const auto& trigger : array(*source->second, "mechanicTriggers"))
				{
					usesCardMaze |= text(trigger, "kind").starts_with("CARD_MAZE_");
				}
			}

			// These published Encounter rows create WORLD owners. Recursive
			// motionInstanceId/APPLY_TARGET dependencies only prepare resources.
			if (source->second->Find("worldSequences"))
			{
				for (const auto& row : array(*source->second, "worldSequences"))
				{
					worldSpawns[id].push_back(text(row, "sequenceInstanceId"));
				}
			}

			const auto actor = CKoukuSaydonCompositionDocument::Resolve_BossArchetypeId(
				text(*source->second, "targetBossPlacementId"));

			if (actor.empty())
			{
				throw runtime_error("Missing Complete Play boss identity: " + id);
			}

			actors.emplace(actor);

			for (const auto& row : array(*visual->second, "presentationOccurrences"))
			{
				addEffect(row);
				dependencies(row);
			}
		}

		currentChildren = nullptr;
		vector<vector<string>> spawnGroups;
		const auto appendSpawnClosure = [&](const string& root, vector<string>& group)
		{
			set<string> queued{root}, seen;

			while (!queued.empty())
			{
				const auto id = *queued.begin();
				queued.erase(queued.begin());

				if (!seen.insert(id).second)
				{
					continue;
				}

				const auto spawns = worldSpawns.find(id);

				if (spawns != worldSpawns.end())
				{
					if (group.size() + spawns->second.size() > 16384u)
					{
						throw runtime_error("Complete Play WORLD spawn reservation exceeds its bounded capacity.");
					}

					group.insert(group.end(), spawns->second.begin(), spawns->second.end());
				}

				const auto children = patternChildren.find(id);

				if (children != patternChildren.end())
				{
					queued.insert(children->second.begin(), children->second.end());
				}
			}
		};

		// Whole-raid roots run sequentially: reserve their maximum in the Level,
		// not their sum. A root's reachable branches are conservatively combined.
		// 판단 10. spawnGroups에 넣을 값은 visited의 각 항목에서 가져온다.
		for (const auto& id : visited)
		{
			vector<string> group;

			appendSpawnClosure(id, group);

			if (!group.empty())
			{
				spawnGroups.push_back(std::move(group));
			}
		}

		for (const auto& [id, bundle] : bundles)
		{
			const auto& members = array(*bundle, "members");

			if (!std::all_of(
					members.begin(),
					members.end(),
					[&](const auto& member)
					{
						return visited.contains(text(member, "patternId"));
					}))
			{
				continue;
			}

			vector<string> group;

			// Two members may name the same pattern and still own distinct props.
			for (const auto& member : members)
			{
				appendSpawnClosure(text(member, "patternId"), group);
			}

			if (!group.empty())
			{
				spawnGroups.push_back(std::move(group));
			}
		}

		for (const auto& id : selectedVisuals)
		{
			const auto found = visuals.find(id);

			if (found == visuals.end())
			{
				throw runtime_error("Missing Complete Play combat visual: " + id);
			}

			for (const auto& row : array(*found->second, "resources"))
			{
				addEffect(row);
			}

			if (const auto* contact = found->second->Find("contactEffectAssetId");
				contact && contact->Is_String() && !contact->Get_String().empty())
			{
				v1.insert(contact->Get_String());
			}
		}

		for (const auto& id : selectedFears)
		{
			const auto found = fears.find(id);

			if (found == fears.end())
			{
				throw runtime_error("Missing Complete Play Fear presentation: " + id);
			}

			if (const auto* effect = found->second->Find("effectResource"); effect && !effect->Is_Null())
			{
				addEffect(*effect);
			}
		}

		// The same shared state presentations used by Release prewarm are selected
		// by authoritative card/ball state rather than a named occurrence.
		for (const char* symbol : {"heart", "spade", "clober", "dia"})
		{
			for (const char* color : {"red", "black"})
			{
				v2.emplace("GROUP", string("boss.kouku.card.") + symbol + "." + color);
			}
		}

		for (const char* color : {"red", "blue", "yellow"})
		{
			v2.emplace("LEAF", string("boss.kouku.ball.smoke.") + color + "_1");
		}

		if (usesCardMaze)
		{
			for (const char* suit : {"heart", "spade", "club", "diamond"})
			{
				for (const char* kind : {"mark", "exit"})
				{
					v2.emplace("GROUP", string("cardmaze.") + kind + "." + suit);
				}
			}
		}

		KOUKU_SAYDON_PLAY_RESOURCES staged;
		staged.bUsesCardMaze = usesCardMaze;
		staged.PatternIds.assign(visited.begin(), visited.end());
		staged.V1EffectIds.assign(v1.begin(), v1.end());
		staged.V2Effects.assign(v2.begin(), v2.end());
		staged.WorldInstanceIds.assign(worlds.begin(), worlds.end());
		staged.BossArchetypeIds.assign(actors.begin(), actors.end());
		staged.WorldSpawnGroups = std::move(spawnGroups);
		output = std::move(staged);
		status = "Complete Play dependency closure collected.";
		return true;
	}
	catch (const exception& error)
	{
		status = error.what();
		return false;
	}
}

bool_t CLoading_BossKoukuSaydon::Reload_ProductBindings(
	uint32_t levelIndex, uint32_t expectedSourceRevision, string& status)
{
	return Admit_RunProduct(levelIndex, expectedSourceRevision, {}, 0u, status);
}

NS_END
