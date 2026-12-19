#pragma once

#include "KoukuPresentationProductData.h"
#include "Client_StdDefines.h"
#include "KoukuSaydonPresentationPlayer.h"
#include "EffectV2_Object.h"
#include "Effect_Playback.h"
#include "SkeletalAfterimage.h"
#include "AnimationTargetService.h"
#include "KoukuSaydonAnimationBlend.h"
#include "WorldSequencePlayer.h"
#include "Engine_RenderTypes.h"

// 쿠크 표현 시계에서 타깃, 장착 피벗, 이펙트·콜라이더 표본과 조명 미리보기를 계산한다.
NS_BEGIN(Client::KoukuPresentation)

// 제품 레이드와 미리보기가 같은 게시 세대의 스냅샷을 재사용한다. 세대 전환 시 준비된 항목을 함께 비운다.
// KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Ensure_EffectResource에서 지역 선언에 쓰는 형식이다.
struct RAID_EFFECT_CACHE final
{
	static map<string, shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT>> Snapshots;
	static uint64_t Generation;
};

// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample_BundlePreview
float Counter_AfterimageAgeSeconds(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const double clockMs);

// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update_ChildBossSessions (previousClockMs에 session.lastClockMs 전달)
bool Charge_AfterimageActive(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const float clockMs,
	bool& backstep,
	CSkeletalAfterimage::SETTINGS& settings,
	const float previousClockMs = -1.f,
	const bool counterCueActive = false);

// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Is_RandomTargetActive
const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE* Random_TargetWindow(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const float clockMs,
	const string_view effectId = {},
	bool* controlled = nullptr);

// 대표 호출 위치 · KoukuSaydonPresentationPlayer_Occurrence.cpp의 CKoukuSaydonPresentationPlayer::Update_OccurrenceAnchor (owner에 frame.pivot 전달)
bool Random_TargetPivot(
	const float4x4_t& owner, const float3_t& target, const float forwardYawOffset, float4x4_t& output);

// Effect와 Collider의 임시 anchor 교체를 적용 전에 검증한다. Collider의 WORLD 본은
// 기존 저장 계약대로 허용하며 잘못된 조합은 활성 row와 관찰된 pose를 보존한다.
// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Begin_Preview
bool Validate_EffectAnchor(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const OCCURRENCE& box,
	string& status,
	const bool collider = false);

// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Begin_BundlePreview
optional<CWorldSequencePlayer::OBJECT_PLACEMENT> WorldPlacementFromOccurrence(
	const KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE& box);

// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Parse_ProductRoot
uint32_t Camera_ReturnMs(const RESOURCE& resource, const bool authoring);

// 대표 호출 위치 · KoukuSaydonPresentationPlayer_Occurrence.cpp의 CKoukuSaydonPresentationPlayer::Update_OccurrenceAnchor (result에 row.pivot 전달)
// weaponView의 BoneRoot·Model·TargetRoot 값을 입력으로 사용한다.
bool Make_Pivot(
	const OCCURRENCE& box,
	const float4x4_t& root,
	const shared_ptr<Engine::CModel>& model,
	float4x4_t& result,
	const ANIMATION_MODEL_TARGET_VIEW* weaponView = nullptr,
	float4x4_t* sampledBasis = nullptr,
	const bool planarBone = false);

// Recorded resolved anchors contain WORLD scale but no editable occurrence geometry.
// 호출 위치 · KoukuSaydonPresentationPlayer_Sampling.cpp의 KoukuPresentation::Effect_PivotSampler 내부 람다
bool Make_ResolvedEffectPivot(const OCCURRENCE& box, const float4x4_t& anchor, float4x4_t& output);

// 대표 호출 위치 · KoukuSaydonPresentationPlayer_Sampling.cpp의 KoukuPresentation::Effect_V2PivotSampler (반환값을 sampler에 저장)
CEffectV2Object::PIVOT_SAMPLER Effect_PivotSampler(
	const OCCURRENCE& box,
	const shared_ptr<EFFECT_V2_PIVOT_HISTORY>& rootHistory,
	const shared_ptr<EFFECT_V2_PIVOT_HISTORY>& anchorHistory,
	CEffectV2Object::PIVOT_SAMPLER exactRoot = {});

// 대표 호출 위치 · KoukuSaydonPresentationPlayer_Occurrence.cpp의 CKoukuSaydonPresentationPlayer::Start_OccurrenceEffectV2 (anchorHistory에 row.effectPivotHistory 전달)
CEffectV2Object::PIVOT_SAMPLER Effect_V2PivotSampler(
	const OCCURRENCE& box,
	const shared_ptr<EFFECT_V2_PIVOT_HISTORY>& rootHistory,
	const shared_ptr<EFFECT_V2_PIVOT_HISTORY>& anchorHistory,
	CEffectV2Object::PIVOT_SAMPLER exactRoot = {});

using SOURCE_ATTACHMENTS = vector<EFFECT_ACTION_CUE_ATTACHMENT_DESC>;

using SOURCE_BONES = unordered_map<string, float4x4_t>;

using ANCHOR_ANIMATION = KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE;

SOURCE_ATTACHMENTS Source_Attachments(const EFFECT_DOCUMENT_DESC& document, const string& elementId = {});

// 호출 위치 · KoukuSaydonPresentationPlayer_Sampling.cpp의 KoukuPresentation::Build_SourceAnchorWorlds
bool Valid_SourceMatrix(const matrix_t& value);

// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample_SourceAnchorWorlds
// staged의 값을 출력 참조 anchors로 옮긴다.
bool Build_SourceAnchorWorlds(
	const SOURCE_ATTACHMENTS& attachments,
	const EFFECT_V2_TARGET_VIEW& view,
	const float4x4_t& root,
	const SOURCE_BONES& bones,
	SOURCE_BONES& anchors,
	string& error);

// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample_SourceAnchorWorlds (model에 view.pModel 전달)
bool Sample_SourceBones(
	const shared_ptr<CModel>& model,
	const vector<ANCHOR_ANIMATION>& animations,
	span<const KOUKU_SAYDON_ANIMATION_BLEND_WINDOW> blendWindows,
	float sampleMs,
	const vector<string>& names,
	SOURCE_BONES& bones,
	string& error);

// 호출 위치 · KoukuSaydonPresentationPlayer_Occurrence.cpp의 CKoukuSaydonPresentationPlayer::Start_OccurrenceEffectV1 (ownerRoot에 frame.pivot 전달)
CKoukuSaydonPresentationPlayer::V1_SOURCE_ANCHOR_SAMPLER Make_SourceAnchorSampler(
	const RESOURCE& resource,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const shared_ptr<CModel>& model,
	const float4x4_t& ownerRoot,
	uint32_t startMs,
	CEffectV2Object::PIVOT_SAMPLER exactRoot = {},
	float sourceSecondsPerBoxSecond = 1.f,
	float sourceCycleStartSeconds = 0.f,
	float sourceStartSeconds = 0.f);

// 대표 호출 위치 · KoukuSaydonPresentationPlayer_Occurrence.cpp의 CKoukuSaydonPresentationPlayer::Sample_Occurrence
float Effect_SourceClockRate(const RESOURCE& resource, const OCCURRENCE& box);

// 대표 호출 위치 · KoukuSaydonPresentationPlayer_Occurrence.cpp의 CKoukuSaydonPresentationPlayer::Sample_Occurrence (ageSeconds에 clock.age 전달)
float Effect_SourceCycleStartSeconds(const float ageSeconds, const float finiteCycleSeconds);

// 대표 호출 위치 · KoukuSaydonPresentationPlayer_Occurrence.cpp의 CKoukuSaydonPresentationPlayer::Update_OccurrencePlayback (frozenPivot에 row.pivot 전달)
EFFECT_FIXED_STEP_TRANSFORM_PROVIDER Effect_V1TransformProvider(
	const OCCURRENCE& box,
	const float4x4_t& frozenPivot,
	const shared_ptr<EFFECT_V2_PIVOT_HISTORY>& rootHistory,
	const shared_ptr<EFFECT_V2_PIVOT_HISTORY>& anchorHistory,
	CKoukuSaydonPresentationPlayer::V1_SOURCE_ANCHOR_SAMPLER sourceAnchors,
	float sourceSecondsPerBoxSecond = 1.f,
	CEffectV2Object::PIVOT_SAMPLER exactRoot = {},
	float sourceCycleStartSeconds = 0.f);

// A centered WORLD circle is a ground-plane radius proxy. Uniform model
// scale changes its radius; mesh roll/pitch and self-spin do not tilt the proxy.
// 대표 호출 위치 · KoukuSaydonPresentationPlayer_Sampling.cpp의 KoukuPresentation::Flatten_CenteredWorldCircle
bool Is_CenteredWorldCircle(const RESOURCE& resource, const OCCURRENCE& box);

// 호출 위치 · KoukuSaydonPresentationPlayer_Occurrence.cpp의 CKoukuSaydonPresentationPlayer::Update_OccurrenceAnchor
void Flatten_CenteredWorldCircle(const RESOURCE& resource, const OCCURRENCE& box, float4x4_t& anchor);

// 대표 호출 위치 · KoukuSaydonPresentationPlayer_Occurrence.cpp의 CKoukuSaydonPresentationPlayer::Update_OccurrenceAnchor
OCCURRENCE Sample_ColliderGeometry(const OCCURRENCE& box, const double clockMs);

// 대표 호출 위치 · KoukuSaydonPresentationPlayer_Occurrence.cpp의 CKoukuSaydonPresentationPlayer::Update_OccurrenceAnchor
HIT_AREA_SHAPE Collider_Wire(const RESOURCE& resource, const OCCURRENCE& box);

#ifdef _DEBUG

// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Render_Debug (light에 light.desc 전달)
void Draw_LightWire(const LIGHT_DESC& light);

#endif

// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update_PlayerCards (반환값을 asset에 저장)
string Card_Asset(const LostArk::Shared::PLAYER_SNAPSHOT& snapshot);

// 실행 정보가 보스 스냅샷보다 먼저 올 수 있다. 멤버의 패턴·회차가 일치하고 패턴 시작 tick이 실행 시작 tick 이상이어야 한다.
// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update_ChildBossSessions
// run의 Members·iCommonStartTick·iRunEpoch 값을 입력으로 사용한다.
bool Resolve_ProductMember(
	const LostArk::Shared::S2C_KOUKUSAYDON_BUNDLE_STATE* run,
	const KOUKU_BOSS_PRESENTATION_VIEW& view,
	const LostArk::Shared::KOUKUSAYDON_BUNDLE_MEMBER_STATE*& owner);
NS_END
