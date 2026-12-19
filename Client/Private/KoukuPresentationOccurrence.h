#pragma once

#include "Client_StdDefines.h"
#include "KoukuPresentationLookup.h"
#include "KoukuPresentationSampling.h"

NS_BEGIN(Client)

// Sample의 호출 동안만 문서·표적·root sampler와 임시 색인을 차용한다. session 행이 보관하는 콜백은 각자 수명을 확보한다.
struct CKoukuSaydonPresentationPlayer::OCCURRENCE_SAMPLE_FRAME final
{
	SESSION& session;
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document;
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern;
	const float4x4_t& pivot;
	const shared_ptr<Engine::CModel>& model;
	const ANIMATION_MODEL_TARGET_VIEW* weaponView;
	const KoukuPresentation::PRESENTATION_LOGIC_LOOKUP& logicLookup;
	const std::pmr::unordered_map<string_view, const KoukuPresentation::OCCURRENCE*>& sharedBirthSources;
	std::pmr::unordered_set<string_view>& active;
	const CEffectV2Object::PIVOT_SAMPLER& exactRoot;
	const optional<float3_t>& presentationTarget;
	float clockMs;
	float targetForwardYawOffset;
	bool previewSession;
	bool exactEffectSample;
	bool paused;
};

// 행 하나의 나이와 원본 재생 시간은 초다. 유한 V1 반복 길이가 준비되면 해당 행의 주기와 원본 시각을 다시 구한다.
struct CKoukuSaydonPresentationPlayer::OCCURRENCE_PLAYBACK_CLOCK final
{
	CEffectV2Object::PIVOT_SAMPLER rowExactRoot;
	float age = 0.f;
	float effectRate = 0.f;
	float effectSourceStart = 0.f;
	float effectCycleStart = 0.f;
	float effectAge = 0.f;
};

// 해당 행만 실패 처리하고 최초 진단을 보존한다. 중간 조기 반환과 정상 반환에서 같은 소멸 경로를 거친다.
struct CKoukuSaydonPresentationPlayer::ROW_FAILURE_GUARD final
{
	~ROW_FAILURE_GUARD();
	PLAYING_ROW& row;
	const string& status;
	const string& occurrence;
	const string& asset;
};
NS_END
