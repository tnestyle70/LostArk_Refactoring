#pragma once

#include "Client_StdDefines.h"
#include "KoukuSaydonCompositionDocument.h"

NS_BEGIN(Client)

// MainApp은 Consume_PreviewTransportRequest로 한 번 꺼낸 명령을 현재 미리보기 재생기에 전달한다.
// Stop 버튼은 현재 시각에 일시 정지하고, Reset은 재생 세션을 종료한다.
enum class KOUKU_PREVIEW_TRANSPORT : uint8_t
{
	NONE,
	PAUSE,
	RESUME,
	STOP,
	SEEK
};

// MainApp이 실행 소비자의 시계를 매 프레임 값으로 돌려준다. Workbench는 이를 표시할 뿐 모델을 소유하지 않는다.
// bPlaying은 preview 세션의 존재, bPaused는 그 세션의 시계 정지다. 두 값이 동시에 true일 수 있다.
// SequencerPreviewSampling.cpp의 CDevTool_Manager::Sample_SequencerPreview에서 지역 선언에 쓰고, KoukuSaydonActionWorkbench.h의 CKoukuSaydonActionWorkbench::Set_PreviewState에서 매개변수로 받는다.
struct KOUKU_PREVIEW_STATE final
{
	bool bPlaying = false;
	bool bPaused = false;
	uint32_t iClockMs = 0u;
	uint32_t iDurationMs = 0u;
	string strPatternId;
	string strStatus;
};

// 편집 세션마다 고정한 preview 요청 및 실행 소비자가 돌려준 시계다. 전송된 요청은 해당 Consume에서 한 번만 비운다.
struct KOUKU_PREVIEW_PANEL_STATE final
{
	// 자식 Pattern을 확장한 preview 전용 문서다. 저작 source나 runtime 제품 문서의 두 번째 정본이 아니다.
	optional<KOUKU_SAYDON_COMPOSITION_DOCUMENT> expandedPattern;

	bool bundlePreviewRequestPending = false;
	string pendingBundlePreviewId;

	KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE pendingAnimation;
	KOUKU_SAYDON_COMPOSITION_PATTERN pendingPattern;
	string pendingPreviewTargetAsset;
	KOUKU_PREVIEW_STATE playback;
	// preview를 만든 draft generation을 기억해 편집 뒤 Resume/Seek가 오래된 문서를 재생하지 않게 한다.
	string localPreviewSnapshotId;
	uint64_t localPreviewSnapshotGeneration = UINT64_MAX;
	bool localPreviewSnapshotIsBundle = false;
	// 내부 순차 preview의 원본 순서·현재 index·소비자 승인 상태다. 외부 완주 callback 경로와 구분한다.
	vector<string> completeSequencePatternIds;
	function<bool(string_view, string&)> completeSequenceAdmission;
	size_t completeSequenceIndex = 0u;
	bool completeSequenceAdmitted = false;

	// transport는 실행 소비자에게 한 번 전달할 명령과 seek 시각이다.
	KOUKU_PREVIEW_TRANSPORT pendingTransport = KOUKU_PREVIEW_TRANSPORT::NONE;
	bool explicitPreviewReset = false;
	uint32_t pendingSeekMs = 0u;

	uint32_t pendingPreviewStartMs = 0u;
	bool pendingPreviewStartPaused = false;

	bool animationRequestPending = false;
	bool patternPreviewRequestPending = false;
	// 다음 시작 요청의 소비 결과는 같은 진단 문자열이 반복돼도 다시 표시한다.
	bool resultStatusPending = false;
};
NS_END
