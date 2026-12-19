#include "Loading_BossValtanAnimationBinding.h"
#include "../../Build/Tool_Defines.h"
#include "Loading_EffectCatalog.h"
#include "DataJson.h"
#include "EncounterPatternReference.h"
#include "ProjectDataRoot.h"
#include "ValtanPatternEffectCueDocument.h"
#include "ValtanPatternFlowDocument.h"
#include "ValtanPatternTree.h"

/* ValtanPatternEffectCueDocument.cpp also owns a Product-prewarm entry point.
   The canonical graph loader exercised here calls Load_Source and never opens
   the runtime Effect catalog, but the standalone Debug linker still retains
   the unused function body. Keep this one harness-only symbol fail-closed; it
   is not an Effect catalog substitute and is never called by this test. */
// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실제 이펙트 자료에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
NS_BEGIN(Client)
bool_t CEffectCatalog::Contains(const string&)
{
	throw runtime_error("canonical graph harness unexpectedly entered Effect catalog prewarm");
}
NS_END

// 문서 Append가 조회하는 명시적 CPU fixture만 허용한다. 실제 브라우저 접근은 계속 거절한다.
shared_ptr<const Client::EFFECT_DOCUMENT_DESC> Find_BossEditorEffectFixture(const string& assetId);
// 호출자에게 돌려주는 결과는 fixture이다.
NS_BEGIN(Client)
shared_ptr<const Client::EFFECT_DOCUMENT_DESC> CEffectCatalog::Find(const string& assetId)
{
	if (auto fixture = Find_BossEditorEffectFixture(assetId))
	{
		return fixture;
	}

	throw runtime_error("editor harness unexpectedly entered Effect browser lookup");
}

// 격리된 편집 계약 검사를 위한 대역이다. 제품 코드가 실제 이펙트 자료에 접근하려고 이 함수를 부르면 예외로 경계 위반을 드러낸다.
const string& CEffectCatalog::Get_Status()
{
	throw runtime_error("editor harness unexpectedly entered Effect browser status");
}
NS_END

NS_BEGIN(ValtanCanonicalGraphTestsDetail)
using namespace Client;

constexpr const char* REQUESTED_PRODUCT_PATTERN_IDS[] = {
	"VALTAN_HIGH_JUMP",
	"VALTAN_SIX_PIZZA_106",
	"VALTAN_WARP",
	"VALTAN_TRASH",
	"VALTAN_CATCH_BREATH",
	"VALTAN_STRUGGLING",
	"VALTAN_DASH_CHARGE",
	"VALTAN_GROUND_ROAR",
	"VALTAN_TRIPLE_COUNTER",
	"VALTAN_STAGGER_SLOT",
	"VALTAN_GROGGY_FOLLOWUP",
	"VALTAN_BIND_SLOT",
	"VALTAN_SILENCE_SLOT",
};
constexpr const char* REQUESTED_REFERENCE_ONLY_PATTERN_IDS[] = {
	"VALTAN_MAGIC_ORB_STAGGER_76",
	"VALTAN_FOUR_PILLARS_105",
};

// 대표 호출 위치 · Append_Patterns
// 호출자가 준 조건이 실패하면 검사 위치의 설명을 붙여 예외로 알린다.
static void Require(const bool_t bCondition, const char* const pMessage)
{
	if (!bCondition)
	{
		throw runtime_error(pMessage);
	}
}

// 호출 위치 · Run_ValtanCanonicalGraphContractTests
// 검사 조건 중 CValtanPatternAnimationBindingDocument::Parse_Text( BindingText, Bindings, Status)가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyStageClockEffectCueCanCoexistWithAnimation()
{
	string Status;
	CEncounterPatternReference Encounter;

	Require(
		Encounter.Load(
			CProjectDataRoot::Resolve(filesystem::path(L"Encounters") / L"Valtan" / L"ValtanEncounter.json"),
			Status),
		("stage-clock fixture could not load Encounter: " + Status).c_str());

	const filesystem::path BindingPath = CValtanPatternAnimationBindingDocument::Resolve_Path("Valtan");
	ifstream BindingInput(BindingPath, ios::binary);

	Require(static_cast<bool_t>(BindingInput), "stage-clock fixture could not open animation bindings");

	const string BindingText{istreambuf_iterator<char>(BindingInput), istreambuf_iterator<char>()};
	BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT Bindings;

	Require(
		CValtanPatternAnimationBindingDocument::Parse_Text(BindingText, Bindings, Status),
		("stage-clock fixture could not parse animation bindings: " + Status).c_str());

	const ENCOUNTER_PATTERN_REFERENCE* pPattern = nullptr;
	const ENCOUNTER_STAGE_REFERENCE* pStage = nullptr;

	for (const ENCOUNTER_PATTERN_REFERENCE& Pattern : Encounter.Get_Patterns())
	{
		// 판단 1. 단계의 애니메이션 바인딩과 단계 시계를 쓰는 이펙트 큐를 함께 찾아, 클립 재생이 있어도 단계 기준 큐가 유효하게 남는 경우를 검증한다.
		for (const ENCOUNTER_STAGE_REFERENCE& Stage : Pattern.stages)
		{
			const auto Binding =
				ranges::find(Bindings.Bindings, Stage.actionId, &Client::BOSS_PATTERN_ANIMATION_BINDING::strActionId);

			if (Bindings.Bindings.end() != Binding && !Binding->bSuppressAnimation && !Binding->Clips.empty() &&
				Stage.iDurationMs > 1u)
			{
				pPattern = &Pattern;
				pStage = &Stage;
				break;
			}
		}

		if (nullptr != pStage)
		{
			break;
		}
	}

	Require(nullptr != pPattern && nullptr != pStage, "stage-clock fixture found no animated Encounter Stage");

	const auto BuildCue = [&](const uint32_t iStageOffsetMs,
							  const string_view strStopPolicy,
							  const string_view strRepeatPolicy,
							  const bool_t bAddClipOccurrence)
	{
		ostringstream Json;
		Json
			<< R"json({"schema":"lostark.valtan-pattern-effect-cues","formatVersion":4,"ownerArchetypeId":"BOSS_VALTAN","cues":[{"bindingId":"cue.valtan.test.stage-clock-animated","occurrenceId":"cue.valtan.test.stage-clock-animated.occurrence.01","patternId":")json"
			<< pPattern->patternId << R"json(","stageId":")json" << pStage->stageId << R"json(","actionId":")json"
			<< pStage->actionId << R"json(","timingBasis":"STAGE_CLOCK","stageOffsetMs":)json" << iStageOffsetMs
			<< R"json(,"effectAssetId":"effect.valtan.test.stage-clock","anchorSlotId":"root","followPolicy":"follow","stopPolicy":")json"
			<< strStopPolicy << R"json(","repeatPolicy":")json" << strRepeatPolicy << '"';

		if (bAddClipOccurrence)
		{
			Json << R"json(,"clipOccurrenceId":"forbidden.clip.identity")json";
		}

		Json
			<< R"json(,"localTransform":{"position":[0,0,0],"rotationDegrees":[0,0,0],"scale":[1,1,1]},"scalePolicy":{"kind":"OWNER_RELATIVE"}}]})json";
		return Json.str();
	};

	const uint32_t iValidOffsetMs = pStage->iDurationMs - 1u;
	VALTAN_PATTERN_EFFECT_CUE_DOCUMENT Parsed;

	Require(
		CValtanPatternEffectCueDocument::Parse_Text(
			BuildCue(iValidOffsetMs, "natural", "once", false),
			Encounter,
			Bindings,
			Parsed,
			Status) &&
			1u == Parsed.Cues.size() && Parsed.Cues.front().bUsesStageClock &&
			Parsed.Cues.front().strClipOccurrenceId.empty() && iValidOffsetMs == Parsed.Cues.front().iStartMs,
		("animated Stage rejected an independent stage-clock cue: " + Status).c_str());

	VALTAN_PATTERN_EFFECT_CUE_DOCUMENT Preserved = Parsed;

	Require(
		!CValtanPatternEffectCueDocument::Parse_Text(
			BuildCue(pStage->iDurationMs, "natural", "once", false),
			Encounter,
			Bindings,
			Preserved,
			Status) &&
			1u == Preserved.Cues.size() && iValidOffsetMs == Preserved.Cues.front().iStartMs,
		"stage-clock cue at the Stage end did not fail transactionally");
	Require(
		!CValtanPatternEffectCueDocument::Parse_Text(
			BuildCue(iValidOffsetMs, "cue_end", "once", false),
			Encounter,
			Bindings,
			Preserved,
			Status) &&
			!CValtanPatternEffectCueDocument::Parse_Text(
				BuildCue(iValidOffsetMs, "natural", "each_loop", false),
				Encounter,
				Bindings,
				Preserved,
				Status),
		"stage-clock cue admitted a non-natural or repeating policy");
	Require(
		!CValtanPatternEffectCueDocument::Parse_Text(
			BuildCue(iValidOffsetMs, "natural", "once", true),
			Encounter,
			Bindings,
			Preserved,
			Status),
		"stage-clock cue admitted a clip occurrence identity");
}

// 호출 위치 · VerifyCanonicalGraphInventoryAndFlow (Source에 View.Gimmicks 전달)
// 검사 조건 중 !Pattern.strPatternId.empty()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void Append_Patterns(
	const vector<VALTAN_PATTERN_VIEW>& Source, map<string, const VALTAN_PATTERN_VIEW*, less<>>& Out)
{
	for (const VALTAN_PATTERN_VIEW& Pattern : Source)
	{
		Require(!Pattern.strPatternId.empty(), "canonical graph contains an empty pattern ID");
		Require(Out.emplace(Pattern.strPatternId, &Pattern).second, "canonical graph contains a duplicate pattern ID");
	}
}

// 호출 위치 · VerifyCanonicalGraphInventoryAndFlow (PatternIds에 Inventory.CorePatternIds 전달)
// 검사 조건 중 std::find( OutAdmitted.begin(), OutAdmitted.end(), PatternId) == OutAdmitted.end()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void Append_InventoryGroup(
	const char* const pLabel,
	const vector<string>& PatternIds,
	const map<string, const VALTAN_PATTERN_VIEW*, less<>>& Patterns,
	vector<string>& OutAdmitted)
{
	cout << "  " << pLabel << "(" << PatternIds.size() << "):";

	for (const string& PatternId : PatternIds)
	{
		Require(Patterns.contains(PatternId), "Complete Play inventory references an unknown pattern");
		Require(
			std::find(OutAdmitted.begin(), OutAdmitted.end(), PatternId) == OutAdmitted.end(),
			"Complete Play inventory contains a duplicate pattern");
		OutAdmitted.push_back(PatternId);
		cout << ' ' << PatternId;
	}

	cout << '\n';
}

