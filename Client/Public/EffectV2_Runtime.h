#pragma once

#include "Client_Defines.h"
#include "EffectV2_Document.h"
#include "EffectV2_Target.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

class EFFECT_V2_CATALOG_SNAPSHOT;

/* Recorded owner-root history. A discontinuity marks the jump into a sample;
   intervals crossing it and requests outside recorded time fail explicitly. */
class EFFECT_V2_PIVOT_HISTORY final
{
public:
	void Reset();
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample_TargetedCombatVisual (Pivot에 session.root 전달)
	bool_t Record(f32_t fGroupAgeSeconds, const float4x4_t& Pivot, bool_t bDiscontinuity, string& strOutError);
	// 대표 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Sample_Anchor
	bool_t Sample(f32_t fGroupAgeSeconds, float4x4_t& OutPivot, string& strOutError) const;

private:
	// EffectV2_Runtime.cpp의 EFFECT_V2_PIVOT_HISTORY::Sample 내부 람다의 매개변수 형식으로 쓰인다.
	struct SAMPLE final
	{
		f32_t fSeconds;
		float4x4_t Pivot;
		bool_t bDiscontinuity;
	};
	deque<SAMPLE> m_Samples;
};

// EffectV2_Runtime.cpp의 CEffectV2Runtime::Play_Group에서 지역 선언에 쓰고, CEffectV2Runtime::Play_Leaf에서 매개변수로 받는다.
struct EFFECT_V2_GROUP_PLAYBACK_DESC final
{
	float4x4_t PivotWorld{};
	/* Real elapsed age of the owning occurrence. The runtime converts this to
	   the authored group clock with fPlaybackRate, including late snapshots. */
	f32_t fInitialAgeSeconds = 0.f;
	f32_t fPlaybackRate = 1.f;
	/* Optional trimmed occurrence envelope; source simulation keeps its own age. */
	f32_t fEnvelopeSourceStartSeconds = 0.f;
	f32_t fEnvelopeDurationSeconds = 0.f;
	/* -1 preserves authored lifetime. Zero repeats until Stop_Group; positive
	   values stretch each child through this occurrence's real duration. */
	f32_t fDurationSeconds = -1.f;
	/* Negative values retain the leaf envelope. Explicit zero disables fade.
	   Dissolve-out start/end are normalized positions in the child lifetime. */
	f32_t fFadeInSeconds = -1.f;
	f32_t fFadeOutSeconds = -1.f;
	f32_t fDissolveOutStart = -1.f;
	f32_t fDissolveOutEnd = -1.f;
	bool_t bProductOwned = false;
	/* Group authored seconds -> recorded/authored root. Child placement is
	   composed internally before an emitter samples its individual births. */
	CEffectV2Object::PIVOT_SAMPLER PivotSampler;
	/* Caller owns absolute group time; render/layer updates cannot advance it. */
	bool_t bExternalClock = false;
	// 도구에서 받은 피벗 이력은 행의 이동·교체 이후에도 각 자식의 평가가 끝날 때까지 공유한다.
	shared_ptr<const EFFECT_V2_PIVOT_HISTORY> PivotHistory;
};

/* One authored animation occurrence expressed in the owning Stage wall clock.
   Effect binding startMs stays in the model source clock; the runtime uses
   this map to apply sourceStart/playRate and to distinguish repeated uses of
   the same clip name. */
// EffectV2_Runtime.cpp의 Find_OccurrenceClock에서 지역 선언에 쓰는 형식이다.
struct EFFECT_V2_CLIP_OCCURRENCE_CLOCK final
{
	// EFFECT_V2_CLIP_OCCURRENCE_CLOCK의 strClipOccurrenceId·fStageWallStartSeconds 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const EFFECT_V2_CLIP_OCCURRENCE_CLOCK&) const = default;
	string strClipOccurrenceId;
	f32_t fStageWallStartSeconds = 0.f;
	f32_t fSourceStartSeconds = 0.f;
	f32_t fSourceDurationSeconds = 0.f;
	f32_t fLoopWallDurationSeconds = 0.f;
	f32_t fPlaybackRate = 1.f;
	bool_t bLoop = false;
};

