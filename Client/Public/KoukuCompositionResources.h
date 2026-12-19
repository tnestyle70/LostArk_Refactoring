#pragma once

#include "Client_StdDefines.h"
#include "CompositionAnimationResource.h"
#include "EffectAuthoringResourceTree.h"
#include "KoukuPresentationData.h"

NS_BEGIN(Client)

// 설치 리소스에서 수집한 선택 후보와 stable ID 색인이다. 패턴과 Sequence가 같은 목록을 읽는다.
// CKoukuCompositionWorkbench가 소유한다. 행 참조는 다음 목록 교체 전까지만 유효하다.
struct KOUKU_COMPOSITION_RESOURCES final
{
	// 수집을 끝낸 호스트가 호출한다. 반환값은 clip 교체로 기존 RAW 선택을 다시 확인해야 하는지다.
	bool Replace_Animations(
		vector<COMPOSITION_ANIMATION_RESOURCE> clips,
		string clipStatus,
		vector<COMPOSITION_ANIMATION_SEQUENCE_RESOURCE> sequences,
		string sequenceStatus,
		bool sequencesLoaded);
	void Replace_Presentation(
		vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE> rows, string status, vector<string> profileIds);
	static string EffectOwner(string_view assetId, const vector<string>& categoryPath);

	vector<COMPOSITION_ANIMATION_RESOURCE> ModelClips;
	vector<COMPOSITION_ANIMATION_SEQUENCE_RESOURCE> AnimationSequences;
	string ModelStatus, SequenceStatus;

	vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE> Presentation;
	unordered_map<string, size_t> V1SourceIndices;
	unordered_map<string, CEffectAuthoringResourceTree::RESOURCE> EffectSourceInventory;
	unordered_map<string, CEffectAuthoringResourceTree::RESOURCE> EffectSourceOrganization;
	EFFECT_TOOL_KOUKU_EFFECT_TREE KoukuEffectTree;
	string EffectMetadataStatus, PresentationStatus;

	vector<string> RenderingProfileIds;
	string RenderingProfileStatus;
};
NS_END