// ValtanCanonicalGraphContractTests.cpp의 ReadSixPizzaElement에서 fStartDelaySeconds 필드에 값을 기록한다.
// 검사 코드의 Read_SixPizzaElement, VerifySixPizzaArenaTargetFollowRoot에서 같은 값으로 묶이는 fStartDelaySeconds, LocalTransform를 이 형식으로 전달한다.
struct SIX_PIZZA_ELEMENT_EVIDENCE final
{
	f32_t fStartDelaySeconds = 0.f;
	EFFECT_TRANSFORM_DESC LocalTransform{};
};

// 호출 위치 · Read_JsonFloat3, Read_SixPizzaElement. 검사 조건 중 nullptr != pValue && pValue->Get_Type() == eType가 참인지 확인해 이 경로의 회귀를 검출한다.
static const DATA_JSON_VALUE& RequireJsonField(
	const DATA_JSON_VALUE& Parent, const char* const pKey, const DATA_JSON_TYPE eType)
{
	const DATA_JSON_VALUE* const pValue = Parent.Find(pKey);

	Require(
		nullptr != pValue && pValue->Get_Type() == eType,
		(string("six-pizza Effect source field is invalid: ") + pKey).c_str());

	return *pValue;
}

// 호출 위치 · Read_SixPizzaElement
// 검사 조건 중 3u == Value.Get_Array().size()가 참인지 확인해 이 경로의 회귀를 검출한다.
static float3_t Read_JsonFloat3(const DATA_JSON_VALUE& Parent, const char* const pKey)
{
	const DATA_JSON_VALUE& Value = RequireJsonField(Parent, pKey, DATA_JSON_TYPE::ARRAY);

	Require(3u == Value.Get_Array().size(), "six-pizza Effect source vector does not contain three values");
	float3_t Out{};
	f32_t* const pComponents[3]{&Out.x, &Out.y, &Out.z};

	for (size_t i = 0u; i < 3u; ++i)
	{
		const DATA_JSON_VALUE& Component = Value.Get_Array()[i];

		Require(
			Component.Is_Number() && std::isfinite(Component.Get_Number()),
			"six-pizza Effect source vector contains a non-finite value");
		*pComponents[i] = static_cast<f32_t>(Component.Get_Number());
	}

	return Out;
}

// 호출 위치 · VerifySixPizzaArenaTargetFollowRoot (반환값을 Landing에 저장)
// 검사 조건 중 Elements.Get_Array().end() != Found가 참인지 확인해 이 경로의 회귀를 검출한다.
static SIX_PIZZA_ELEMENT_EVIDENCE Read_SixPizzaElement(const DATA_JSON_VALUE& Root, const string_view ElementId)
{
	const DATA_JSON_VALUE& Elements = RequireJsonField(Root, "elements", DATA_JSON_TYPE::ARRAY);
	const auto Found = std::find_if(
		Elements.Get_Array().begin(),
		Elements.Get_Array().end(),
		[ElementId](const DATA_JSON_VALUE& Element)
		{
			const DATA_JSON_VALUE* const pId = Element.Find("id");

			return nullptr != pId && pId->Is_String() && pId->Get_String() == ElementId;
		});

	Require(
		Elements.Get_Array().end() != Found,
		(string("six-pizza composite lost element: ") + string(ElementId)).c_str());

	const DATA_JSON_VALUE& Attachment = RequireJsonField(*Found, "actionCueAttachment", DATA_JSON_TYPE::OBJECT);
	const DATA_JSON_VALUE& AttachmentEnabled = RequireJsonField(Attachment, "enabled", DATA_JSON_TYPE::BOOLEAN);
	const DATA_JSON_VALUE& Inheritance = RequireJsonField(*Found, "transformInheritance", DATA_JSON_TYPE::OBJECT);
	const DATA_JSON_VALUE& InheritanceEnabled = RequireJsonField(Inheritance, "enabled", DATA_JSON_TYPE::BOOLEAN);

	Require(
		!AttachmentEnabled.Get_Boolean() && !InheritanceEnabled.Get_Boolean(),
		"six-pizza composite element escaped its shared cue root");

	const DATA_JSON_VALUE& Detail = RequireJsonField(*Found, "detail", DATA_JSON_TYPE::OBJECT);
	const DATA_JSON_VALUE& Timing = RequireJsonField(Detail, "timing", DATA_JSON_TYPE::OBJECT);
	const DATA_JSON_VALUE& Delay = RequireJsonField(Timing, "startDelaySeconds", DATA_JSON_TYPE::NUMBER);

	Require(
		std::isfinite(Delay.Get_Number()) && Delay.Get_Number() >= 0.0,
		"six-pizza composite element delay is invalid");

	const DATA_JSON_VALUE& Transform = RequireJsonField(Detail, "transform", DATA_JSON_TYPE::OBJECT);

	SIX_PIZZA_ELEMENT_EVIDENCE Out;
	Out.fStartDelaySeconds = static_cast<f32_t>(Delay.Get_Number());
	Out.LocalTransform.vPosition = Read_JsonFloat3(Transform, "position");
	Out.LocalTransform.vRotationDegrees = Read_JsonFloat3(Transform, "rotationDegrees");
	Out.LocalTransform.vScale = Read_JsonFloat3(Transform, "scale");

	return Out;
}

// 호출 위치 · VerifySixPizzaArenaTargetFollowRoot
// 검사 조건 중 Elements.Get_Array().end() != Found가 참인지 확인해 이 경로의 회귀를 검출한다.
static bool_t Read_SixPizzaParticleLocalSpace(const DATA_JSON_VALUE& Root, const string_view ElementId)
{
	const DATA_JSON_VALUE& Elements = RequireJsonField(Root, "elements", DATA_JSON_TYPE::ARRAY);
	const auto Found = std::find_if(
		Elements.Get_Array().begin(),
		Elements.Get_Array().end(),
		[ElementId](const DATA_JSON_VALUE& Element)
		{
			const DATA_JSON_VALUE* const pId = Element.Find("id");

			return nullptr != pId && pId->Is_String() && pId->Get_String() == ElementId;
		});

	Require(
		Elements.Get_Array().end() != Found,
		(string("six-pizza composite lost static sector: ") + string(ElementId)).c_str());

	const DATA_JSON_VALUE& Detail = RequireJsonField(*Found, "detail", DATA_JSON_TYPE::OBJECT);
	const DATA_JSON_VALUE& Particle = RequireJsonField(Detail, "particle", DATA_JSON_TYPE::OBJECT);

	return RequireJsonField(Particle, "localSpace", DATA_JSON_TYPE::BOOLEAN).Get_Boolean();
}

