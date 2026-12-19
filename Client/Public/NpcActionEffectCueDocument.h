#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

/* One original PlayParticleEffect notify of an NPC clip. The restored V1
   document owns the visual; this row owns only which document, when, and where
   it is placed. */
// EstherSummon.cpp의 CEstherSummon::Update_ActionEffectCues에서 strCueId·strEffectAssetId 값을 읽는다.
struct NPC_ACTION_EFFECT_CUE final
{
	string strCueId;
	string strEffectAssetId;
	string strClip;
	uint32_t iStartMs = 0u;
	uint32_t iDurationMs = 0u;
	string strBone;
	bool_t bFollowBone = false;
	/* Optional source sound notify of the same occurrence, version 2 only.
	   An empty event leaves the row visual only. The original LookInfo picks
	   one of two events by the actor's DLChar, so the alternate event is
	   selected when the owner model tag ends with the recorded suffix. */
	string strSoundClass;
	string strSoundEvent;
	string strSoundEventAlternate;
	string strSoundAlternateModelTagSuffix;
};

/* What one fired cue still owns after it was spawned. A positive stop age
   belongs to the source notify duration: the engine bounds the visual itself
   through fSourceLoopEndSeconds, while the sound cue is cut here. */
// EstherSummon.cpp의 CEstherSummon::Update_ActionEffectCues에서 fSoundStopAtSeconds·iSoundHandle 필드에 값을 기록한다.
struct NPC_ACTION_EFFECT_LIVE_CUE final
{
	uint64_t iSoundHandle = 0u;
	f32_t fSoundStopAtSeconds = 0.f;
};

/* Per NPC occurrence cursor. The clip edge is the identity: the same clip
   restarted spawns a fresh occurrence, and a running one only advances. */
// EstherSummon.cpp의 CEstherSummon::Arm_ActionEffectCues에서 bActive·strClip 필드에 값을 기록한다.
// EstherSummon.cpp의 CEstherSummon::Update_ActionEffectCues에서 fElapsedSeconds 값을 읽는다.
struct NPC_ACTION_EFFECT_PLAYBACK_STATE final
{
	/* Clears the cursor only. The caller releases LiveCues first, because
	   this header must not depend on the presentation service. */
	// 호출 위치 · EstherSummon.cpp의 CEstherSummon::Arm_ActionEffectCues
	void Reset();
	string strClip;
	f32_t fElapsedSeconds = 0.f;
	size_t iNextCue = 0u;
	bool_t bActive = false;
	/* Cues that are still running. They outlive bActive, because the last
	   notify of a clip can start before its own stop age is reached. */
	vector<NPC_ACTION_EFFECT_LIVE_CUE> LiveCues;
};

/* Data/Effects/NpcActionCues/<archetypeId>.npcactioncues.json is projected
   from the .loa notify timeline. It is read once per archetype and cached;
   an archetype without a document simply has no cues, which leaves the
   existing V2 binding path in charge for that NPC. */
class CNpcActionEffectCueDocument final
{
public:
	// 대표 호출 위치 · EstherSummon.cpp의 CEstherSummon::Arm_ActionEffectCues
	static bool_t Load(const string& strArchetypeId, string& strOutStatus);
	static const vector<NPC_ACTION_EFFECT_CUE>& Get_Cues(const string& strArchetypeId);
	// 호출 위치 · EstherSummon.cpp의 CEstherSummon::Arm_ActionEffectCues
	static bool_t Has_Clip(const string& strArchetypeId, const string& strClip);
};

NS_END
