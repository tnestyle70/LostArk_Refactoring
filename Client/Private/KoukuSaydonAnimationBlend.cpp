// 쿠크 애니메이션 전환 구간을 파싱·검증하고 지정된 패턴 시각의 CModel 전환 포즈를 계산한다.

// Client 플랫폼 선언이 Model.h보다 먼저 WinSock2와 Win32 헤더의 순서를 정한다.
#include "Client_Defines.h"
#include "KoukuSaydonAnimationBlend.h"
#include "KoukuSaydonCompositionDocument.h"
#include "DataJson.h"

// 대표 호출 위치 · Source
// 애니메이션 블렌드 JSON 객체의 키가 기대 스키마와 정확히 일치하는지 검사한다.
static bool Shape(const DATA_JSON_VALUE& value, initializer_list<const char*> keys)
{
	if (!value.Is_Object() || value.Get_Object().size() != keys.size())
	{
		return false;
	}

	return std::all_of(
		keys.begin(),
		keys.end(),
		[&](const char* key)
		{
			return value.Find(key) != nullptr;
		});
}
// 대표 호출 위치 · Source
// 블렌드 정의의 지정 키가 문자열일 때만 출력값으로 읽는다.
static bool Text(const DATA_JSON_VALUE& value, const char* key, string& out)
{
	const auto* item = value.Find(key);

	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 item의 JSON 형식을 먼저 확인한다.
	if (!item || !item->Is_String() || item->Get_String().empty() || item->Get_String().size() > 256u)
	{
		return false;
	}

	out = item->Get_String();

	return true;
}
// 대표 호출 위치 · Source
// 블렌드 정의의 숫자 필드를 부호 없는 정수 범위와 정수 여부를 확인해 읽는다.
static bool UInt(const DATA_JSON_VALUE& value, const char* key, uint32_t minimum, uint32_t maximum, uint32_t& out)
{
	const auto* item = value.Find(key);

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 item의 JSON 형식을 먼저 확인한다.
	if (!item || !item->Is_Number() || !std::isfinite(item->Get_Number()) ||
		std::floor(item->Get_Number()) != item->Get_Number() || item->Get_Number() < minimum ||
		item->Get_Number() > maximum)
	{
		return false;
	}

	out = uint32_t(item->Get_Number());

	return true;
}
// 호출 위치 · CKoukuSaydonAnimationBlend::Read_ProductWindows
// 블렌드 한쪽의 원본 클립·재생률·끝 처리 등 샘플 입력을 검증해 읽는다.
static bool Source(const DATA_JSON_VALUE& value, KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& row)
{
	if (!Shape(
			value,
			{"occurrenceId",
			 "runtimeClip",
			 "startMs",
			 "poseStartMs",
			 "sourceStartMs",
			 "sourceEndMs",
			 "playMs",
			 "playRate",
			 "endPolicy"}) ||
		!Text(value, "occurrenceId", row.strOccurrenceId) || !Text(value, "runtimeClip", row.strRuntimeClip) ||
		!Text(value, "endPolicy", row.strEndPolicy) || !UInt(value, "startMs", 0u, 600000u, row.iStartOffsetMs) ||
		!UInt(value, "poseStartMs", 0u, row.iStartOffsetMs, row.iPoseStartMs) ||
		!UInt(value, "sourceStartMs", 0u, 600000u, row.iSourceStartMs) ||
		!UInt(value, "sourceEndMs", 0u, 600000u, row.iSourceEndMs) ||
		!UInt(value, "playMs", 1u, 600000u, row.iPlayMs) || uint64_t(row.iStartOffsetMs) + row.iPlayMs > 600000u ||
		(row.iSourceEndMs && row.iSourceEndMs <= row.iSourceStartMs) ||
		(row.strEndPolicy != "EXACT" && row.strEndPolicy != "HOLD_LAST_POSE" && row.strEndPolicy != "LOOP_TO_WINDOW"))
	{
		return false;
	}

	const auto* rate = value.Find("playRate");

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 rate의 JSON 형식을 먼저 확인한다.
	if (!rate || !rate->Is_Number() || !std::isfinite(rate->Get_Number()) || rate->Get_Number() < .01 ||
		rate->Get_Number() > 16.0)
	{
		return false;
	}

	row.fPlayRate = float(rate->Get_Number());

	return true;
}
// 대표 호출 위치 · CKoukuSaydonAnimationBlend::Sample_Pose
// 런타임 클립명을 모델 애니메이션에 대응시켜 주어진 시각에서 사용할 샘플 위치를 계산한다.
static bool SampleSource(
	const Engine::CModel& model,
	const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& row,
	const double clock,
	uint32_t& index,
	float& ticks)
{
	index = UINT32_MAX;

	for (uint32_t i = 0u; i < model.Get_NumAnimations(); ++i)
	{
		if (const char* name = model.Get_AnimationName(i); name && row.strRuntimeClip == name)
		{
			if (index != UINT32_MAX)
			{
				return false;
			}

			index = i;
		}
	}

	float cursor = 0.f, duration = 0.f;

	if (index == UINT32_MAX || !model.Get_AnimationProgress(index, cursor, duration))
	{
		return false;
	}

	const float tps = model.Get_AnimationTickPerSecond(index);

	// 판단 1. tps가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(tps) || tps <= 0.f || !std::isfinite(duration) || duration <= 0.f)
	{
		return false;
	}

	double sourceMs = 0.0;

	if (!CKoukuSaydonCompositionDocument::Try_SampleAnimationSourceMs(
			row.iSourceStartMs,
			row.iSourceEndMs,
			(std::clamp)(clock - row.iStartOffsetMs, 0.0, double(row.iPlayMs)),
			row.fPlayRate,
			duration * 1000.0 / tps,
			row.strEndPolicy == "LOOP_TO_WINDOW",
			sourceMs))
	{
		return false;
	}

	ticks = (std::min)(duration, float(sourceMs * tps * .001));

	return true;
}