// 호출 위치 · VerifySixPizzaArenaTargetFollowRoot
// 두 행렬의 대응 원소가 부동소수점 허용 오차 안에 있는지 확인한다.
static bool_t MatrixNearlyEquals(const float4x4_t& Left, const float4x4_t& Right, const f32_t fTolerance = 0.0001f)
{
	const f32_t* const pLeft = &Left._11;
	const f32_t* const pRight = &Right._11;

	for (size_t i = 0u; i < 16u; ++i)
	{
		if (!std::isfinite(pLeft[i]) || !std::isfinite(pRight[i]) || std::abs(pLeft[i] - pRight[i]) > fTolerance)
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · VerifySixPizzaArenaTargetFollowRoot (Local에 Landing.LocalTransform 전달)
// 호출자에게 돌려주는 결과는 Out이다.
static float4x4_t ComposeElementWorld(const EFFECT_TRANSFORM_DESC& Local, const float4x4_t& CueRoot)
{
	float4x4_t Out{};
	DirectX::XMStoreFloat4x4(
		&Out,
		DirectX::XMMatrixScaling(Local.vScale.x, Local.vScale.y, Local.vScale.z) *
			DirectX::XMMatrixRotationRollPitchYaw(
				DirectX::XMConvertToRadians(Local.vRotationDegrees.x),
				DirectX::XMConvertToRadians(Local.vRotationDegrees.y),
				DirectX::XMConvertToRadians(Local.vRotationDegrees.z)) *
			DirectX::XMMatrixTranslation(Local.vPosition.x, Local.vPosition.y, Local.vPosition.z) *
			DirectX::XMLoadFloat4x4(&CueRoot));

	return Out;
}

// 호출 위치 · Run_ValtanCanonicalGraphContractTests
// 검사 조건 중 nullptr == pCompositeCue가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifySixPizzaArenaTargetFollowRoot()
{
	VALTAN_PATTERN_TREE_VIEW View;
	string Status;

	if (!CValtanPatternTree::Load(View, Status))
	{
		throw runtime_error(Status);
	}

	const auto FindPattern = [&View]() -> const VALTAN_PATTERN_VIEW*
	{
		for (const auto* const pRows : {&View.Gimmicks, &View.Rotation})
		{
			const auto Found = ranges::find(*pRows, "VALTAN_SIX_PIZZA_106", &Client::VALTAN_PATTERN_VIEW::strPatternId);

			if (pRows->end() != Found)
			{
				return &*Found;
			}
		}

		return nullptr;
	};
	const VALTAN_PATTERN_VIEW* const pPizza = FindPattern();

	Require(
		nullptr != pPizza && pPizza->ServerMotion.has_value() &&
			pPizza->strTargetPolicy == "LOCK_RANDOM_ALIVE_ON_START" &&
			pPizza->strAimPolicy == "TRACK_TARGET_EACH_TICK" && pPizza->ServerMotion->strKind == "LEAP_TO_ANCHOR" &&
			pPizza->ServerMotion->bMoveToAnchorBeforeTakeoff,
		"six-pizza canonical pattern lost its locked-target tick-facing authority");

	const VALTAN_PRODUCT_EFFECT_CUE_VIEW* pCompositeCue = nullptr;

	// 판단 1. 피자 패턴의 각 단계에 붙은 큐를 찾아야 표적을 따라가는 원점 설정이 실제 단계에 보존됐는지 대조할 수 있다.
	for (const VALTAN_STAGE_VIEW& Stage : pPizza->Stages)
	{
		for (const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue : Stage.ProductCues)
		{
			if (Cue.strEffectAssetId != "effect.valtan.project-tuned.sequence.six-pizza-106")
			{
				continue;
			}

			Require(nullptr == pCompositeCue, "six-pizza composite Effect is invoked more than once");
			pCompositeCue = &Cue;
		}
	}

	Require(
		nullptr != pCompositeCue && pCompositeCue->strAnchorSlotId == "arena.center.target-follow" &&
			pCompositeCue->eFollowPolicy == EFFECT_FOLLOW_POLICY::FOLLOW &&
			pCompositeCue->eScalePolicy == VALTAN_PATTERN_EFFECT_SCALE_POLICY::GAMEPLAY_FOOTPRINT &&
			pCompositeCue->vWorldScale.x == 1.5f && pCompositeCue->vWorldScale.y == 1.5f &&
			pCompositeCue->vWorldScale.z == 1.5f && pCompositeCue->LocalTransform.vPosition.x == 0.f &&
			pCompositeCue->LocalTransform.vPosition.y == 0.f && pCompositeCue->LocalTransform.vPosition.z == 0.f &&
			pCompositeCue->LocalTransform.vRotationDegrees.x == 0.f &&
			pCompositeCue->LocalTransform.vRotationDegrees.y == 0.f &&
			pCompositeCue->LocalTransform.vRotationDegrees.z == 0.f && pCompositeCue->LocalTransform.vScale.x == 1.f &&
			pCompositeCue->LocalTransform.vScale.y == 1.f && pCompositeCue->LocalTransform.vScale.z == 1.f,
		"six-pizza composite cue did not retain its center target-follow root");

	const float3_t ArenaCenter{
		pPizza->ServerMotion->LandingPosition[0],
		pPizza->ServerMotion->LandingPosition[1],
		pPizza->ServerMotion->LandingPosition[2]};
	const float3_t FirstTickTarget{ArenaCenter.x + 12.f, ArenaCenter.y, ArenaCenter.z - 7.f};
	const float3_t SecondTickTarget{ArenaCenter.x - 5.f, ArenaCenter.y, ArenaCenter.z + 16.f};
	const auto TargetYaw = [&ArenaCenter](const float3_t& Target)
	{
		return std::atan2(Target.x - ArenaCenter.x, Target.z - ArenaCenter.z) * (180.f / 3.14159265358979323846f);
	};
	const f32_t fFirstTickYawDegrees = TargetYaw(FirstTickTarget);
	const f32_t fSecondTickYawDegrees = TargetYaw(SecondTickTarget);
	float4x4_t FirstTickAnchor{};

	Require(
		CValtanPatternEffectCueDocument::Try_BuildArenaCenterAnchor(
			pCompositeCue->strAnchorSlotId,
			ArenaCenter,
			fFirstTickYawDegrees,
			FirstTickAnchor),
		"runtime rejected the first admitted six-pizza target-follow yaw");
	float4x4_t SecondTickAnchor{};

	Require(
		CValtanPatternEffectCueDocument::Try_BuildArenaCenterAnchor(
			pCompositeCue->strAnchorSlotId,
			ArenaCenter,
			fSecondTickYawDegrees,
			SecondTickAnchor),
		"runtime rejected the second admitted six-pizza target-follow yaw");

	const f32_t fSecondRootYawDegrees =
		std::atan2(SecondTickAnchor._31, SecondTickAnchor._33) * (180.f / 3.14159265358979323846f);

	Require(
		std::abs(std::remainder(fSecondRootYawDegrees - fSecondTickYawDegrees, 360.f)) < 0.001f &&
			abs(SecondTickAnchor._41 - ArenaCenter.x) < 0.0001f &&
			abs(SecondTickAnchor._42 - ArenaCenter.y) < 0.0001f &&
			abs(SecondTickAnchor._43 - ArenaCenter.z) < 0.0001f &&
			!MatrixNearlyEquals(FirstTickAnchor, SecondTickAnchor),
		"arena.center.target-follow did not rotate at the fixed center on tick two");

	float4x4_t Preserved = SecondTickAnchor;
	const float4x4_t Baseline = Preserved;

	Require(
		!CValtanPatternEffectCueDocument::Try_BuildArenaCenterAnchor(
			"arena.center.unknown",
			ArenaCenter,
			fSecondTickYawDegrees,
			Preserved) &&
			MatrixNearlyEquals(Preserved, Baseline, 0.f) &&
			!CValtanPatternEffectCueDocument::Try_BuildArenaCenterAnchor(
				"arena.center.target-follow",
				ArenaCenter,
				(numeric_limits<f32_t>::quiet_NaN)(),
				Preserved) &&
			MatrixNearlyEquals(Preserved, Baseline, 0.f),
		"invalid target-follow yaw replaced the previously admitted root matrix");

	const filesystem::path EffectPath = CProjectDataRoot::Resolve(
		filesystem::path(L"Effects") / L"Authored" / L"effect.valtan.project-tuned.sequence.six-pizza-106.effect.json");
	ifstream EffectInput(EffectPath, ios::binary);

	Require(static_cast<bool_t>(EffectInput), "six-pizza composite authored Effect source is missing");

	const string EffectText{istreambuf_iterator<char>(EffectInput), istreambuf_iterator<char>()};
	DATA_JSON_VALUE EffectRoot;

	Require(
		CDataJson::Parse(EffectText, EffectRoot, Status),
		"six-pizza composite authored Effect source is malformed");

	const SIX_PIZZA_ELEMENT_EVIDENCE Landing =
		Read_SixPizzaElement(EffectRoot, "authored.copy.requested.20260827.terrain-3.landing.01.1");
	const SIX_PIZZA_ELEMENT_EVIDENCE Sector =
		Read_SixPizzaElement(EffectRoot, "requested.20260827.six-pizza.sector.yellow-05");
	const SIX_PIZZA_ELEMENT_EVIDENCE MirroredSector =
		Read_SixPizzaElement(EffectRoot, "authored.copy.authored.copy.authored.copy.sprite_particle_8.1.1.1");
	const SIX_PIZZA_ELEMENT_EVIDENCE LateSector = Read_SixPizzaElement(
		EffectRoot,
		"authored.copy.authored.copy.authored.copy.authored.copy."
		"sprite_particle_8.1.1.1.1");
	const SIX_PIZZA_ELEMENT_EVIDENCE RedRoarOverlay =
		Read_SixPizzaElement(EffectRoot, "requested.20260827.six-pizza.sector.red-roar-overlay");
	const SIX_PIZZA_ELEMENT_EVIDENCE Finale =
		Read_SixPizzaElement(EffectRoot, "authored.copy.authored.copy.whirlwind.mesh.10.cyan.phase000.2.1");

	Require(
		Landing.fStartDelaySeconds > 5.f && Sector.fStartDelaySeconds > Landing.fStartDelaySeconds &&
			MirroredSector.fStartDelaySeconds == Sector.fStartDelaySeconds &&
			std::abs(RedRoarOverlay.fStartDelaySeconds - 19.5f) < 0.001f &&
			RedRoarOverlay.fStartDelaySeconds > Sector.fStartDelaySeconds &&
			LateSector.fStartDelaySeconds > RedRoarOverlay.fStartDelaySeconds &&
			Finale.fStartDelaySeconds > LateSector.fStartDelaySeconds,
		"six-pizza composite no longer contains ordered late-root elements");
	Require(
		Read_SixPizzaParticleLocalSpace(EffectRoot, "requested.20260827.six-pizza.sector.yellow-05") &&
			Read_SixPizzaParticleLocalSpace(
				EffectRoot,
				"authored.copy.authored.copy.authored.copy.sprite_particle_8.1.1.1") &&
			Read_SixPizzaParticleLocalSpace(
				EffectRoot,
				"authored.copy.authored.copy.authored.copy.authored.copy."
				"sprite_particle_8.1.1.1.1"),
		"all three static six-pizza sectors must inherit the mutable root");

	// 검사 코드의 VerifySixPizzaArenaTargetFollowRoot에서 같은 값으로 묶이는 iWorldRootHandle, CueRoot를 이 형식으로 전달한다.
	struct ROOT_TICK_EVIDENCE final
	{
		uint64_t iWorldRootHandle = 0u;
		float4x4_t CueRoot{};
	};
	const auto BuildCueRoot = [pCompositeCue](const float4x4_t& Anchor)
	{
		float4x4_t Root{};
		DirectX::XMStoreFloat4x4(
			&Root,
			DirectX::XMMatrixScaling(
				pCompositeCue->vWorldScale.x,
				pCompositeCue->vWorldScale.y,
				pCompositeCue->vWorldScale.z) *
				DirectX::XMLoadFloat4x4(&Anchor));
		return Root;
	};
	constexpr uint64_t SHARED_WORLD_ROOT_HANDLE = 77u;
	const ROOT_TICK_EVIDENCE FirstTickRoot{SHARED_WORLD_ROOT_HANDLE, BuildCueRoot(FirstTickAnchor)};
	const ROOT_TICK_EVIDENCE SecondTickRoot{SHARED_WORLD_ROOT_HANDLE, BuildCueRoot(SecondTickAnchor)};

	Require(
		FirstTickRoot.iWorldRootHandle == SecondTickRoot.iWorldRootHandle &&
			!MatrixNearlyEquals(FirstTickRoot.CueRoot, SecondTickRoot.CueRoot),
		"two Server yaw ticks did not update one shared world-root handle");

	const float4x4_t LandingWorld = ComposeElementWorld(Landing.LocalTransform, FirstTickRoot.CueRoot);

	Require(
		MatrixNearlyEquals(LandingWorld, FirstTickRoot.CueRoot),
		"initial landing element did not use the shared composite root");

	const float4x4_t SectorWorld = ComposeElementWorld(Sector.LocalTransform, SecondTickRoot.CueRoot);
	const float4x4_t MirroredSectorWorld = ComposeElementWorld(MirroredSector.LocalTransform, SecondTickRoot.CueRoot);
	const float4x4_t RedRoarOverlayFirstWorld =
		ComposeElementWorld(RedRoarOverlay.LocalTransform, FirstTickRoot.CueRoot);
	const float4x4_t RedRoarOverlayTerminalWorld =
		ComposeElementWorld(RedRoarOverlay.LocalTransform, SecondTickRoot.CueRoot);
	const float4x4_t LateSectorWorld = ComposeElementWorld(LateSector.LocalTransform, SecondTickRoot.CueRoot);
	const float4x4_t FinaleWorld = ComposeElementWorld(Finale.LocalTransform, SecondTickRoot.CueRoot);

	Require(
		std::isfinite(SectorWorld._41) && std::isfinite(SectorWorld._43) && std::isfinite(MirroredSectorWorld._41) &&
			std::isfinite(MirroredSectorWorld._43) && std::isfinite(LateSectorWorld._41) &&
			std::isfinite(LateSectorWorld._43) && std::isfinite(FinaleWorld._41) && std::isfinite(FinaleWorld._43),
		"late six-pizza elements did not compose under the updated shared root");

	const f32_t fOverlayTerminalYawDegrees =
		std::atan2(RedRoarOverlayTerminalWorld._31, RedRoarOverlayTerminalWorld._33) *
		(180.f / 3.14159265358979323846f);

	Require(
		!MatrixNearlyEquals(RedRoarOverlayFirstWorld, RedRoarOverlayTerminalWorld) &&
			std::abs(RedRoarOverlayTerminalWorld._41 - SecondTickRoot.CueRoot._41) < 0.0001f &&
			abs(RedRoarOverlayTerminalWorld._43 - SecondTickRoot.CueRoot._43) < 0.0001f &&
			abs(std::remainder(
				fOverlayTerminalYawDegrees - fSecondRootYawDegrees - RedRoarOverlay.LocalTransform.vRotationDegrees.y,
				360.f)) < 0.001f,
		"the delayed pizza decal did not retain the terminal sector root");
}

static bool Is_BindOnEnterAction(const Client::VALTAN_STAGE_ACTION_VIEW& Action)
{
	return "ENTER" == Action.strTrigger && "SET_PLAYER_BIND" == Action.strKind &&
		   "player.status.bind" == Action.strTargetId;
}

static bool Is_SilenceOnEnterAction(const Client::VALTAN_STAGE_ACTION_VIEW& Action)
{
	return "ENTER" == Action.strTrigger && "SET_PLAYER_SILENCE" == Action.strKind &&
		   "player.status.silence" == Action.strTargetId;
}

static bool Has_FlowSlotPatternId(const Client::VALTAN_PATTERN_FLOW_SLOT& Slot, const string& PatternId)
{
	return Slot.strPatternId == PatternId;
}

// 호출 위치 · Run_ValtanCanonicalGraphContractTests
// 검사 조건 중 !Patterns.contains("VALTAN_DASH_CHARGE_GROGGY")가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyCanonicalGraphInventoryAndFlow()
{
	VALTAN_PATTERN_TREE_VIEW View;
	string Status;

	if (!CValtanPatternTree::Load(View, Status))
	{
		throw runtime_error(Status);
	}

	map<string, const VALTAN_PATTERN_VIEW*, less<>> Patterns;

	Append_Patterns(View.Gimmicks, Patterns);
	Append_Patterns(View.Rotation, Patterns);
	Require(
		!Patterns.empty() && Patterns.size() == View.Get_PatternCount(),
		"canonical graph pattern count does not match its stable-ID closure");
	Require(
		!Patterns.contains("VALTAN_DASH_CHARGE_GROGGY"),
		"retired split dash-groggy Pattern leaked back into the canonical inventory");

	const VALTAN_PATTERN_VIEW& StaggerSlot = *Patterns.at("VALTAN_STAGGER_SLOT");
	const auto StaggerChannel = ranges::find(StaggerSlot.Stages, "CHANNEL", &Client::VALTAN_STAGE_VIEW::strStageId);

	Require(
		StaggerChannel != StaggerSlot.Stages.end() && 0.5f == StaggerChannel->fVerticalOffsetM &&
			StaggerChannel->BossResponse.has_value() &&
			StaggerChannel->BossResponse->strKind == "ACCUMULATED_HEALTH_DAMAGE" &&
			1000u == StaggerChannel->BossResponse->iThreshold && !StaggerChannel->Motion.has_value(),
		"nullable split motion rejected or erased the stagger channel response/height");

	const VALTAN_PATTERN_VIEW& GhostDeath = *Patterns.at("VALTAN_GHOST_DEATH_AUDITION");

	Require(
		1u == GhostDeath.Stages.size() && 1u == GhostDeath.Stages.front().Actions.size(),
		"ghost-death terminal suppression action cardinality drifted");

	const VALTAN_STAGE_ACTION_VIEW& PursuitSuppression = GhostDeath.Stages.front().Actions.front();

	Require(
		"STEP_01" == GhostDeath.Stages.front().strStageId &&
			"valtan.sequence.dead.step-01" == GhostDeath.Stages.front().strActionId &&
			GhostDeath.Stages.front().Branches.empty() && "EXIT" == PursuitSuppression.strTrigger &&
			"SUPPRESS_INTER_STEP_PURSUIT" == PursuitSuppression.strKind &&
			"boss.sequence.inter-step-pursuit" == PursuitSuppression.strTargetId && 0.f == PursuitSuppression.fValue &&
			0u == PursuitSuppression.iDurationMs,
		"split ghost-death pursuit suppression lost its exact typed action");
	size_t iCrossPatternBranchCount = 0u;

	// 판단 1. 그래프에 올라갈 모든 패턴의 단계를 훑어 같은 정본에서 패턴·동작·연결을 모은다. 화면의 한 분류만 맞는 경우를 놓치지 않는다.
	for (const auto& [PatternId, pPattern] : Patterns)
	{
		for (const VALTAN_STAGE_VIEW& Stage : pPattern->Stages)
		{
			for (const VALTAN_STAGE_BRANCH_VIEW& Branch : Stage.Branches)
			{
				if (!Branch.strNextPatternId.has_value())
				{
					continue;
				}

				++iCrossPatternBranchCount;
				Require(
					!Branch.strNextActionId.has_value() && Patterns.contains(*Branch.strNextPatternId),
					"canonical cross-Pattern branch is ambiguous or dangling");
			}
		}
	}

	Require(iCrossPatternBranchCount >= 1u, "canonical graph did not preserve its typed cross-Pattern boundaries");

	const auto RequireLocalTarget = [&Patterns](
										const char* const pPatternId,
										const char* const pStageId,
										const char* const pOutcome,
										const char* const pTargetActionId)
	{
		const VALTAN_PATTERN_VIEW& Pattern = *Patterns.at(pPatternId);
		const auto Stage = ranges::find(Pattern.Stages, pStageId, &Client::VALTAN_STAGE_VIEW::strStageId);

		Require(Stage != Pattern.Stages.end(), "canonical local branch source Stage is missing");

		const auto Branch = ranges::find(Stage->Branches, pOutcome, &Client::VALTAN_STAGE_BRANCH_VIEW::strOutcome);

		Require(
			Branch != Stage->Branches.end() && Branch->strNextActionId.has_value() &&
				*Branch->strNextActionId == pTargetActionId && !Branch->strNextPatternId.has_value(),
			"canonical local branch target drifted");
	};
	const auto RequireCrossTarget = [&Patterns](
										const char* const pPatternId,
										const char* const pStageId,
										const char* const pOutcome,
										const char* const pTargetPatternId)
	{
		const VALTAN_PATTERN_VIEW& Pattern = *Patterns.at(pPatternId);
		const auto Stage = ranges::find(Pattern.Stages, pStageId, &Client::VALTAN_STAGE_VIEW::strStageId);

		Require(Stage != Pattern.Stages.end(), "canonical cross-Pattern source Stage is missing");

		const auto Branch = ranges::find(Stage->Branches, pOutcome, &Client::VALTAN_STAGE_BRANCH_VIEW::strOutcome);

		Require(
			Branch != Stage->Branches.end() && !Branch->strNextActionId.has_value() &&
				Branch->strNextPatternId.has_value() && *Branch->strNextPatternId == pTargetPatternId,
			"canonical cross-Pattern branch target drifted");
	};

	RequireLocalTarget("VALTAN_DASH_CHARGE", "CHARGE", "WALL_CONTACT", "valtan.attack.dash-charge.recovery");
	RequireLocalTarget("VALTAN_DASH_CHARGE", "CHARGE", "TIMEOUT", "valtan.attack.dash-charge.recovery");
	RequireCrossTarget("VALTAN_DASH_CHARGE", "GROGGY", "PART_DESTROYED", "VALTAN_PART_BREAK");
	vector<const VALTAN_STAGE_VIEW*> DashWallBoundaryPath;

	if (!CValtanPatternTree::Build_PreviewStagePath(
			*Patterns.at("VALTAN_DASH_CHARGE"),
			VALTAN_PATTERN_PREVIEW_PATH::WALL_GROGGY,
			DashWallBoundaryPath,
			Status))
	{
		throw runtime_error(Status);
	}

	Require(
		3u == DashWallBoundaryPath.size() && "GROGGY" == DashWallBoundaryPath.back()->strStageId,
		"local dash preview did not include its same-Pattern groggy continuation");
	set<string, less<>> ManagedPatternIds;
	set<string, less<>> ReferencePatternIds;

	for (const auto& [PatternId, pPattern] : Patterns)
	{
		(pPattern->bAuthoringMasterManaged ? ManagedPatternIds : ReferencePatternIds).insert(PatternId);
	}

	Require(
		!ManagedPatternIds.empty() && !ReferencePatternIds.empty() &&
			ManagedPatternIds.size() + ReferencePatternIds.size() == Patterns.size(),
		"Encounter closure no longer partitions into managed and reference patterns");

	const VALTAN_PATTERN_VIEW& GroundRoar = *Patterns.at("VALTAN_GROUND_ROAR");

	Require(
		GroundRoar.bAuthoringMasterManaged && GroundRoar.bManualServerTest && 1u == GroundRoar.iAuthoringPhase &&
			"AUDITION_ONLY" == GroundRoar.strSelectionMode &&
			"sequence.400440.0" == GroundRoar.strSourceAnimationChainId &&
			"MANUAL_SERVER_AUDITION" == GroundRoar.strAdmissionState,
		"VALTAN_GROUND_ROAR lost its promoted manual authoring identity");

	VALTAN_TOOL_TEST_INVENTORY Inventory;

	if (!CValtanPatternTree::Build_PlayablePatternInventory(View, Inventory, Status))
	{
		throw runtime_error(Status);
	}

	Require(
		ManagedPatternIds.size() == Inventory.Get_PatternCount(),
		"Complete Play does not match the managed split Product patterns");

	for (const char* const pPatternId : REQUESTED_PRODUCT_PATTERN_IDS)
	{
		const auto Found = Patterns.find(pPatternId);

		Require(
			Patterns.end() != Found && Found->second->bAuthoringMasterManaged && Inventory.Contains(pPatternId),
			"requested Product pattern is not admitted to Complete Play");
	}

	for (const char* const pPatternId : REQUESTED_REFERENCE_ONLY_PATTERN_IDS)
	{
		const auto Found = Patterns.find(pPatternId);

		Require(
			Patterns.end() != Found && !Found->second->bAuthoringMasterManaged && !Inventory.Contains(pPatternId),
			"Encounter/reference-only row leaked into Complete Play");
	}

	/* The Workbench outcome selector is not a label-only branch. Exercise
		   the production graph resolver against the admitted Product graph and
		   require the counter occurrence to terminate in the authored groggy
		   stage. A pattern with no COUNTER_HIT edge must fail without replacing
		   the caller's previously staged path. */
	const VALTAN_PATTERN_VIEW& Trash = *Patterns.at("VALTAN_TRASH");
	vector<const VALTAN_STAGE_VIEW*> CounterPath;

	if (!CValtanPatternTree::Build_PreviewStagePath(
			Trash,
			VALTAN_PATTERN_PREVIEW_PATH::COUNTER_GROGGY,
			CounterPath,
			Status))
	{
		throw runtime_error(Status);
	}

	Require(
		CounterPath.size() >= 2u && "STEP_07" == CounterPath[CounterPath.size() - 2u]->strStageId &&
			"GROGGY" == CounterPath.back()->strStageId,
		"COUNTER_GROGGY did not select the admitted STEP_07 -> GROGGY edge");

	const vector<const VALTAN_STAGE_VIEW*> PreservedCounterPath = CounterPath;

	Require(
		!CValtanPatternTree::Build_PreviewStagePath(
			*Patterns.at("VALTAN_DASH_CHARGE"),
			VALTAN_PATTERN_PREVIEW_PATH::COUNTER_GROGGY,
			CounterPath,
			Status) &&
			CounterPath == PreservedCounterPath,
		"COUNTER_GROGGY accepted a graph without COUNTER_HIT or replaced the previous path on failure");

	for (const char* const pPatternId : {"VALTAN_STAGGER_SLOT", "VALTAN_BIND_SLOT", "VALTAN_SILENCE_SLOT"})
	{
		const VALTAN_PATTERN_VIEW& Skeleton = *Patterns.at(pPatternId);

		Require(
			Skeleton.bAuthoringMasterManaged && Skeleton.bManualServerTest &&
				"DERIVED_SERVER_PATTERN" == Skeleton.strAdmissionState && 2u == Skeleton.Stages.size(),
			"status-pattern authoring row lost its derived Product contract");
	}

	const auto ClipNames = [](const VALTAN_STAGE_VIEW& Stage)
	{
		vector<string> Names;
		Names.reserve(Stage.ClipOccurrences.size());

		for (const VALTAN_CLIP_OCCURRENCE_VIEW& Occurrence : Stage.ClipOccurrences)
		{
			Names.push_back(Occurrence.strClipName);
		}

		return Names;
	};
	const VALTAN_PATTERN_VIEW& Stagger = *Patterns.at("VALTAN_STAGGER_SLOT");
	const VALTAN_PATTERN_VIEW& Groggy = *Patterns.at("VALTAN_GROGGY_FOLLOWUP");
	const VALTAN_PATTERN_VIEW& Bind = *Patterns.at("VALTAN_BIND_SLOT");
	const VALTAN_PATTERN_VIEW& Silence = *Patterns.at("VALTAN_SILENCE_SLOT");
	const auto BindEnter =
		std::find_if(Bind.Stages[0].Actions.begin(), Bind.Stages[0].Actions.end(), Is_BindOnEnterAction);

	Require(
		Bind.Stages[0].Actions.end() != BindEnter && std::abs(BindEnter->fValue - 5000.f) < 0.001f &&
			5000u == BindEnter->iDurationMs,
		"Bind Product action lost its Y+5m for 5000 ms contract");

	const auto SilenceDeadline =
		std::find_if(Silence.Stages[0].Actions.begin(), Silence.Stages[0].Actions.end(), Is_SilenceOnEnterAction);

	Require(
		1u == Silence.Stages[0].Actions.size() && Silence.Stages[0].Actions.end() != SilenceDeadline &&
			std::abs(SilenceDeadline->fValue - 1.f) < 0.001f && 7633u == SilenceDeadline->iDurationMs &&
			SilenceDeadline->iDurationMs >= Silence.Stages[0].iDurationMs && Silence.Stages[1].Actions.empty(),
		"Silence Product action lost its immediate ENTER-only 7633 ms deadline contract");
	Require(
		!Stagger.Stages[0].bSuppressAnimation &&
			ClipNames(Stagger.Stages[0]) == vector<string>{"mesh_att_battle_17_start", "mesh_att_battle_17_loop"} &&
			!Stagger.Stages[1].bSuppressAnimation &&
			ClipNames(Stagger.Stages[1]) == vector<string>{"mesh_att_battle_17_end"} && 1u == Groggy.Stages.size() &&
			!Groggy.Stages[0].bSuppressAnimation &&
			ClipNames(Groggy.Stages[0]) ==
				vector<string>{
					"mesh_abn_groggy_1_start",
					"mesh_abn_groggy_1_loop",
					"mesh_abn_groggy_1_loop",
					"mesh_abn_groggy_1_loop",
					"mesh_abn_groggy_1_end"} &&
			!Bind.Stages[0].bSuppressAnimation &&
			ClipNames(Bind.Stages[0]) ==
				vector<string>{
					"mesh_att_battle_5_01_start",
					"mesh_att_battle_5_01_loop",
					"mesh_att_battle_5_01_loop",
					"mesh_att_battle_5_01_loop",
					"mesh_att_battle_5_01_end"} &&
			!Bind.Stages[1].bSuppressAnimation &&
			ClipNames(Bind.Stages[1]) == vector<string>{"mesh_att_battle_5_01_end"} &&
			!Silence.Stages[0].bSuppressAnimation &&
			ClipNames(Silence.Stages[0]) == vector<string>{"mesh_evt1_att_battle_5_01_end"} &&
			Silence.Stages[1].bSuppressAnimation && Silence.Stages[1].ClipOccurrences.empty(),
		"status/follow-up saved animation occurrence contract drifted");
	vector<string> AdmittedPatternIds;
	AdmittedPatternIds.reserve(Inventory.Get_PatternCount());

	cout << "Canonical Valtan graph: patterns=" << View.Get_PatternCount() << " stages=" << View.Get_StageCount()
		 << '\n';
	cout << "  patternIds(" << Patterns.size() << "):";

	for (const auto& [PatternId, _] : Patterns)
	{
		cout << ' ' << PatternId;
	}

	cout << "\nComplete Play inventory: total=" << Inventory.Get_PatternCount() << '\n';
	Append_InventoryGroup("core", Inventory.CorePatternIds, Patterns, AdmittedPatternIds);
	Append_InventoryGroup("animator", Inventory.AnimatorPatternIds, Patterns, AdmittedPatternIds);
	Append_InventoryGroup("derived", Inventory.DerivedPatternIds, Patterns, AdmittedPatternIds);

	const set<string, less<>> InventoryPatternIds(AdmittedPatternIds.begin(), AdmittedPatternIds.end());

	Require(
		InventoryPatternIds == ManagedPatternIds,
		"Complete Play IDs are not the exact managed canonical pattern closure");
	Require(
		Inventory.AnimatorPatternIds.end() != std::find(
												  Inventory.AnimatorPatternIds.begin(),
												  Inventory.AnimatorPatternIds.end(),
												  "VALTAN_GROUND_ROAR") &&
			Inventory.CorePatternIds.end() ==
				std::find(Inventory.CorePatternIds.begin(), Inventory.CorePatternIds.end(), "VALTAN_GROUND_ROAR") &&
			Inventory.DerivedPatternIds.end() ==
				std::find(Inventory.DerivedPatternIds.begin(), Inventory.DerivedPatternIds.end(), "VALTAN_GROUND_ROAR"),
		"VALTAN_GROUND_ROAR is not exclusively in the Animator inventory bucket");

	vector<string> NextPatternIds;

	if (!CValtanPatternTree::Build_NextPatternInventory(View, NextPatternIds, Status))
	{
		throw runtime_error(Status);
	}

	vector<string> SortedAdmitted = AdmittedPatternIds;
	vector<string> SortedNext = NextPatternIds;
	std::sort(SortedAdmitted.begin(), SortedAdmitted.end());
	std::sort(SortedNext.begin(), SortedNext.end());
	Require(SortedAdmitted == SortedNext, "Next inventory does not close over the Complete Play inventory");

	CValtanPatternFlowDocument FlowDocument;

	if (!FlowDocument.Load_CanonicalSequence(
			View.strScriptedSequenceId,
			View.strScriptedSequenceMode,
			View.iScriptedSequenceInterStepPursuitMs,
			View.ScriptedSequenceTransitionPursuitMs,
			View.ScriptedSequencePatternIds,
			AdmittedPatternIds,
			Status))
	{
		throw runtime_error(Status);
	}

	Require(FlowDocument.Is_Ready(), "canonical sequence adapter did not enter the ready state");

	const VALTAN_PATTERN_FLOW_DEFINITION* const pFlow = FlowDocument.Get_DefaultFlow();

	Require(nullptr != pFlow && !pFlow->Slots.empty(), "canonical sequence adapter has no selectable slots");
	Require(
		pFlow->Slots.size() == View.ScriptedSequencePatternIds.size() && std::equal(
																			 pFlow->Slots.begin(),
																			 pFlow->Slots.end(),
																			 View.ScriptedSequencePatternIds.begin(),
																			 Has_FlowSlotPatternId),
		"canonical sequence adapter drifted from gameplay order");

	set<string, less<>> SlotIds;
	cout << "Canonical sequence adapter: " << pFlow->strFlowId << " slots=" << pFlow->Slots.size()
		 << " interStepPursuitMs=" << pFlow->iInterStepPursuitMs << '\n';

	for (const VALTAN_PATTERN_FLOW_SLOT& Slot : pFlow->Slots)
	{
		Require(
			!Slot.strSlotId.empty() && SlotIds.insert(Slot.strSlotId).second,
			"canonical sequence contains an empty or duplicate projected slot ID");
		Require(
			Inventory.Contains(Slot.strPatternId),
			"canonical sequence Pattern is unavailable in Complete Play inventory");
		cout << "  " << Slot.strSlotId << " -> " << Slot.strPatternId << " [available]\n";
	}
}

static bool Has_FlowNodePatternId(const Client::VALTAN_PATTERN_FLOW_NODE& Node, const string& PatternId)
{
	return Node.strPatternId == PatternId;
}

static bool Has_FlowEdgePursuitDuration(const Client::VALTAN_PATTERN_FLOW_EDGE& Edge, const uint32_t PursuitMs)
{
	return Edge.iPursuitMs == PursuitMs;
}

// 호출 위치 · Run_ValtanCanonicalGraphContractTests
// 검사 조건 중 0u == Node.iWatchdogMs가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyFlowDocumentV2AuthoringContract()
{
	string Status;
	const vector<string> SequencePatternIds{
		"VALTAN_WHIRLWIND",
		"VALTAN_DASH_CHARGE",
		"VALTAN_DASH_CHARGE",
		"VALTAN_FOUR_SLASH",
		"VALTAN_HIGH_JUMP",
		"VALTAN_COUNTER",
		"VALTAN_WARP",
		"VALTAN_TRASH"};
	const vector<uint32_t> SequenceTransitionPursuitMs{1000u, 100u, 1000u, 1000u, 1000u, 1000u, 1000u};
	vector<string> AdmittedPatternIds = SequencePatternIds;
	std::sort(AdmittedPatternIds.begin(), AdmittedPatternIds.end());
	AdmittedPatternIds.erase(
		std::unique(AdmittedPatternIds.begin(), AdmittedPatternIds.end()),
		AdmittedPatternIds.end());
	AdmittedPatternIds.push_back("VALTAN_ENTRANCE_CINEMATIC");

	CValtanPatternFlowDocument Document;

	Require(
		Document.Load_CanonicalSequence(
			"sequence.valtan.server-authored.v1",
			"ORDERED_ONCE_THEN_IDLE",
			1000u,
			SequenceTransitionPursuitMs,
			SequencePatternIds,
			AdmittedPatternIds,
			Status),
		"canonical sequence adapter did not load");

	const VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT Canonical = Document.Get_Draft();

	Require(
		2u == Canonical.iFormatVersion && 1u == Canonical.Flows.size(),
		"canonical sequence adapter header was not admitted");

	const VALTAN_PATTERN_FLOW_DEFINITION& Flow = Canonical.Flows.front();

	Require(
		Flow.Nodes.size() == SequencePatternIds.size() && Flow.Edges.size() + 1u == Flow.Nodes.size() &&
			255u == Flow.iMaxTransitionsPerRun && Flow.strEntryNodeId == Flow.Nodes.front().strNodeId &&
			std::equal(Flow.Nodes.begin(), Flow.Nodes.end(), SequencePatternIds.begin(), Has_FlowNodePatternId),
		"canonical sequence adapter changed order or topology");
	Require(
		CValtanPatternFlowDocument::Has_LegacyLinearProjection(Flow) && Flow.Slots.size() == Flow.Nodes.size() &&
			std::equal(
				Flow.Edges.begin(),
				Flow.Edges.end(),
				SequenceTransitionPursuitMs.begin(),
				Has_FlowEdgePursuitDuration),
		"canonical sequence adapter did not expose its ordered projection");

	for (const VALTAN_PATTERN_FLOW_NODE& Node : Flow.Nodes)
	{
		Require(0u == Node.iWatchdogMs, "migrated v2 node unexpectedly enabled a watchdog");
	}

	const string Serialized = CValtanPatternFlowDocument::Serialize_Text(Canonical);
	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT RoundTrip;

	Require(
		CValtanPatternFlowDocument::Parse_Text(Serialized, RoundTrip, Status) &&
			CValtanPatternFlowDocument::Validate(RoundTrip, AdmittedPatternIds, Status) && RoundTrip == Canonical,
		"v2 Flow serialize/reparse roundtrip drifted");

	const auto Reject = [&](const VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT& Candidate, const char* const pMessage)
	{
		Require(!CValtanPatternFlowDocument::Validate(Candidate, AdmittedPatternIds, Status), pMessage);
	};

	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT Dangling = Canonical;
	Dangling.Flows.front().Edges.front().strToNodeId = "flow.valtan.boss-tool.default.node.999999";
	Reject(Dangling, "v2 Flow admitted a dangling edge");

	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT NonDeterministic = Canonical;
	VALTAN_PATTERN_FLOW_DEFINITION& NonDeterministicFlow = NonDeterministic.Flows.front();
	NonDeterministicFlow.Edges.push_back(
		{"flow.valtan.boss-tool.default.edge.000029",
		 NonDeterministicFlow.Edges.front().strFromNodeId,
		 VALTAN_PATTERN_FLOW_EDGE_OUTCOME::COMPLETED,
		 NonDeterministicFlow.Nodes.back().strNodeId,
		 1000u,
		 nullopt});
	NonDeterministicFlow.iNextEdgeOrdinal = 30u;
	Reject(NonDeterministic, "v2 Flow admitted two COMPLETED edges from one node");

	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT Unreachable = Canonical;
	Unreachable.Flows.front().Edges.erase(Unreachable.Flows.front().Edges.begin() + 5u);
	Reject(Unreachable, "v2 Flow admitted an unreachable suffix");

	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT UnboundedCycle = Canonical;
	VALTAN_PATTERN_FLOW_DEFINITION& UnboundedFlow = UnboundedCycle.Flows.front();
	UnboundedFlow.Edges.push_back(
		{"flow.valtan.boss-tool.default.edge.000029",
		 UnboundedFlow.Nodes.back().strNodeId,
		 VALTAN_PATTERN_FLOW_EDGE_OUTCOME::COMPLETED,
		 UnboundedFlow.strEntryNodeId,
		 1000u,
		 nullopt});
	UnboundedFlow.iNextEdgeOrdinal = 30u;
	Reject(UnboundedCycle, "v2 Flow admitted an unbounded cycle");

	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT BoundedCycle = UnboundedCycle;
	BoundedCycle.Flows.front().Edges.back().iMaxTraversals = 2u;
	Require(
		CValtanPatternFlowDocument::Validate(BoundedCycle, AdmittedPatternIds, Status),
		"v2 Flow rejected a finite cycle-closing back-edge");
	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT PrematureWatchdog = BoundedCycle;
	PrematureWatchdog.Flows.front().iMaxTransitionsPerRun = 5u;
	Reject(PrematureWatchdog, "v2 Flow admitted a transition watchdog before its authored terminal");

	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT ForwardCap = Canonical;
	ForwardCap.Flows.front().Edges.front().iMaxTraversals = 2u;
	Reject(ForwardCap, "v2 Flow admitted maxTraversals on a non-back-edge");

	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT BadEntrance = Canonical;
	BadEntrance.Flows.front().Nodes[1u].strPatternId = "VALTAN_ENTRANCE_CINEMATIC";
	Reject(BadEntrance, "v2 Flow admitted an entrance cinematic outside entryNodeId");

	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT BadOrdinal = Canonical;
	BadOrdinal.Flows.front().iNextNodeOrdinal = 8u;
	Reject(BadOrdinal, "v2 Flow admitted a reused node ordinal");
	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT DuplicateOrdinal = Canonical;
	DuplicateOrdinal.Flows.front().Nodes[1u].strNodeId = "flow.valtan.boss-tool.default.node.000001";
	DuplicateOrdinal.Flows.front().Edges.front().strToNodeId = DuplicateOrdinal.Flows.front().Nodes[1u].strNodeId;
	DuplicateOrdinal.Flows.front().Edges[1u].strFromNodeId = DuplicateOrdinal.Flows.front().Nodes[1u].strNodeId;
	Reject(DuplicateOrdinal, "v2 Flow admitted the same ordinal in legacy and new node namespaces");

	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT BadWatchdog = Canonical;
	BadWatchdog.Flows.front().Nodes.front().iWatchdogMs = 999u;
	Reject(BadWatchdog, "v2 Flow admitted a sub-minimum node watchdog");
	BadWatchdog.Flows.front().Nodes.front().iWatchdogMs = 1000u;
	Require(
		CValtanPatternFlowDocument::Validate(BadWatchdog, AdmittedPatternIds, Status),
		"v2 Flow rejected the minimum enabled node watchdog");
	Require(
		Document.Set_NodeWatchdogMs(Flow.Nodes.front().strNodeId, 1000u, AdmittedPatternIds, Status),
		"v2 Flow document rejected a valid node watchdog mutation");
	Require(
		nullptr != Document.Get_DefaultFlow() &&
			!CValtanPatternFlowDocument::Has_LegacyLinearProjection(*Document.Get_DefaultFlow()),
		"watchdog graph remained exposed as a legacy-playable slot projection");

	CValtanPatternFlowDocument EntranceEditor;

	Require(
		EntranceEditor.Load_CanonicalSequence(
			"sequence.valtan.server-authored.v1",
			"ORDERED_ONCE_THEN_IDLE",
			1000u,
			SequenceTransitionPursuitMs,
			SequencePatternIds,
			AdmittedPatternIds,
			Status),
		"entrance editor contract could not stage the canonical sequence");

	const VALTAN_PATTERN_FLOW_DEFINITION* EntranceFlow = EntranceEditor.Get_DefaultFlow();

	Require(nullptr != EntranceFlow && !EntranceFlow->Nodes.empty(), "entrance editor contract loaded no nodes");

	const string PreviousEntranceId = EntranceFlow->strEntryNodeId;
	const size_t BeforeEntranceNodeCount = EntranceFlow->Nodes.size();
	const size_t BeforeEntranceEdgeCount = EntranceFlow->Edges.size();
	string EntranceNodeId;

	Require(
		EntranceEditor.Insert_Node_After(
			PreviousEntranceId,
			"VALTAN_ENTRANCE_CINEMATIC",
			AdmittedPatternIds,
			EntranceNodeId,
			Status),
		"graph editor rejected the optional entrance cinematic");
	EntranceFlow = EntranceEditor.Get_DefaultFlow();
	Require(
		nullptr != EntranceFlow && EntranceFlow->strEntryNodeId == EntranceNodeId &&
			BeforeEntranceNodeCount + 1u == EntranceFlow->Nodes.size() &&
			BeforeEntranceEdgeCount + 1u == EntranceFlow->Edges.size() &&
			EntranceFlow->Nodes.front().strNodeId == EntranceNodeId &&
			EntranceFlow->Nodes.front().strPatternId == "VALTAN_ENTRANCE_CINEMATIC" &&
			CValtanPatternFlowDocument::Has_LegacyLinearProjection(*EntranceFlow),
		"graph editor did not install the entrance cinematic as Pattern 01");

	const auto EntranceEdge =
		ranges::find(EntranceFlow->Edges, EntranceNodeId, &Client::VALTAN_PATTERN_FLOW_EDGE::strFromNodeId);

	Require(
		EntranceFlow->Edges.end() != EntranceEdge && EntranceEdge->strToNodeId == PreviousEntranceId &&
			!EntranceEdge->iMaxTraversals.has_value() &&
			CValtanPatternFlowDocument::Validate(EntranceEditor.Get_Draft(), AdmittedPatternIds, Status),
		"entrance cinematic did not preserve the previous Flow behind one edge");

	const VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT BeforeDuplicateEntrance = EntranceEditor.Get_Draft();
	string DuplicateEntranceNodeId;

	Require(
		!EntranceEditor.Insert_Node_After(
			EntranceNodeId,
			"VALTAN_ENTRANCE_CINEMATIC",
			AdmittedPatternIds,
			DuplicateEntranceNodeId,
			Status) &&
			EntranceEditor.Get_Draft() == BeforeDuplicateEntrance,
		"duplicate entrance rejection partially changed the staged Flow");

	CValtanPatternFlowDocument GraphEditor;

	Require(
		GraphEditor.Load_CanonicalSequence(
			"sequence.valtan.server-authored.v1",
			"ORDERED_ONCE_THEN_IDLE",
			1000u,
			SequenceTransitionPursuitMs,
			SequencePatternIds,
			AdmittedPatternIds,
			Status),
		"v2 graph editor contract could not stage the canonical sequence");

	const VALTAN_PATTERN_FLOW_DEFINITION* EditorFlow = GraphEditor.Get_DefaultFlow();

	Require(nullptr != EditorFlow && !EditorFlow->Nodes.empty(), "v2 graph editor contract loaded no nodes");

	const string SelectedTransitionId = EditorFlow->Edges[1u].strEdgeId;

	Require(
		GraphEditor.Set_EdgePursuitMs(SelectedTransitionId, 250u, AdmittedPatternIds, Status) &&
			CValtanPatternFlowDocument::Has_LegacyLinearProjection(*GraphEditor.Get_DefaultFlow()) &&
			250u == GraphEditor.Get_DefaultFlow()->Edges[1u].iPursuitMs &&
			1000u == GraphEditor.Get_DefaultFlow()->Edges[0u].iPursuitMs &&
			1000u == GraphEditor.Get_DefaultFlow()->Edges[2u].iPursuitMs,
		"selected transition pursuit edit changed another wait or lost Save projection");
	EditorFlow = GraphEditor.Get_DefaultFlow();

	const size_t OriginalNodeCount = EditorFlow->Nodes.size();
	const string OriginalEntryId = EditorFlow->strEntryNodeId;
	const string InsertAfterId = EditorFlow->Nodes.back().strNodeId;
	const string RepeatTargetId = EditorFlow->Nodes[1u].strNodeId;
	const string InsertPatternId = EditorFlow->Nodes[1u].strPatternId;
	string InsertedNodeId;

	Require(
		GraphEditor.Insert_Node_After(InsertAfterId, InsertPatternId, AdmittedPatternIds, InsertedNodeId, Status),
		"v2 graph editor rejected a valid terminal node insertion");
	EditorFlow = GraphEditor.Get_DefaultFlow();
	Require(
		nullptr != EditorFlow && OriginalNodeCount + 1u == EditorFlow->Nodes.size() &&
			CValtanPatternFlowDocument::Has_LegacyLinearProjection(*EditorFlow),
		"v2 graph editor insertion did not preserve its linear projection");

	string RepeatEdgeId;

	Require(
		GraphEditor.Connect_CompletedEdge(
			InsertedNodeId,
			RepeatTargetId,
			EditorFlow->iDefaultPursuitMs,
			2u,
			AdmittedPatternIds,
			RepeatEdgeId,
			Status),
		"v2 graph editor rejected a finite terminal back-edge");
	EditorFlow = GraphEditor.Get_DefaultFlow();
	Require(
		nullptr != EditorFlow && !CValtanPatternFlowDocument::Has_LegacyLinearProjection(*EditorFlow),
		"finite graph editor back-edge remained legacy-playable");
	Require(
		GraphEditor.Set_EdgePursuitMs(RepeatEdgeId, 1200u, AdmittedPatternIds, Status) &&
			GraphEditor.Set_EdgeMaxTraversals(RepeatEdgeId, 3u, AdmittedPatternIds, Status) &&
			GraphEditor.Set_NodeWatchdogMs(InsertedNodeId, 1000u, AdmittedPatternIds, Status),
		"v2 graph editor rejected typed edge or watchdog tuning");

	const VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT BeforeInvalidDelete = GraphEditor.Get_Draft();

	Require(
		!GraphEditor
				.Remove_Edge(BeforeInvalidDelete.Flows.front().Edges.front().strEdgeId, AdmittedPatternIds, Status) &&
			GraphEditor.Get_Draft() == BeforeInvalidDelete,
		"v2 graph editor partially committed an orphaning edge deletion");
	Require(
		GraphEditor.Remove_Edge(RepeatEdgeId, AdmittedPatternIds, Status) &&
			GraphEditor.Set_NodeWatchdogMs(InsertedNodeId, 0u, AdmittedPatternIds, Status),
		"v2 graph editor could not remove its repeat edge and watchdog");
	EditorFlow = GraphEditor.Get_DefaultFlow();
	Require(
		nullptr != EditorFlow && CValtanPatternFlowDocument::Has_LegacyLinearProjection(*EditorFlow),
		"v2 graph editor did not restore the linear projection");
	Require(
		GraphEditor.Set_EntryNode(RepeatTargetId, AdmittedPatternIds, Status),
		"v2 graph editor could not rotate its first acyclic start");
	Require(
		GraphEditor.Remove_Node(OriginalEntryId, AdmittedPatternIds, Status),
		"v2 graph editor could not remove and rejoin a non-terminal node");
	EditorFlow = GraphEditor.Get_DefaultFlow();
	Require(
		nullptr != EditorFlow && EditorFlow->Nodes.size() >= 5u,
		"v2 graph editor lost its deterministic path after entry removal");

	const string RotatedEntryId = EditorFlow->Nodes[4u].strNodeId;

	Require(
		GraphEditor.Set_EntryNode(RotatedEntryId, AdmittedPatternIds, Status),
		"v2 graph editor could not rotate an acyclic Flow start");
	EditorFlow = GraphEditor.Get_DefaultFlow();
	Require(
		nullptr != EditorFlow && EditorFlow->strEntryNodeId == RotatedEntryId &&
			CValtanPatternFlowDocument::Validate(GraphEditor.Get_Draft(), AdmittedPatternIds, Status),
		"v2 graph editor start rotation did not remain strictly admitted");

	string WrongVersion = Serialized;
	const string VersionToken = "\"formatVersion\": 2";
	WrongVersion.replace(WrongVersion.find(VersionToken), VersionToken.size(), "\"formatVersion\": 1");
	VALTAN_PATTERN_FLOW_AUTHORING_DOCUMENT Preserved = RoundTrip;

	Require(
		!CValtanPatternFlowDocument::Parse_Text(WrongVersion, RoundTrip, Status) && RoundTrip == Preserved,
		"v2 parse failure replaced the caller's admitted document");
}

// 대표 호출 위치 · VerifyStaleProjectionReturnsTypedOwnerDiagnostic (반환값을 Gameplay에 저장)
// 검사 조건 중 static_cast<bool_t>(Input)가 참인지 확인해 이 경로의 회귀를 검출한다.
static string Read_ExactBytes(const filesystem::path& Path)
{
	ifstream Input(Path, ios::binary);

	Require(static_cast<bool_t>(Input), "canonical Product interleaving oracle could not open a target");

	return string(istreambuf_iterator<char>(Input), istreambuf_iterator<char>());
}

// 호출 위치 · Run_ValtanCanonicalGraphContractTests
// 검사 조건 중 INVALID_HANDLE_VALUE != hWriter가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyCanonicalProductReadAdmissionExcludesWriter()
{
	const filesystem::path LockPath =
		CProjectDataRoot::Get().parent_path() / L"out\\ValtanPatternTransactions\\create-pattern.lock";

	HANDLE hWriter = CreateFileW(
		LockPath.c_str(),
		GENERIC_READ | GENERIC_WRITE,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr,
		OPEN_ALWAYS,
		FILE_ATTRIBUTE_NORMAL,
		nullptr);

	Require(INVALID_HANDLE_VALUE != hWriter, "canonical Product interleaving oracle could not open writer lock");
	OVERLAPPED WriterOverlap{};
	const filesystem::path BindingsPath = CProjectDataRoot::Resolve(
		filesystem::path(L"Animation") / L"Authored" / L"Valtan" / L"Valtan.patternbindings.json");
	const filesystem::path EffectsPath = CProjectDataRoot::Resolve(
		filesystem::path(L"Animation") / L"Authored" / L"Valtan" / L"Valtan.patterneffectcues.json");

	try
	{
		{
			CValtanCanonicalProductReadAdmission Admission;
			string Status;

			if (!Admission.Acquire(Status))
			{
				throw runtime_error(Status);
			}

			const string OldBindings = Read_ExactBytes(BindingsPath);
			const string OldEffects = Read_ExactBytes(EffectsPath);

			Require(
				!OldBindings.empty() && !OldEffects.empty(),
				"canonical Product interleaving oracle read an empty target");

			SetLastError(ERROR_SUCCESS);

			const BOOL bWriterInterposed =
				LockFileEx(hWriter, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0u, 1u, 0u, &WriterOverlap);

			Require(
				FALSE == bWriterInterposed && ERROR_LOCK_VIOLATION == GetLastError(),
				"exclusive writer interposed between canonical component reads");
			Require(
				OldBindings == Read_ExactBytes(BindingsPath) && OldEffects == Read_ExactBytes(EffectsPath),
				"canonical Product reader observed a mixed generation");

			if (!Admission.Validate_StillCurrent(Status))
			{
				throw runtime_error(Status);
			}
		}

		Require(
			FALSE !=
				LockFileEx(hWriter, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0u, 1u, 0u, &WriterOverlap),
			"exclusive writer did not acquire after canonical reader release");
		{
			CValtanCanonicalProductReadAdmission BlockedAdmission;
			VALTAN_CANONICAL_READ_DIAGNOSTIC Diagnostic;

			Require(
				!BlockedAdmission.Acquire(Diagnostic) &&
					VALTAN_CANONICAL_READ_FAILURE_KIND::WRITER_BUSY == Diagnostic.eFailure &&
					Diagnostic.Is_AutomaticRetryable() && !Diagnostic.Requires_ProductProjection(),
				"writer contention was not returned as a typed retryable failure");
		}
		Require(
			FALSE != UnlockFileEx(hWriter, 0u, 1u, 0u, &WriterOverlap),
			"canonical Product interleaving oracle could not release writer lock");
		CloseHandle(hWriter);
	}
	catch (...)
	{
		CloseHandle(hWriter);
		throw;
	}
}

// 호출 위치 · Run_ValtanCanonicalGraphContractTests
// 검사 조건 중 std::string::npos != iDuration가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyStaleProjectionReturnsTypedOwnerDiagnostic()
{
	const filesystem::path GameplayPath =
		CProjectDataRoot::Resolve(filesystem::path(L"Valtan") / L"Valtan.gameplay.json");
	const filesystem::path PresentationPath =
		CProjectDataRoot::Resolve(filesystem::path(L"Valtan") / L"Valtan.presentation.json");
	string Gameplay = Read_ExactBytes(GameplayPath);
	const string EventMarker = "\"eventId\": \"event.valtan.silence-slot.step-01.enter\"";
	const size_t iEvent = Gameplay.find(EventMarker);
	const string DurationMarker = "\"durationMs\": 7633";
	const size_t iDuration = string::npos == iEvent ? string::npos : Gameplay.find(DurationMarker, iEvent);

	Require(string::npos != iDuration, "typed stale-projection oracle could not find Silence deadline");
	Gameplay.replace(iDuration, DurationMarker.size(), "\"durationMs\": 8000");

	const filesystem::path Temporary = filesystem::temp_directory_path() /
									   ("LostArk.ValtanTypedProjection." + to_string(GetCurrentProcessId()) + ".json");

	// 이 하네스가 사용하는 SCOPED_TEMPORARY의 테스트 동작을 묶는다. ~SCOPED_TEMPORARY, ~SCOPED_TEMPORARY에서 접근할 수 있다.
	struct SCOPED_TEMPORARY final
	{
		filesystem::path Path;
		// 범위를 벗어나면 이 테스트가 보관한 임시 파일을 제거한다. 정리 오류는 예외로 전파하지 않는다.
		~SCOPED_TEMPORARY()
		{
			error_code Ignored;
			filesystem::remove(Path, Ignored);
		}
	} Cleanup{Temporary};
	{
		ofstream Output(Temporary, ios::binary | ios::trunc);

		Require(static_cast<bool_t>(Output), "typed stale-projection oracle could not create its source copy");
		Output.write(Gameplay.data(), static_cast<streamsize>(Gameplay.size()));
		Output.flush();
		Require(static_cast<bool_t>(Output), "typed stale-projection oracle could not flush its source copy");
	}

	VALTAN_PATTERN_TREE_VIEW Preserved;
	VALTAN_CANONICAL_READ_DIAGNOSTIC Diagnostic;
	string Status;

	Require(
		!CValtanPatternTree::Load_FromAuthoringPaths(
			Temporary,
			PresentationPath,
			Preserved,
			Status,
			VALTAN_PATTERN_TREE_LOAD_POLICY::REQUIRE_ACTIVE_PRODUCT_PARITY,
			&Diagnostic),
		"stale source projection unexpectedly joined active Product");

	const string DiagnosticDetail =
		"stale source projection diagnostic mismatch: kind=" + to_string(static_cast<uint32_t>(Diagnostic.eFailure)) +
		" pattern=" + Diagnostic.strRejectedPatternId + " stage=" + Diagnostic.strRejectedStageId + " status=" + Status;

	Require(
		VALTAN_CANONICAL_READ_FAILURE_KIND::STALE_PROJECTION == Diagnostic.eFailure &&
			Diagnostic.Requires_ProductProjection() && !Diagnostic.Is_AutomaticRetryable() &&
			"VALTAN_SILENCE_SLOT" == Diagnostic.strRejectedPatternId && "STEP_01" == Diagnostic.strRejectedStageId &&
			0u == Preserved.Get_PatternCount(),
		DiagnosticDetail.c_str());
}

// 호출 위치 · Run_ValtanCanonicalGraphContractTests
// 저장된 연사 패턴의 형상·용량이 맞지 않는 입력에서 소유자를 식별할 수 있는 진단이 나오는지 검사한다.
static void VerifyStaleVolleyGeometryAndCapacityReturnTypedOwnerDiagnostic()
{
	const filesystem::path GameplayPath =
		CProjectDataRoot::Resolve(filesystem::path(L"Valtan") / L"Valtan.gameplay.json");
	const filesystem::path PresentationPath =
		CProjectDataRoot::Resolve(filesystem::path(L"Valtan") / L"Valtan.presentation.json");
	const string CanonicalGameplay = Read_ExactBytes(GameplayPath);
	const auto VerifyMutation = [&CanonicalGameplay, &PresentationPath](
									const string_view strOracleName,
									const string_view strEventMarker,
									const string_view strFieldMarker,
									const string_view strFieldReplacement,
									const string_view strExpectedPatternId,
									const string_view strExpectedStageId)
	{
		string Gameplay = CanonicalGameplay;
		const size_t iEvent = Gameplay.find(strEventMarker);
		const size_t iField = string::npos == iEvent ? string::npos : Gameplay.find(strFieldMarker, iEvent);

		Require(string::npos != iField, "typed volley oracle could not find its source field");
		Gameplay.replace(iField, strFieldMarker.size(), strFieldReplacement);

		const filesystem::path Temporary =
			filesystem::temp_directory_path() / ("LostArk.ValtanTypedVolleyProjection." + string(strOracleName) + "." +
												 to_string(GetCurrentProcessId()) + ".json");

		// 이 하네스가 사용하는 SCOPED_TEMPORARY의 테스트 동작을 묶는다. ~SCOPED_TEMPORARY, ~SCOPED_TEMPORARY에서 접근할 수 있다.
		struct SCOPED_TEMPORARY final
		{
			filesystem::path Path;
			// 범위를 벗어나면 이 테스트가 보관한 임시 파일을 제거한다. 정리 오류는 예외로 전파하지 않는다.
			~SCOPED_TEMPORARY()
			{
				error_code Ignored;
				filesystem::remove(Path, Ignored);
			}
		} Cleanup{Temporary};
		{
			ofstream Output(Temporary, ios::binary | ios::trunc);

			Require(static_cast<bool_t>(Output), "typed volley oracle could not create its source copy");
			Output.write(Gameplay.data(), static_cast<streamsize>(Gameplay.size()));
			Output.flush();
			Require(static_cast<bool_t>(Output), "typed volley oracle could not flush its source copy");
		}

		VALTAN_PATTERN_TREE_VIEW Preserved;
		VALTAN_CANONICAL_READ_DIAGNOSTIC Diagnostic;
		string Status;

		Require(
			!CValtanPatternTree::Load_FromAuthoringPaths(
				Temporary,
				PresentationPath,
				Preserved,
				Status,
				VALTAN_PATTERN_TREE_LOAD_POLICY::REQUIRE_ACTIVE_PRODUCT_PARITY,
				&Diagnostic),
			"stale source volley unexpectedly joined active Product");

		const string Detail = "stale volley " + string(strOracleName) + " did not fail closed: " + Status;

		Require(
			VALTAN_CANONICAL_READ_FAILURE_KIND::STALE_PROJECTION == Diagnostic.eFailure &&
				Diagnostic.Requires_ProductProjection() && !Diagnostic.Is_AutomaticRetryable() &&
				strExpectedPatternId == Diagnostic.strRejectedPatternId &&
				strExpectedStageId == Diagnostic.strRejectedStageId && 0u == Preserved.Get_PatternCount(),
			Detail.c_str());
	};

	VerifyMutation(
		"geometry",
		"\"eventId\": \"event.valtan.ghost.portal-once.volley\"",
		"\"radiusM\": 13.5",
		"\"radiusM\": 6.0",
		"VALTAN_GHOST_PORTAL_ONCE",
		"ACTIVE");
	/* The restored three-wave volley caps at 36 objects; the marker must
		   match the high-jump event's own field, not a later event's "4". */
	VerifyMutation(
		"capacity",
		"\"eventId\": \"event.valtan.high-jump.airborne.spawn-target-axe\"",
		"\"maximumTotalObjects\": 36",
		"\"maximumTotalObjects\": 37",
		"VALTAN_HIGH_JUMP",
		"AIRBORNE");
}
NS_END
using namespace ValtanCanonicalGraphTestsDetail;

// 호출 위치 · Main.cpp의 main (반환값을 CanonicalGraphFailures에 저장)
// 이 계약 검사 묶음을 실행하고 나온 정수 결과를 상위 테스트 실행기에 전달한다.
int Run_ValtanCanonicalGraphContractTests()
{
	try
	{
		VerifyStageClockEffectCueCanCoexistWithAnimation();
		VerifyFlowDocumentV2AuthoringContract();
		cout << "ValtanPatternFlowDocumentContractTests: PASS\n";
		VerifyStaleProjectionReturnsTypedOwnerDiagnostic();
		VerifyStaleVolleyGeometryAndCapacityReturnTypedOwnerDiagnostic();
		VerifyCanonicalProductReadAdmissionExcludesWriter();
		VerifySixPizzaArenaTargetFollowRoot();
		VerifyCanonicalGraphInventoryAndFlow();
		cout << "ValtanCanonicalGraphContractTests: 7/7 passed\n";
		return 0;
	}
	catch (const exception& Error)
	{
		cerr << "FAIL canonical Valtan graph/inventory/Flow: " << Error.what() << '\n';
		return 1;
	}
}
