#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "PlayerHandGripTransform.h"
#include "Gameplay/AttackHitTemplate.h"

NS_BEGIN(Client)

/* One authored stage of a boss pattern. iStartOffsetMs is derived at load time
   from the preceding stage durations and is never stored in the document. */
// CameraTool.cpp의 CCameraTool::Create_Cut에서 지역 선언에 쓰고, EncounterPatternReference.cpp의 Read_EncounterStageHit에서 매개변수로 받는다.
struct ENCOUNTER_STAGE_REFERENCE final
{
	string stageId;
	string actionId;
	string stageKind;
	/* Empty inherits the Pattern policy; otherwise this Stage tracks its target. */
	string aimTargetPolicy;
	bool_t bHasAimEnd = false;
	uint32_t iAimEndMs = 0u;
	bool_t bHasAimResponseScale = false;
	f32_t fAimResponseScale = 1.f;
	string motionKind;
	uint32_t iDurationMs = 0;
	uint32_t iStartOffsetMs = 0;
	string hitShape;
	f32_t fHitOuterRadius = 0.f;
	f32_t fHitInnerRadius = 0.f;
	f32_t fHitAngleDegrees = 0.f;
	f32_t fHitLength = 0.f;
	f32_t fHitHalfWidth = 0.f;
	uint32_t iHitCount = 0;
	uint32_t iHitIntervalMs = 0;
	uint32_t iHitDelayMs = 0;
	/* Optional stage-relative contacts for source clips whose hit cadence is
	   not uniform. Empty preserves the legacy delay + interval schedule. */
	vector<uint32_t> hitOffsetsMs;
	vector<LostArk::Shared::ATTACK_HIT_TEMPLATE> AttackContacts;
	bool_t bHasHitAnchor = false;
	string hitAnchorKind;
	f32_t fHitAnchorForwardOffsetM = 0.f;
	f32_t fHitAnchorRightOffsetM = 0.f;
	f32_t fHitAnchorYawOffsetDegrees = 0.f;
	bool_t bHasHitActivation = false;
	uint32_t iHitActivationStartMs = 0u;
	uint32_t iHitActivationLifetimeMs = 0u;
	string serverDamageProfileId;
	f32_t fVerticalOffsetM = 0.f;
	optional<PLAYER_HAND_GRIP_LOCAL_OFFSET> gripLocalOffset;
	/* Optional Server-authored stage refinements are retained by this read-only
	   reference so tools can diagnose the same contract that the Server loaded. */
	string partDamagePolicy;
	bool_t bHasCounterProxy = false;
	/* Retained only for Product fallback diagnostics.  Command-capable Logic
	   Flow still consumes the strictly joined authoring graph. */
	bool_t bHasCounterHitBranch = false;
	string counterProxyKind;
	f32_t fCounterProxyForwardOffsetM = 0.f;
	f32_t fCounterProxyRightOffsetM = 0.f;
	f32_t fCounterProxyRadiusM = 0.f;
	f32_t fCounterProxyArcDegrees = 0.f;
};

/* Projected Product motion retained for presentation consumers that need the
   admitted landing anchor. Runtime presentation must not re-open the split
   Valtan.gameplay/presentation authoring graph to recover this value. */
// EncounterPatternReference.cpp의 Read_EncounterPatternExtensions에서 지역 선언에 쓰는 형식이다.
struct ENCOUNTER_PATTERN_SERVER_MOTION_REFERENCE final
{
	string kind;
	string anchorId;
	array<f32_t, 3u> landingPosition{};
	bool_t bMoveToAnchorBeforeTakeoff = false;
};

// MapTool.cpp의 CMapTool::Update에서 지역 선언에 쓰고, ValtanBossTool.cpp의 CValtanBossTool::Find_ProductFallbackStage에서 매개변수로 받는다.
struct ENCOUNTER_PATTERN_REFERENCE final
{
	string patternId;
	string displayName;
	string actionId;
	string selectionMode;
	/* Retained so presentation documents can validate virtual target anchors
	   against the exact Server targeting contract instead of accepting a
	   target-looking stable ID as an arbitrary model bone. */
	string targetPolicy;
	string aimPolicy;
	uint32_t iTriggerHealthBar = 0;
	uint32_t iTotalDurationMs = 0;
	vector<uint32_t> sourceActionIds;
	vector<ENCOUNTER_STAGE_REFERENCE> stages;
	optional<ENCOUNTER_PATTERN_SERVER_MOTION_REFERENCE> serverMotion;
};

/* Read-only view of Data/Encounters/<Boss>/<Boss>Encounter.json.

   The editable draft of that document is owned by CBalanceTool, which parses,
   edits and saves it. This class exists so authoring tools that only need to
   resolve stable patternId/stageId/actionId can do so without holding an
   editable draft, and it deliberately has no Save path. If the encounter
   schema changes, the exact key lists in the matching cpp must change in the
   same commit; unknown properties are rejected instead of ignored. */
class CEncounterPatternReference final
{
public:
	static constexpr uint32_t MAX_PATTERN_COUNT = 256u;
	static constexpr uint32_t MAX_STAGE_COUNT = 64u;
	static constexpr uint32_t MAX_STAGE_DURATION_MS = 60000u;
	static constexpr uint32_t MAX_FIXED_TICK_HZ = 240u;

public:
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea (path에 descriptor.encounterReference 전달)
	bool_t Load(const std::filesystem::path& path, string& outStatus);
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Reload_Graph
	void Clear();

public:
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Create_Cut
	// 현재 m_isReady 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Ready() const
	{
		return m_isReady;
	}
	// 소유 객체의 m_EncounterId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CMapTool::Validate_DestructionExternalReferences(MapTool_DestructionAuthoring.cpp)
	const string& Get_EncounterId() const
	{
		return m_EncounterId;
	}
	// 소유 객체의 m_BossArchetypeId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CMapTool::Validate_DestructionExternalReferences(MapTool_DestructionAuthoring.cpp)
	const string& Get_BossArchetypeId() const
	{
		return m_BossArchetypeId;
	}
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_LiveSummary
	// 이 객체에 저장된 m_iFixedTickHz 값을 반환한다.
	uint32_t Get_FixedTickHz() const
	{
		return m_iFixedTickHz;
	}
	// 소유 객체의 m_Patterns에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CAnimation_Tool::Update_ValtanPatternHitAreaPreview(Animation_Tool_ValtanPlayback.cpp)
	const vector<ENCOUNTER_PATTERN_REFERENCE>& Get_Patterns() const
	{
		return m_Patterns;
	}
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Fail_GraphReload (patternId에 Boss.strPatternId 전달)
	const ENCOUNTER_PATTERN_REFERENCE* Find_Pattern(const string& patternId) const;

	// 대표 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionTimeline (milliseconds에 stage.iStartOffsetMs 전달)
	static uint32_t To_ServerTick(uint32_t milliseconds, uint32_t fixedTickHz);

private:
	string m_EncounterId;
	string m_BossArchetypeId;
	uint32_t m_iFixedTickHz = 0;
	vector<ENCOUNTER_PATTERN_REFERENCE> m_Patterns;
	bool_t m_isReady = false;
};

NS_END
