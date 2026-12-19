// 게시 reader와 저작 검증·미리보기가 같은 리소스 값과 원본 시각을 사용한다.
#include "KoukuPresentationData.h"
#include "Client_StdDefines.h"
#include <Windows.h>

NS_BEGIN(Client)

// Read_Resource와 저작 문서 검증이 같은 UTF-8·개행·길이 규칙을 사용한다.
bool KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE::Is_ValidSubtitleText(const string_view text) noexcept
{
	if (text.empty() || text.size() > 4096u)
	{
		return false;
	}

	for (const unsigned char c : text)
	{
		if ((c < 0x20u && c != '\n') || c == 0x7fu || c == '<' || c == '>')
		{
			return false;
		}
	}

	return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0) >
		   0;
}

// 패턴의 ms를 배치 경과로 바꾼 뒤 기존 원본 시계에 전달한다. 원본의 0ms와 표본 없음은 구분한다.
optional<uint32_t> KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE::Get_LinearEffectSourceMs(
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& Resource, const uint32_t iCursorMs) const noexcept
{
	// 판단 1. 반복·시간 키·길이 맞춤은 각각 별도 재생 정책이 있어 1배속 시각으로 표시하지 않는다.
	if (Resource.eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT || strResourceId.empty() ||
		strResourceId != Resource.strResourceId || Effect.bFitEffectToDuration || Effect.bLoopEffectToDuration ||
		!Effect.EffectSourceTimeKeys.empty())
	{
		return nullopt;
	}

	// 판단 2. 시작 전에 unsigned 뺄셈을 하지 않는다. 끝점은 다음 박스에만 속한다.
	if (iCursorMs < iStartMs || iCursorMs - iStartMs >= iDurationMs)
	{
		return nullopt;
	}

	// 양의 정수 차와 uint32_t 원본 시작만 더한다. 키 보간을 제외했으므로 이 합은 double에 정확히 들어간다.
	const double fSourceMs = Effect_SourceTimeMs(iCursorMs - iStartMs);

	if (fSourceMs >= Resource.iDurationMs)
	{
		return nullopt;
	}

	return static_cast<uint32_t>(fSourceMs);
}

// 선택과 원본을 확인한 뒤 시간축의 시작만 변경한다. 원본 시작·길이·앵커는 보존한다.
bool KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE::Try_MoveEffectStart(
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& Resource,
	const string_view strSelectedId,
	const int64_t iNewStartMs,
	const uint32_t iPatternDurationMs) noexcept
{
	// 판단 1. 현재 화면의 선택과 사본이 다르면 같은 리소스를 가리켜도 옮길 수 없다.
	if (strSelectedId.empty() || strSelectedId != strOccurrenceId ||
		Resource.eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT || strResourceId.empty() ||
		strResourceId != Resource.strResourceId)
	{
		return false;
	}

	// 판단 2. 자르기와 달리 전체 길이가 들어가야 한다. 큰 입력에도 시작과 길이를 먼저 더하지 않는다.
	if (!iDurationMs || iDurationMs > iPatternDurationMs || iNewStartMs < 0 ||
		iNewStartMs > iPatternDurationMs - iDurationMs)
	{
		return false;
	}

	iStartMs = static_cast<uint32_t>(iNewStartMs);

	return true;
}

// 키 한 쌍은 [배치 경과 ms, 원본 ms]다. upper_bound는 입력 시각보다 큰 첫 키를 오른쪽 끝으로 고른다.
static bool Before_ElapsedTime(const double time, const array<double, 2u>& key)
{
	return time < key[0];
}

static bool Before_SourceTime(const double time, const array<double, 2u>& key)
{
	return time < key[1];
}