NS_BEGIN(Client)
// 대표 호출 위치 · Loading_BossKoukuSaydon.cpp의 Load_PresentationBindings
// 제품 JSON의 전환 구간 배열을 크기 제한과 함께 검사하고 유효한 목록을 결과로 넘긴다.
bool CKoukuSaydonAnimationBlend::Read_ProductWindows(
	const DATA_JSON_VALUE& value, vector<KOUKU_SAYDON_ANIMATION_BLEND_WINDOW>& output, string& status)
{
	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value.Is_Array() || value.Get_Array().size() > 4096u)
	{
		status = "Animation blend windows require a bounded array.";
		return false;
	}

	vector<KOUKU_SAYDON_ANIMATION_BLEND_WINDOW> staged;
	set<string> ids;

	// 판단 2. staged에 넣을 값은 value.Get_Array()의 각 항목에서 가져온다.
	for (const auto& item : value.Get_Array())
	{
		KOUKU_SAYDON_ANIMATION_BLEND_WINDOW window;

		// 판단 2-1. ids의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Shape(item, {"logicOccurrenceId", "startMs", "durationMs", "source", "target"}) ||
			!Text(item, "logicOccurrenceId", window.strLogicOccurrenceId) ||
			!ids.insert(window.strLogicOccurrenceId).second || !UInt(item, "startMs", 0u, 600000u, window.iStartMs) ||
			!UInt(item, "durationMs", 1u, 1000u, window.iDurationMs) ||
			uint64_t(window.iStartMs) + window.iDurationMs > 600000u || !Source(*item.Find("source"), window.Source) ||
			!Source(*item.Find("target"), window.Target) ||
			window.Source.strOccurrenceId == window.Target.strOccurrenceId ||
			window.Source.iPoseStartMs >= window.Target.iPoseStartMs || window.iStartMs < window.Source.iPoseStartMs ||
			window.iStartMs > window.Target.iPoseStartMs ||
			uint64_t(window.iStartMs) + window.iDurationMs < window.Target.iPoseStartMs ||
			(!staged.empty() && uint64_t(staged.back().iStartMs) + staged.back().iDurationMs > window.iStartMs))
		{
			status = "Product animation blend identity, source range, boundary or ordering is invalid.";
			return false;
		}

		staged.push_back(std::move(window));
	}

	output = std::move(staged);
	status.clear();

	return true;
}

// 대표 호출 위치 · Loading_BossKoukuSaydon.cpp의 Load_PresentationBindings
// 모델에서 해석할 전환 구간의 지속 시간이 1~1000ms인지 등 재생 조건을 확인한다.
bool CKoukuSaydonAnimationBlend::Validate_ModelWindows(
	const Engine::CModel& model, span<const KOUKU_SAYDON_ANIMATION_BLEND_WINDOW> windows, string& status)
{
	for (const auto& window : windows)
	{
		// 판단 1. 블렌드 구간은 1~1000 ms여야 하고 양쪽 모델의 원본 자세를 모두 샘플할 수 있어야 한다. 하나라도
		// 맞지 않으면 해당 전환을 시간표에 올리지 않는다.
		if (!window.iDurationMs || window.iDurationMs > 1000u)
		{
			status = "Animation blend must remain within 1..1000 ms.";
			return false;
		}

		for (const auto* row : {&window.Source, &window.Target})
		{
			uint32_t index;
			float ticks;

			if (!SampleSource(model, *row, window.iStartMs, index, ticks) ||
				!SampleSource(model, *row, double(window.iStartMs) + window.iDurationMs, index, ticks))
			{
				status = "Animation blend source clip/range is unavailable: " + row->strRuntimeClip;
				return false;
			}
		}
	}

	status.clear();

	return true;
}

// 대표 호출 위치 · KoukuSaydonPresentationPlayer_Sampling.cpp의 KoukuPresentation::Sample_SourceBones
// 패턴의 밀리초 시각에 해당하는 블렌드 창을 골라 두 원본의 포즈를 샘플링한다.
bool CKoukuSaydonAnimationBlend::Sample_Pose(
	const Engine::CModel& model,
	span<const KOUKU_SAYDON_ANIMATION_BLEND_WINDOW> windows,
	const double patternMs,
	Engine::CModel::ANIMATION_TRANSITION_POSE& output,
	bool& active,
	string& status)
{
	// 판단 1. patternMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(patternMs))
	{
		status = "Animation blend clock is not finite.";
		return false;
	}

	const KOUKU_SAYDON_ANIMATION_BLEND_WINDOW* selected = nullptr;

	for (const auto& window : windows)
	{
		if (patternMs >= window.iStartMs && patternMs < double(window.iStartMs) + window.iDurationMs)
		{
			if (selected)
			{
				status = "Animation blend windows overlap.";
				return false;
			}

			selected = &window;
		}
	}

	// 판단 2. selected의 멤버 Source에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!selected)
	{
		active = false;
		return true;
	}

	Engine::CModel::ANIMATION_TRANSITION_POSE pose;

	if (!SampleSource(model, selected->Source, patternMs, pose.sourceIndex, pose.sourceTicks) ||
		!SampleSource(model, selected->Target, patternMs, pose.targetIndex, pose.targetTicks))
	{
		status = "Animation blend cannot sample both source windows at the Pattern clock.";
		return false;
	}

	pose.durationSeconds = selected->iDurationMs * .001f;
	pose.elapsedSeconds = float((patternMs - selected->iStartMs) * .001);
	pose.playRate = selected->Target.fPlayRate;
	output = pose;
	active = true;
	status.clear();

	return true;
}
NS_END