class CEffectV2Runtime final
{
public:
	// Read-only frame admission: pending or living target effects can consume
	// the model's bone pose even when the actor itself is outside the camera.
	// 호출 위치 · ActorObject.cpp의 CActorObject::Can_DeferAnimationPose
	static bool_t Requires_CurrentPose(const Engine::CGameObject* target);
	// 대표 호출 위치 · Valtan.cpp의 CValtan::Set_ChaseState
	static void Notify_Clip(const EFFECT_V2_TARGET& Target, const char_t* pClipName);
	/* The stable archetype a target's bindings are keyed by, which an NPC
	   without an explicit binding owner resolves from its model tag. Exposed
	   so other per-archetype presentation documents use this one identity
	   instead of repeating the lookup. Empty when the target has none. */
	// 호출 위치 · EstherSummon.cpp의 CEstherSummon::Arm_ActionEffectCues (반환값을 archetype에 저장)
	static string Resolve_ArchetypeId(const EFFECT_V2_TARGET& Target);
	// 대표 호출 위치 · Valtan.cpp의 CValtan::Update_Late
	static void Tick(
		const EFFECT_V2_TARGET& Target,
		const ComPtr<ID3D11Device>& pDevice,
		const ComPtr<ID3D11DeviceContext>& pContext);
	/* Local Composition's legacy clip lane uses the sampled body clock. The
	   caller resets on seek/occurrence changes; product and Effect Tool clocks
	   retain the ordinary Tick contract. */
	// 호출 위치 · Animation_Tool_KoukuPlayback.cpp의 CAnimation_Tool::Sample_KoukuCompositionEffects (fPlaybackRate에 row.fPlayRate 전달)
	static void Sample_LocalClipPreview(
		const EFFECT_V2_TARGET& Target,
		bool_t bPaused,
		f32_t fPlaybackRate,
		const ComPtr<ID3D11Device>& pDevice,
		const ComPtr<ID3D11DeviceContext>& pContext);
	/* Server pattern stage clock: pActionId is the stage actionId ("" = no
	   stage), fAgeSeconds the stage-local age. Bindings keyed by stage spawn
	   when the age crosses their startMs. */
	// 대표 호출 위치 · Valtan.cpp의 CValtan::Apply_NetworkState
	static void Sync_Stage(
		const EFFECT_V2_TARGET& Target,
		const char_t* pActionId,
		f32_t fAgeSeconds,
		span<const EFFECT_V2_CLIP_OCCURRENCE_CLOCK> ClipOccurrences,
		const ComPtr<ID3D11Device>& pDevice,
		const ComPtr<ID3D11DeviceContext>& pContext);
	/* Compatibility overload for a Stage-clock-only caller. Clip-occurrence
	   rows fail closed until their typed occurrence map is supplied. */
	// 대표 호출 위치 · Valtan.cpp의 CValtan::Apply_NetworkState
	static void Sync_Stage(
		const EFFECT_V2_TARGET& Target,
		const char_t* pActionId,
		f32_t fAgeSeconds,
		const ComPtr<ID3D11Device>& pDevice,
		const ComPtr<ID3D11DeviceContext>& pContext);
	/* Local Action Composition preview only. The caller supplies the current
	   parsed authoring snapshot, so saved groups/bindings can be reviewed on the
	   next seek without a separate build or publish step. Absolute preview time
	   keeps Stage children and natural tails on the same held/seekable clock;
	   -1 uses Stage age for a single-Stage caller. Layer updates never advance them. */
	// 대표 호출 위치 · Valtan.cpp의 CValtan::Apply_LocalPatternPresentationSample
	static void Sync_StageAuthoring(
		const EFFECT_V2_TARGET& Target,
		const char_t* pActionId,
		f32_t fAgeSeconds,
		span<const EFFECT_V2_CLIP_OCCURRENCE_CLOCK> ClipOccurrences,
		shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> pSnapshot,
		const ComPtr<ID3D11Device>& pDevice,
		const ComPtr<ID3D11DeviceContext>& pContext,
		f32_t fPreviewTimeSeconds = -1.f);
	// 호출 위치 · Valtan.cpp의 CValtan::Apply_LocalPatternPresentationSample
	static void Sync_StageAuthoring(
		const EFFECT_V2_TARGET& Target,
		const char_t* pActionId,
		f32_t fAgeSeconds,
		shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> pSnapshot,
		const ComPtr<ID3D11Device>& pDevice,
		const ComPtr<ID3D11DeviceContext>& pContext,
		f32_t fPreviewTimeSeconds = -1.f);
	/* Destructive seek/reset for a tool-owned local preview target.  Product
	   gameplay must continue to use Sync_Stage; CValtan admits this call only
	   for its non-authoritative Action Composition preview instance. */
	// 대표 호출 위치 · Valtan.cpp의 CValtan::Reset_LocalPatternPreviewTransport
	static void Reset_LocalPreviewTarget(const EFFECT_V2_TARGET& Target);
	// 대표 호출 위치 · Loading_Npc.cpp의 CLoading_Npc::Ensure_Prototypes
	static void Prewarm_Archetype(
		const ComPtr<ID3D11Device>& pDevice, const ComPtr<ID3D11DeviceContext>& pContext, const string& strArchetypeId);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Stage_Row (pSnapshot에 row.snapshot 전달)
	static bool_t Prewarm_Group(
		const EFFECT_V2_GROUP& Group,
		shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> pSnapshot,
		const ComPtr<ID3D11Device>& pDevice,
		const ComPtr<ID3D11DeviceContext>& pContext);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Spawn_Target
	static void Set_Ignored(const EFFECT_V2_TARGET& Target, bool_t bIgnored);
	/* Drop lazy source caches and re-arm active clip/stage lanes. Existing
	   spawned effects keep their authored stop policy; the next occurrence reads
	   the newly saved Data/Effects/V2 documents. */
	static void Invalidate_Caches();
	/* Shutdown only: call after the level loader has joined and all level/tool
	   objects have been destroyed, so their destructors cannot refill the GPU
	   buffer pool. Releases retained occurrence snapshots and GPU caches. */
	// 호출 위치 · MainApp.cpp의 CMainApp::Free
	static void Release_Resources();
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sync_MazeMark (반환값을 generation에 저장)
	static uint64_t Cache_Generation();
	static const string& Last_Error();