// 시퀀서 자르기와 실제 배치 재생에서 사용한다. elapsedMs는 패턴 시작이 아니라 이 박스가 시작된 뒤의 경과 시간이다.
double KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE::Effect_SourceTimeMs(const double elapsedMs) const noexcept
{
	const auto& keys = Effect.EffectSourceTimeKeys;

	// 판단 1. 별도 키가 없다면 원본의 재생 시작점만 건너뛴다.
	if (keys.empty())
	{
		return Effect.iEffectSourceStartMs + (std::max)(0., elapsedMs);
	}

	// 판단 2. 재생 범위를 벗어나면 첫 표본이나 마지막 표본에 고정한다.
	if (elapsedMs <= keys.front()[0])
	{
		return keys.front()[1];
	}

	const auto right = std::upper_bound(keys.begin(), keys.end(), elapsedMs, Before_ElapsedTime);

	if (right == keys.end())
	{
		return keys.back()[1];
	}

	// 배치 구간에서 지난 비율만큼 원본 구간도 진행한다. 양 축 모두 ms 단위다.
	const auto& left = *(right - 1);

	return left[1] + (right->at(1) - left[1]) * (elapsedMs - left[0]) / (right->at(0) - left[0]);
}

// Resolve_PreviewCaptureClock은 원본 구간을 배치 시각으로 되돌려 캡처 시작과 끝을 정한다.
double KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE::Effect_ElapsedTimeMs(const double sourceMs) const noexcept
{
	const auto& keys = Effect.EffectSourceTimeKeys;

	if (keys.empty())
	{
		return sourceMs - Effect.iEffectSourceStartMs;
	}

	// 판단 1. 캡처 경계는 재생 구간 바깥까지 보존한다. 양끝 구간의 기울기를 연장해 음수 시각도 허용한다.
	auto right = std::upper_bound(keys.begin(), keys.end(), sourceMs, Before_SourceTime);

	if (right == keys.begin())
	{
		++right;
	}

	if (right == keys.end())
	{
		--right;
	}

	const auto& left = *(right - 1);

	return left[0] + (right->at(0) - left[0]) * (sourceMs - left[1]) / (right->at(1) - left[1]);
}

// 저작 검증과 제품 Read_Occurrence에서 확인한다. 재생과 캡처는 이 검사를 통과한 키만 받는다.
bool KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE::Has_ValidEffectSourceTimeKeys(
	const uint32_t resourceDurationMs) const noexcept
{
	const auto& keys = Effect.EffectSourceTimeKeys;

	// 판단 1. 키가 비어 있으면 일반 시간 정책을 쓴다. 키로 재생하려면 고정된 MAP 위에 구간이 하나 이상 필요하다.
	if (keys.empty())
	{
		return true;
	}

	if (keys.size() < 2u || keys.size() > 4096u || Anchor.strAnchorKind != "MAP" || Anchor.bFollowBoss ||
		!Anchor.strBone.empty() || !Anchor.strWorldId.empty() || !Anchor.strAnchorPresentationOccurrenceId.empty() ||
		!Anchor.strWorldEffectTrackId.empty())
	{
		return false;
	}

	// 판단 2. 키는 박스 전 구간을 담당한다. 기존 시작 오프셋, 늘이기, 반복, 페이드와 중복 적용하지 않는다.
	if (Effect.iEffectSourceStartMs || Effect.bFitEffectToDuration || Effect.bLoopEffectToDuration ||
		Effect.iFadeInMs || Effect.iFadeOutMs || keys.front()[0] != 0. || keys.back()[0] != iDurationMs ||
		keys.back()[1] > resourceDurationMs)
	{
		return false;
	}

	// 판단 3. 두 방향으로 보간하므로 두 축이 모두 엄격히 증가해야 한다. 같은 시각을 허용하면 분모가 0이 된다.
	for (size_t i = 0; i < keys.size(); ++i)
	{
		const auto& key = keys[i];

		if (!std::isfinite(key[0]) || !std::isfinite(key[1]) || key[0] < 0. || key[1] < 0. || key[0] > 600000. ||
			key[1] > 600000.)
		{
			return false;
		}

		if (i && (key[0] <= keys[i - 1][0] || key[1] <= keys[i - 1][1]))
		{
			return false;
		}
	}

	return true;
}

NS_END
