#pragma once

#include "Client_StdDefines.h"

// 이펙트 편집에 사용할 쿠크 패턴·번들의 배우·소품·클립 목록과 공용 재생기를 통한 미리보기 계약을 정의한다.

#include "KoukuSaydonDataFormat.h"
#include "EffectV2_Target.h"

NS_BEGIN(Client)

class CKoukuSaydonPresentationPlayer;
class CWorldSequenceDocument;
struct EFFECT_DOCUMENT_DESC;

// EffectCompositionModelPreview.cpp의 CEffectCompositionModelPreview::Append_Actor에서 actorProfileId·authoredOffsetMs 필드에 값을 기록한다.
// EffectCompositionModelPreview.cpp의 CEffectCompositionModelPreview::Append_Actor에서 effectiveOffsetMs·status 값을 읽는다.
struct EFFECT_COMPOSITION_MODEL_ACTOR final
{
	string memberId, patternId, displayName, actorProfileId, targetPlacementId;
	uint32_t authoredOffsetMs = 0u;
	double effectiveOffsetMs = 0.0;
	string status;
};

// EffectCompositionModelPreview.cpp의 CEffectCompositionModelPreview::Append_Actor에서 durationMs·endPolicy 필드에 값을 기록한다.
// EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render_Timeline에서 durationMs 값을 읽는다.
struct EFFECT_COMPOSITION_MODEL_CLIP final
{
	string memberId, patternId, stageId, occurrenceId, runtimeClip, profileId, endPolicy;
	double startMs = 0.0;
	uint32_t durationMs = 0u, sourceStartMs = 0u;
	float playRate = 1.f;
	string status;
};

// EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Render_ModelView에서 bone·displayName 값을 읽는다.
struct EFFECT_COMPOSITION_MODEL_PROP final
{
	string occurrenceId, worldId, instanceId, displayName, bone;
	uint32_t startMs = 0u, durationMs = 0u;
};

// Read-only view of saved Composition model rows. No authoring writer, product
// admission or second model runtime: the existing arena presentation owner is borrowed.
class CEffectCompositionModelPreview final
{
public:
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Append
	void Set_Player(CKoukuSaydonPresentationPlayer* player);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Load_Sequence
	bool Reload();
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Append
	bool Select_SourceEffect(const EFFECT_DOCUMENT_DESC& effect, const string& worldContextPatternId = {});
	// 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Select_SceneEffectTarget
	// selected의 값을 출력 참조 patternId로 옮긴다.
	static bool Resolve_SourcePropPattern(const EFFECT_DOCUMENT_DESC& effect, string& patternId, string& status);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Render_ModelView
	bool Select_WorldEffectContext(const string& patternId);
	// 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Resolve_Root
	bool Resolve_WorldPropPivot(const string& occurrenceId, float4x4_t& out) const;
	// 대표 호출 위치 · EffectCompositionModelPreview.cpp의 CEffectCompositionModelPreview::Select_SourceEffect (props에 pattern.WorldOccurrences 전달)
	// staged의 값을 출력 참조 props로 옮긴다.
	static bool Stage_ActorWorldProps(
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		const CWorldSequenceDocument& sequences,
		vector<KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE>& props,
		string& status);
	// 대표 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Restore_Context (patternId에 context.strPatternId 전달)
	bool Select_Pattern(const string& patternId);
	// 대표 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Restore_Context (bundleId에 context.strPatternId 전달)
	bool Select_Bundle(const string& bundleId);
	// 대표 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render_Toolbar
	void Clear_Selection();
	// 대표 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Play
	bool Begin(uint32_t clockMs = 0u, bool paused = true);
	// 대표 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Play
	bool Sample(uint32_t clockMs, bool paused);
	// 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Sample_Model (root에 m_KoukuEffectPreview->playerRoot 전달)
	bool Place_Root(const float4x4_t& root);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Preview
	void Stop();
	// 대표 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Play (반환값을 modelWasActive에 저장)
	bool Is_Active() const;
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Resolve_Root
	bool Resolve_Target(const string& memberId, EFFECT_V2_TARGET& target, EFFECT_V2_TARGET_VIEW& view) const;

	// 소유 객체의 m_Document에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectAuthoringSequencer::Draw_KoukuInventory(EffectAuthoringSequencer.cpp)
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& Get_Document() const
	{
		return m_Document;
	}

	// 소유 객체의 m_Actors에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectAuthoringSequencer::Append(EffectAuthoringSequencer.cpp)
	const vector<EFFECT_COMPOSITION_MODEL_ACTOR>& Actors() const
	{
		return m_Actors;
	}

	// 소유 객체의 m_Rows에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectAuthoringSequencer::Select_SceneEffectTarget(EffectAuthoringSequencer.cpp)
	const vector<EFFECT_COMPOSITION_MODEL_CLIP>& Rows() const
	{
		return m_Rows;
	}

	// 소유 객체의 m_Props에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectAuthoringSequencer::Render_ModelView(EffectAuthoringSequencer.cpp)
	const vector<EFFECT_COMPOSITION_MODEL_PROP>& Props() const
	{
		return m_Props;
	}

	// 소유 객체의 m_SelectedId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectAuthoringSequencer::Append(EffectAuthoringSequencer.cpp)
	const string& Selected_Id() const
	{
		return m_SelectedId;
	}

	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Save_Sequence
	// 현재 m_IsBundle 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Selected_IsBundle() const
	{
		return m_IsBundle;
	}

	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::DurationMs
	// m_DurationMs에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
	uint32_t DurationMs() const
	{
		return m_DurationMs;
	}

	// 소유 객체의 m_Status에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectAuthoringSequencer::Append(EffectAuthoringSequencer.cpp)
	const string& Status() const
	{
		return m_Status;
	}

	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Load_Sequence
	// 현재 m_Loaded 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Is_Loaded() const
	{
		return m_Loaded;
	}

private:
	// 대표 호출 위치 · EffectCompositionModelPreview.cpp의 CEffectCompositionModelPreview::Reload
	void Build_Rows();
	// 호출 위치 · EffectCompositionModelPreview.cpp의 CEffectCompositionModelPreview::Build_Rows (patternId에 member.strPatternId 전달)
	// pattern의 Stages·strActorProfileId·strDisplayName 값을 입력으로 사용한다.
	void Append_Actor(const string& patternId, const string& memberId, uint32_t offsetMs);
	CKoukuSaydonPresentationPlayer* m_Player = nullptr;
	KOUKU_SAYDON_COMPOSITION_DOCUMENT m_Document;
	shared_ptr<const CWorldSequenceDocument> m_ReferenceWorldSequences;
	vector<EFFECT_COMPOSITION_MODEL_ACTOR> m_Actors;
	vector<EFFECT_COMPOSITION_MODEL_CLIP> m_Rows;
	vector<EFFECT_COMPOSITION_MODEL_PROP> m_Props;
	string m_SelectedId, m_Status;
	bool m_IsBundle = false, m_Loaded = false;
	uint32_t m_DurationMs = 0u;
	uint64_t m_PreviewGeneration = 0u;
};

NS_END