	/* Free-running group lane for the tool: plays an in-memory group against
	   one immutable, typed authoring snapshot.  Leaf resolution never falls
	   through to Product playback caches.  The clock starts at 0 and advances
	   only through Advance_FreeGroups. No target, no bone following. Returns
	   0 when the snapshot/group closure cannot be staged; a finished group
	   drops its handle (Group_Seconds < 0). Update_Group re-applies the edited
	   children to a running preview: offset/yaw/scale move spawned objects at
	   once, timing and stop policy retarget children that have not spawned yet,
	   appended children join the lane. */
	static uint32_t Play_Group(
		const EFFECT_V2_GROUP& Group,
		shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> pSnapshot,
		const float4x4_t& PivotWorld,
		const ComPtr<ID3D11Device>& pDevice,
		const ComPtr<ID3D11DeviceContext>& pContext);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Sample_Row (pSnapshot에 row.snapshot 전달)
	static uint32_t Play_Group(
		const EFFECT_V2_GROUP& Group,
		shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> pSnapshot,
		const EFFECT_V2_GROUP_PLAYBACK_DESC& Playback,
		const ComPtr<ID3D11Device>& pDevice,
		const ComPtr<ID3D11DeviceContext>& pContext);
	/* A leaf uses the same instance/clock/stop handle through a one-child group. */
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Sample_Row (strEffectId에 row.key.strStableId 전달)
	static uint32_t Play_Leaf(
		const string& strEffectId,
		shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> pSnapshot,
		const EFFECT_V2_GROUP_PLAYBACK_DESC& Playback,
		const ComPtr<ID3D11Device>& pDevice,
		const ComPtr<ID3D11DeviceContext>& pContext);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Update_Attach
	static void Update_Group(uint32_t iHandle, const EFFECT_V2_GROUP& Group);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Sample_Row (iHandle에 row.v2 전달)
	static bool_t Sample_Group(
		uint32_t iHandle,
		f32_t fGroupAgeSeconds,
		bool_t bPaused,
		const ComPtr<ID3D11Device>& pDevice,
		const ComPtr<ID3D11DeviceContext>& pContext);
	static bool_t Seek_Group(
		uint32_t iHandle,
		f32_t fGroupAgeSeconds,
		const ComPtr<ID3D11Device>& pDevice,
		const ComPtr<ID3D11DeviceContext>& pContext);
	/* Moves the lane pivot and every live child immediately. */
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sync_MazeMark (iHandle에 mark.handle 전달)
	static void Set_GroupPivot(uint32_t iHandle, const float4x4_t& PivotWorld);
	/* Rebuild only this externally clocked occurrence at its current age. The
	   handle, pause state, snapshot and other lanes survive the placement edit. */
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Preview_PresentationGeometry 내부 람다 (iHandle에 active->second.effectHandle 전달)
	static bool_t Rebuild_GroupPlacement(
		uint32_t iHandle,
		const float4x4_t& PivotWorld,
		CEffectV2Object::PIVOT_SAMPLER Sampler,
		const ComPtr<ID3D11Device>& pDevice,
		const ComPtr<ID3D11DeviceContext>& pContext);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Pause_Preview (iHandle에 row.effectHandle 전달)
	static void Set_GroupPaused(uint32_t iHandle, bool_t bPaused);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Sample_Row (iHandle에 row.v2 전달)
	static void Stop_Group(uint32_t iHandle);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Update_Attach
	static f32_t Group_Seconds(uint32_t iHandle);
	/* Returns one deferred document/prototype/object spawn failure exactly once.
	   The tool consumes it and stops the affected preview lane. */
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Sample_Row (iHandle에 row.v2 전달)
	static bool_t Consume_GroupFailure(uint32_t iHandle, string& strOutFailure);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Update_Attach
	static void Advance_FreeGroups(
		f32_t fTimeDelta, const ComPtr<ID3D11Device>& pDevice, const ComPtr<ID3D11DeviceContext>& pContext);
	/* Product-owned groups have a MainApp clock independent from whether the
	   authoring tool exists or is visible. */
	// 호출 위치 · ClientWorldFrame.cpp의 CScenePresentation::Update_World
	static void Advance_ProductGroups(
		f32_t fTimeDelta, const ComPtr<ID3D11Device>& pDevice, const ComPtr<ID3D11DeviceContext>& pContext);
};

NS_END
