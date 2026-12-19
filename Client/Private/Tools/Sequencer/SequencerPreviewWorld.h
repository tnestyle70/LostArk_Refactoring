#pragma once

#include "Client_StdDefines.h"

NS_BEGIN(Client)

class CWorldSequenceDocument;
struct KOUKU_PRESENTATION_PREVIEW_REQUEST;
struct KOUKU_SAYDON_COMPOSITION_DOCUMENT;
struct KOUKU_SAYDON_COMPOSITION_PATTERN;
NS_END

NS_BEGIN(Client::SequencerPreview)
// 편집 문서의 복사본과 이번 프레임에 소비한 요청으로 시청용 패턴을 구성한다.
// 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_PresentationResourceRequest (반환값을 resourcePattern에 저장)
KOUKU_SAYDON_COMPOSITION_PATTERN Build_ResourcePreviewPattern(
	KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	KOUKU_PRESENTATION_PREVIEW_REQUEST& resourcePreview,
	const string& selectedPatternId);

// 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_PresentationResourceRequest
bool Resolve_KoukuWorldPreviewActor(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const CWorldSequenceDocument& sequences,
	const string& selectedPatternId,
	KOUKU_SAYDON_COMPOSITION_PATTERN& resourcePattern,
	bool& requiresActor,
	string& status);

// 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_PresentationResourceRequest
bool Prepare_KoukuWorldResourcePreview(
	KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const CWorldSequenceDocument& sequences,
	KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	bool& previewAtCharacter,
	string& status);

// 대표 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_PatternPreviewRequest
bool Begin_KoukuWorldPreview(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	string& status,
	const CWorldSequenceDocument* sourceDocument = nullptr,
	const bool previewAtCharacter = false);
NS_END
