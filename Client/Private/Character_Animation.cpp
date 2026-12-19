#include "Character_Internal.h"

NS_BEGIN(Client)

using namespace CharacterDetail;

// 문서에서 한 모드의 이펙트와 클립을 모두 읽은 뒤에만 기존 바인딩을 교체한다.
static bool Is_InteractionId(const DATA_JSON_VALUE* value)
{
	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value || !value->Is_String() || value->Get_String().empty() || value->Get_String().size() > 256u)
	{
		return false;
	}

	// 판단 2. value->Get_String()의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const unsigned char c : value->Get_String())
	{
		if (c < 0x20u)
		{
			return false;
		}
	}

	return true;
}

static bool Reject_InteractionCues(string& status)
{
	status = "invalid interaction effectCues; prior bindings preserved";
	return false;
}

static bool Read_InteractionTime(const DATA_JSON_VALUE* value, uint32_t& target)
{
	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value || !value->Is_Number() || !isfinite(value->Get_Number()) || value->Get_Number() < 0.0 ||
		value->Get_Number() > 600000.0 || floor(value->Get_Number()) != value->Get_Number())
	{
		return false;
	}

	target = static_cast<uint32_t>(value->Get_Number());

	return true;
}

static bool Read_InteractionVector(const DATA_JSON_VALUE* value, float3_t& target)
{
	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value || !value->Is_Array() || value->Get_Array().size() != 3u)
	{
		return false;
	}

	float values[3]{};

	for (size_t i = 0u; i < 3u; ++i)
	{
		const auto& v = value->Get_Array()[i];

		if (!v.Is_Number() || !isfinite(v.Get_Number()) || abs(v.Get_Number()) > (numeric_limits<float>::max)())
		{
			return false;
		}

		values[i] = static_cast<float>(v.Get_Number());
	}

	target = {values[0], values[1], values[2]};

	return true;
}

static string Read_InteractionText(const DATA_JSON_VALUE& value, const char* key)
{
	const auto* field = value.Find(key);

	return field && field->Is_String() ? field->Get_String() : string{};
}

static void Report_InteractionBinding(const string& status)
{
	OutputDebugStringA(("[Clown] Interaction binding unavailable: " + status + "\n").c_str());
}

static bool Read_WallClimbStep(
	string& status, const DATA_JSON_VALUE* value, bool_t loop, CCharacter::CLIP_STEP& outStep)
{
	const auto* clip = value && value->Is_Object() ? value->Find("clip") : nullptr;

	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 clip의 JSON 형식을 먼저 확인한다.
	if (!clip || !clip->Is_String() || clip->Get_String().empty())
	{
		status = "invalid wallClimb clip";
		return false;
	}

	CCharacter::CLIP_STEP step{};
	step.clip = clip->Get_String();
	step.loop = loop;
	step.playRate = 1.f;

	if (const auto* rate = value->Find("playRate"))
	{
		if (!rate->Is_Number() || !isfinite(rate->Get_Number()) || rate->Get_Number() <= 0.0 ||
			rate->Get_Number() > 8.0)
		{
			status = "invalid wallClimb play rate";
			return false;
		}

		step.playRate = static_cast<float>(rate->Get_Number());
	}

	outStep = move(step);

	return true;
}

// 호출 위치 · CCharacter::Load_InteractionAnimationBindings
// staged의 값을 출력 참조 out로 옮긴다.
static bool_t Read_InteractionEffectCues(
	const DATA_JSON_VALUE& skill, const string& clip, vector<ANIMATION_EFFECT_CUE>& out, string& status)
{
	vector<ANIMATION_EFFECT_CUE> staged;
	const auto* rows = skill.Find("effectCues");
	const auto* legacy = skill.Find("effectAssetId");

	if (rows && legacy)
	{
		return Reject_InteractionCues(status);
	}

	if (legacy)
	{
		if (!Is_InteractionId(legacy))
		{
			return Reject_InteractionCues(status);
		}

		ANIMATION_EFFECT_CUE cue;
		cue.strClipName = clip;
		cue.strEffectAssetId = legacy->Get_String();
		cue.eOrientationPolicy = EFFECT_ORIENTATION_POLICY::ACTION_FACING;
		staged.push_back(move(cue));
	}

	if (rows)
	{
		// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 rows의 JSON 형식을 먼저 확인한다.
		if (!rows->Is_Array() || rows->Get_Array().size() > 256u)
		{
			return Reject_InteractionCues(status);
		}

		for (const auto& row : rows->Get_Array())
		{
			ANIMATION_EFFECT_CUE cue;

			if (!row.Is_Object() || row.Get_Object().size() != 10u || !Is_InteractionId(row.Find("effectAssetId")) ||
				!Is_InteractionId(row.Find("anchorSlotId")) ||
				!Read_InteractionTime(row.Find("startMs"), cue.iStartMs) ||
				!Read_InteractionTime(row.Find("endMs"), cue.iEndMs) ||
				!Read_InteractionVector(row.Find("position"), cue.LocalTransform.vPosition) ||
				!Read_InteractionVector(row.Find("rotationDegrees"), cue.LocalTransform.vRotationDegrees) ||
				!Read_InteractionVector(row.Find("scale"), cue.LocalTransform.vScale) ||
				cue.LocalTransform.vScale.x <= 0.f || cue.LocalTransform.vScale.y <= 0.f ||
				cue.LocalTransform.vScale.z <= 0.f)
			{
				return Reject_InteractionCues(status);
			}

			cue.strClipName = clip;
			cue.strEffectAssetId = Read_InteractionText(row, "effectAssetId");
			cue.strAnchorSlotId = Read_InteractionText(row, "anchorSlotId");

			const auto follow = Read_InteractionText(row, "followPolicy"),
					   stop = Read_InteractionText(row, "stopPolicy"),
					   orientation = Read_InteractionText(row, "orientationPolicy");

			if ((follow != "FOLLOW" && follow != "SNAPSHOT") || (stop != "NATURAL" && stop != "CUE_END") ||
				(orientation != "ANCHOR" && orientation != "ACTION_FACING") ||
				(cue.iEndMs && cue.iEndMs <= cue.iStartMs) || (stop == "CUE_END" && cue.iEndMs <= cue.iStartMs))
			{
				return Reject_InteractionCues(status);
			}

			cue.eFollowPolicy = follow == "FOLLOW" ? EFFECT_FOLLOW_POLICY::FOLLOW : EFFECT_FOLLOW_POLICY::SNAPSHOT;
			cue.eStopPolicy = stop == "NATURAL" ? EFFECT_STOP_POLICY::NATURAL : EFFECT_STOP_POLICY::CUE_END;
			cue.eOrientationPolicy =
				orientation == "ANCHOR" ? EFFECT_ORIENTATION_POLICY::ANCHOR : EFFECT_ORIENTATION_POLICY::ACTION_FACING;
			staged.push_back(move(cue));
		}
	}

	out = move(staged);

	return true;
}

// 직접 호출 · CColosseumMatchView::Sample_Presentation(ColosseumMatchView.cpp)
// position 값을 m_vCutscenePosePosition에 기록한다.
void CCharacter::Set_CutscenePoseOverride(const float3_t& position, const f32_t yawDegrees)
{
	if (!isfinite(position.x) || !isfinite(position.y) || !isfinite(position.z) || !isfinite(yawDegrees))
	{
		return;
	}

	m_vCutscenePosePosition = position;
	m_fCutscenePoseYawDegrees = yawDegrees;
	m_isCutscenePoseOverride = true;
}

// 직접 호출 · CColosseumMatchView::Sample_Presentation(ColosseumMatchView.cpp)
bool_t CCharacter::Sample_CutsceneAnimation(const string& clip, const f32_t seconds, const bool_t loop)
{
	// 판단 1. seconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_pBodyModel || clip.empty() || !isfinite(seconds) || seconds < 0.f)
	{
		return false;
	}

	uint32_t index = m_iCutsceneAnimation;

	if (!m_hasCutsceneAnimation || clip != m_strCutsceneAnimation)
	{
		index = UINT32_MAX;

		for (uint32_t i = 0; i < m_pBodyModel->Get_NumAnimations(); ++i)
		{
			const char_t* name = m_pBodyModel->Get_AnimationName(i);

			if (name && clip == name)
			{
				if (index != UINT32_MAX)
				{
					return false; // 원본 이름이 여러 대상과 일치하면 임의로 하나를 선택하지 않는다.
				}

				index = i;
			}
		}
	}

	if (index == UINT32_MAX)
	{
		return false;
	}

	f32_t position = 0.f, duration = 0.f;
	const f32_t ticksPerSecond = m_pBodyModel->Get_AnimationTickPerSecond(index);

	if (!m_pBodyModel->Get_AnimationProgress(index, position, duration) || !isfinite(duration) || duration <= 0.f ||
		!isfinite(ticksPerSecond) || ticksPerSecond <= 0.f)
	{
		return false;
	}

	if (!m_hasCutsceneAnimation)
	{
		m_iBeforeCutsceneAnimation = m_pBodyModel->Get_CurrentAnimIndex();
		m_bBeforeCutsceneLoop = m_pBodyModel->Is_AnimLoop();
	}

	m_strCutsceneAnimation = clip;
	m_iCutsceneAnimation = index;
	m_fCutsceneAnimationTicks =
		loop ? fmod(seconds * ticksPerSecond, duration) : (min)(seconds * ticksPerSecond, duration);
	m_hasCutsceneAnimation = true;

	return true;
}

// m_strCutsceneAnimation를 비우고 m_hasCutsceneAnimation 값을 false로 되돌린다.
void CCharacter::Clear_CutsceneAnimation()
{
	if (!m_hasCutsceneAnimation)
	{
		return;
	}

	if (m_pBodyModel)
	{
		m_pBodyModel->Clear_AnimationTransitionPose();

		// 판단 1. 연출 전에 기억한 애니메이션 번호가 현재 모델의 범위 안에 있을 때만 복원한다. 모델 구성이 달라지면 이전 번호를 그대로 재생할 수 없다.
		if (m_iBeforeCutsceneAnimation < m_pBodyModel->Get_NumAnimations())
		{
			m_pBodyModel->Set_Animation(m_iBeforeCutsceneAnimation, m_bBeforeCutsceneLoop);
		}
	}

	m_hasCutsceneAnimation = false;
	m_strCutsceneAnimation.clear();
	m_iCutsceneAnimation = UINT32_MAX;
}

bool_t CCharacter::Set_Animation(CHARACTER_ANIM eAnim, bool_t isLoop)
{
	if (eAnim >= CHARACTER_ANIM::END)
	{
		return false;
	}

	/* 생성 화면은 직업 기본 전투 대기 대신 원본
	커스터마이징 정지 자세를 쓴다. 추가 애니메이션
	세트에 그 클립이 없으면 해당 직업의
	기본 대기를 유지한다. */
	// 판단 1. 캐릭터 생성 미리보기의 기본 대기 자세에는 별도 클립이 있을 수 있다. 일반 대기 애니메이션을 정하기 전에 그 표현부터 확인한다.
	if (m_isCreationPreviewActive && CHARACTER_ANIM::IDLE == eAnim)
	{
		const char_t* pCustomizingIdle = m_pSpec->AnimationClips[ETOUI(CHARACTER_ANIM::CUSTOMIZING_IDLE)];

		if (nullptr != pCustomizingIdle && Set_Animation(pCustomizingIdle, true))
		{
			return true;
		}
	}

	return Set_Animation(Resolve_LocomotionClip(eAnim), isLoop);
}

// m_pBodyModel가 null인 경우 또는 pClipName가 null인 경우 false를 반환한다. pClipName, isLoop, CLIP_BLEND_SECONDS를 m_pBodyModel->Set_Animation에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CCharacter::Set_Animation(const char_t* pClipName, bool_t isLoop)
{
	// 판단 1. m_pBodyModel의 멤버 Set_AnimationSpeed에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pBodyModel || nullptr == pClipName)
	{
		return false;
	}

	m_pBodyModel->Set_AnimationSpeed(1.f);

	return m_pBodyModel->Set_Animation(pClipName, isLoop, CLIP_BLEND_SECONDS);
}

bool_t CCharacter::Play_Skill(int32_t iSkillId, bool_t isCombo)
{
	if (nullptr != m_pChain)
	{
		return false;
	}

	/* 문서는 PlayerSkills 정의마다 정확히 한 행을 둔다. 종류가
	다르면 오래되었거나 잘못 연결된 표현 문서이므로 트라이포드로 대체하지 않는다. */
	const CLIP_CHAIN* pPick = nullptr;

	for (const CLIP_CHAIN& chain : m_Chains)
	{
		// 판단 1. 이번 순회가 찾는 스킬 ID는 iSkillId다. chain.iSkillId가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (chain.iSkillId != iSkillId || chain.isServerStaged != isCombo)
		{
			continue;
		}

		pPick = &chain;
		break;
	}

	if (nullptr == pPick || pPick->stages.empty() || !Start_Clip(pPick->stages[0].clips[0]))
	{
		return false;
	}

	m_pChain = pPick;
	m_iChainStage = 0;
	m_iChainStep = 0;

	return true;
}

bool_t CCharacter::Reload_SkillAnimationBindings()
{
	return Load_ClipChains(true);
}

// 직접 호출 · Create_Character(CharacterSelectShowcase.cpp)
// fDegrees 입력으로 계산한 값을 m_fCreationPreviewYawOffsetDegrees에 저장해 다음 처리에서 사용한다.
void CCharacter::Set_CreationPreviewYawOffset(const f32_t fDegrees)
{
	m_fCreationPreviewYawOffsetDegrees = isfinite(fDegrees) ? fDegrees : 0.f;
}

// 호출 위치 · CCharacter::Set_CreationPreviewActive
const char_t* CCharacter::Resolve_LocomotionClip(const CHARACTER_ANIM eAnim) const
{
	if (CHARACTER_ANIM::IDLE == eAnim || CHARACTER_ANIM::RUN == eAnim)
	{
		if (const VEHICLE_RIDER_ENTRY* pRider = Find_VehicleRider())
		{
			return (CHARACTER_ANIM::IDLE == eAnim ? pRider->idleClip : pRider->runClip).c_str();
		}

		// 각 직업 AnimSet의 pr_itr_02164_idle_1/run_1을 직업과 무관한 공통 이름으로 사용한다.
		if (m_bWaterGunPresentation && m_hasWaterGunClips)
		{
			return CHARACTER_ANIM::IDLE == eAnim ? "watergun_idle" : "watergun_run";
		}
	}

	const char_t* pClipName = m_pSpec->AnimationClips[ETOUI(eAnim)];

	if (CHARACTER_ANIM::IDLE != eAnim && CHARACTER_ANIM::RUN != eAnim)
	{
		return pClipName;
	}

	// 판단 1. 조건을 만족한 시점의 반환값은 pOverride이다. 끝까지 순회한 뒤의 반환값은 pClipName이다.
	for (uint32_t i = 0; i < m_pSpec->iNumStanceLocomotion; ++i)
	{
		const STANCE_LOCOMOTION_SPEC& stance = m_pSpec->pStanceLocomotion[i];

		if (stance.eStance != m_eStance)
		{
			continue;
		}

		const char_t* pOverride = CHARACTER_ANIM::IDLE == eAnim ? stance.pIdleClip : stance.pRunClip;

		if (nullptr != pOverride)
		{
			return pOverride;
		}
	}

	return pClipName;
}

// 호출 위치 · CCharacter::Initialize
bool_t CCharacter::Load_ClipChains(const bool_t reloadSource)
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Character.SkillBindings.Admit");
	if (nullptr == m_pSpec->pAssetName)
	{
		return false;
	}

	vector<string> availableClips;
	availableClips.reserve(m_pBodyModel->Get_NumAnimations());

	for (uint32_t index = 0; index < m_pBodyModel->Get_NumAnimations(); ++index)
	{
		const char_t* clipName = m_pBodyModel->Get_AnimationName(index);

		if (nullptr != clipName)
		{
			availableClips.emplace_back(clipName);
		}
	}

	ANIMATION_SKILL_BINDING_DOCUMENT document;
	string status;
	bool loaded = false;

	if (!reloadSource && LostArk::Shared::Is_Supported_Playable_Character_Class(m_pSpec->eCharacterClass))
	{
		const auto prepared =
			CLoading_Character::Get_PreparedPresentation(m_iPrototypeLevelIndex, m_pSpec->eCharacterClass);

		if (prepared)
		{
			loaded = prepared->HasSkillBindings;
			document = prepared->SkillBindings;
			status = prepared->SkillStatus;
		}
		else
		{
			status = "Character authoring was not prepared with its model prototypes.";
		}
	}
	else
	{
		loaded = CAnimationSkillBindingDocument::Load(
			m_pSpec->pAssetName,
			m_pSpec->eCharacterClass,
			CPlayerSkillCatalog::Get_Skills(),
			availableClips,
			document,
			status);
	}

	if (!loaded)
	{
		OutputDebugStringA(("Character skill animation load failed: " + status + "\n").c_str());
		return false;
	}

	vector<CLIP_CHAIN> stagedChains;
	stagedChains.reserve(document.Bindings.size());

	// 판단 1. stagedStage.clips에 넣을 값은 document.Bindings의 각 항목에서 가져온다.
	for (const ANIMATION_SKILL_BINDING& binding : document.Bindings)
	{
		const PLAYER_SKILL_DEFINITION* definition = CPlayerSkillCatalog::Find_ById(binding.iSkillId);

		// 판단 1-1. definition의 멤버 eSkillKind에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == definition)
		{
			return false;
		}

		CLIP_CHAIN chain{};
		chain.iSkillId = static_cast<int32_t>(binding.iSkillId);

		const bool_t isHold = LostArk::Shared::PLAYER_SKILL_KIND::HOLD == definition->eSkillKind;
		chain.isServerStaged = isHold || LostArk::Shared::PLAYER_SKILL_KIND::COMBO == definition->eSkillKind ||
							   LostArk::Shared::PLAYER_SKILL_KIND::COUNTER == definition->eSkillKind;
		chain.stages.reserve(binding.Stages.size());

		// 판단 1-2. stagedStage.clips에 넣을 값은 binding.Stages의 각 항목에서 가져온다.
		for (const ANIMATION_SKILL_STAGE& stage : binding.Stages)
		{
			CLIP_STAGE stagedStage{};
			stagedStage.clips.reserve(stage.Clips.size());

			for (size_t clipIndex = 0; clipIndex < stage.Clips.size(); ++clipIndex)
			{
				const ANIMATION_SKILL_CLIP& clip = stage.Clips[clipIndex];

				/* 홀드 반복은 중간 단계의 마지막 클립에만
				적용한다. 두 번째 단계는 서버가 버튼 해제를
				확인할 때까지 열린다. 그 앞의 차지 클립은
				각각 한 번씩 재생하고 playMs에
				다음 클립으로 넘긴다. */
				const bool_t isHoldLoop = isHold && 1u == chain.stages.size() && 3u == binding.Stages.size() &&
										  clipIndex + 1u == stage.Clips.size() && !clip.isHoldPose;
				CLIP_STEP stagedStep{clip.strClipName, clip.iPlayMs, clip.fPlayRate, isHoldLoop, clip.iSourceStartMs};
				uint32_t iAnimation = UINT32_MAX;
				f32_t fSourceDurationSeconds = 0.f;

				if (!Resolve_ClipTiming(stagedStep, iAnimation, fSourceDurationSeconds))
				{
					return false;
				}

				stagedStage.clips.push_back(move(stagedStep));
			}

			chain.stages.push_back(move(stagedStage));
		}

		stagedChains.push_back(move(chain));
	}

	if (stagedChains.empty())
	{
		return false;
	}

	if (reloadSource)
	{
		CLoading_Character::Update_PreparedSkillBindings(m_iPrototypeLevelIndex, m_pSpec->eCharacterClass, document);
	}

	if (nullptr != m_pChain)
	{
		m_PendingChains = move(stagedChains);
	}
	else
	{
		m_Chains = move(stagedChains);
	}

	return true;
}

void CCharacter::Load_InteractionAnimationBindings()
{
	if (!m_pSpec || !m_pSpec->pAssetName)
	{
		return;
	}

	const bool clown = m_pSpec == CCharacterCatalog::Find_ClownSpec();
	const filesystem::path relative =
		clown ? filesystem::path("Animation/Authored/KoukuSaydon/Clown.interactionbindings.json")
			  : filesystem::path("Animation/Authored") / m_pSpec->pAssetName /
					(string(m_pSpec->pAssetName) + ".interactionbindings.json");
	const auto path = CProjectDataRoot::Resolve(relative);
	ifstream input(path, ios::binary);
	const string text{istreambuf_iterator<char>(input), istreambuf_iterator<char>()};
	DATA_JSON_VALUE root;
	string status;

	if (!CDataJson::Parse(text, root, status) || !root.Is_Object())
	{
		Report_InteractionBinding(status);
		return;
	}

	const auto* schema = root.Find("schema");
	const auto* version = root.Find("formatVersion");
	const auto* modes = root.Find("modes");

	if (!schema || !schema->Is_String() ||
		schema->Get_String() !=
			(clown ? "lostark.clown-interaction-bindings" : "lostark.character-interaction-bindings") ||
		!version || !version->Is_Number() || version->Get_Number() != 1.0 || !modes || !modes->Is_Array())
	{
		status = "invalid header";
		Report_InteractionBinding(status);
		return;
	}

	if (!clown)
	{
		const auto* characterId = root.Find("characterAssetId");
		const auto* bodyId = root.Find("bodyAssetId");
		const auto* catalog = CActorCatalog::Find_Character(m_pSpec->eCharacterClass);

		if (!catalog || !characterId || !characterId->Is_String() || characterId->Get_String() != m_pSpec->pAssetName ||
			!bodyId || !bodyId->Is_String() || bodyId->Get_String() != catalog->bodyModel)
		{
			status = "character/body identity does not match the admitted catalog";
			Report_InteractionBinding(status);
			return;
		}
	}

	/* movePlayer가 유발한 위치 이동은 서버가 결정한다. 이 선택 항목은
 그 위에 재생할 클립만 지정한다. 변환된 AnimSet이 없는 직업은
 항목을 생략하고 기존 이동 루프를 유지한다. */
	m_hasTerrainJumpClip = false;

	if (const auto* jump = root.Find("terrainJump"))
	{
		const auto* clip = jump->Is_Object() ? jump->Find("clip") : nullptr;

		// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 clip의 JSON 형식을 먼저 확인한다.
		if (!clip || !clip->Is_String() || clip->Get_String().empty())
		{
			status = "invalid terrainJump clip";
			Report_InteractionBinding(status);
			return;
		}

		CLIP_STEP step{};
		step.clip = clip->Get_String();
		step.loop = false;
		step.playRate = 1.f;

		if (const auto* rate = jump->Find("playRate"))
		{
			if (!rate->Is_Number() || !isfinite(rate->Get_Number()) || rate->Get_Number() <= 0.0 ||
				rate->Get_Number() > 8.0)
			{
				status = "invalid terrainJump play rate";
				Report_InteractionBinding(status);
				return;
			}

			step.playRate = static_cast<float>(rate->Get_Number());
		}

		uint32_t animation;
		float duration;

		if (!Resolve_ClipTiming(step, animation, duration))
		{
			status = "model has no clip " + step.clip;
			Report_InteractionBinding(status);
			return;
		}

		m_TerrainJumpClip = move(step);
		m_hasTerrainJumpClip = true;
	}

	/* 발탄 Stage_3의 TrackMove 위치는 서버가 결정한다.
    선택 클립 두 개는 서버의 WALL_CLIMB 동작을 원본
    플레이어 클립에 대응시킨다. 일반 movePlayer 횡단은 기존처럼
    terrainJump를 한 번 재생하도록 분리한다. */
	m_hasWallClimbClips = false;
	m_WallClimbLoopClip = {};
	m_WallClimbEndClip = {};
	m_fWallClimbEndStartSeconds = 4.f;

	if (const auto* wallClimb = root.Find("wallClimb"))
	{
		if (!wallClimb->Is_Object())
		{
			status = "invalid wallClimb binding";
			Report_InteractionBinding(status);
			return;
		}

		const auto* endStart = wallClimb->Find("endStartSeconds");

		if (!endStart || !endStart->Is_Number() || !isfinite(endStart->Get_Number()) || endStart->Get_Number() <= 0.0 ||
			endStart->Get_Number() >= 10.0 ||
			!Read_WallClimbStep(status, wallClimb->Find("loop"), true, m_WallClimbLoopClip) ||
			!Read_WallClimbStep(status, wallClimb->Find("end"), false, m_WallClimbEndClip))
		{
			if (status.empty())
			{
				status = "invalid wallClimb timing";
			}

			Report_InteractionBinding(status);
			return;
		}

		uint32_t loopAnimation = UINT32_MAX, endAnimation = UINT32_MAX;
		float loopDuration = 0.f, endDuration = 0.f;

		if (!Resolve_ClipTiming(m_WallClimbLoopClip, loopAnimation, loopDuration) ||
			!Resolve_ClipTiming(m_WallClimbEndClip, endAnimation, endDuration))
		{
			status = "model has no wallClimb clip";
			Report_InteractionBinding(status);
			return;
		}

		m_fWallClimbEndStartSeconds = static_cast<float>(endStart->Get_Number());
		m_hasWallClimbClips = true;
	}

	array<vector<CLIP_STEP>, 5> staged;
	array<vector<vector<ANIMATION_EFFECT_CUE>>, 5> effects;
	array<vector<vector<INTERACTION_SOUND_CUE>>, 5> sounds;

	for (const auto& mode : modes->Get_Array())
	{
		const auto* name = mode.Find("mode");
		const auto* skills = mode.Find("skills");

		if (!name || !name->Is_String() || !skills || !skills->Is_Array())
		{
			status = "invalid mode";
			Report_InteractionBinding(status);
			return;
		}

		const auto& id = name->Get_String();
		const size_t index = id == "POLYMORPH" ? 1u : id == "MARIO" ? 2u : id == "DANCE" ? 3u : id == "MAZE" ? 4u : 0u;

		if (!index || (!clown && index != 4u) || !staged[index].empty() || skills->Get_Array().empty() ||
			skills->Get_Array().size() > 4u)
		{
			status = "unknown, empty or duplicate mode";
			Report_InteractionBinding(status);
			return;
		}

		for (const auto& skill : skills->Get_Array())
		{
			const auto* clip = skill.Find("clip");

			if (!clip || !clip->Is_String() || clip->Get_String().empty())
			{
				status = "missing clip";
				Report_InteractionBinding(status);
				return;
			}

			CLIP_STEP step{};
			step.clip = clip->Get_String();
			step.loop = false;
			step.playRate = 1.f;

			if (const auto* rate = skill.Find("playRate"))
			{
				if (!rate->Is_Number() || !isfinite(rate->Get_Number()) || rate->Get_Number() <= 0.0 ||
					rate->Get_Number() > 8.0)
				{
					status = "invalid play rate";
					Report_InteractionBinding(status);
					return;
				}

				step.playRate = static_cast<float>(rate->Get_Number());
			}

			uint32_t animation;
			float duration;

			if (!Resolve_ClipTiming(step, animation, duration))
			{
				status = "model has no clip " + step.clip;
				Report_InteractionBinding(status);
				return;
			}

			vector<ANIMATION_EFFECT_CUE> cues;

			if (!Read_InteractionEffectCues(skill, step.clip, cues, status))
			{
				Report_InteractionBinding(status);
				return;
			}

			vector<INTERACTION_SOUND_CUE> soundCues;

			if (const auto* entries = skill.Find("soundCues"))
			{
				if (!clown || !entries->Is_Array() || entries->Get_Array().size() > 16u)
				{
					status = "invalid interaction sound cues";
					Report_InteractionBinding(status);
					return;
				}

				// 판단 2. soundCues에 넣을 값은 entries->Get_Array()의 각 항목에서 가져온다.
				for (const auto& entry : entries->Get_Array())
				{
					const auto* event = entry.Find("event");
					const auto* at = entry.Find("startMs");

					// 판단 2-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 event의 JSON 형식을 먼저 확인한다.
					if (!event || !event->Is_String() || event->Get_String().empty() || !at || !at->Is_Number() ||
						!isfinite(at->Get_Number()) || at->Get_Number() < 0.0 || at->Get_Number() > duration * 1000.0 ||
						floor(at->Get_Number()) != at->Get_Number())
					{
						status = "invalid interaction sound event/time";
						Report_InteractionBinding(status);
						return;
					}

					soundCues.push_back({event->Get_String(), static_cast<uint32_t>(at->Get_Number())});
				}
			}

			sounds[index].push_back(move(soundCues));
			effects[index].push_back(move(cues));
			staged[index].push_back(move(step));
		}
	}

	m_InteractionClips = move(staged);
	m_InteractionEffectCues = move(effects);
	m_InteractionSoundCues = move(sounds);

	// 등록한 빈 저작 슬롯은 사용자가 이펙트를 지정할 때까지 재생하지 않는다.
	// 이후 Effect Tool에서 저장하면 같은 준비 대상의 내용을 교체한다.
	vector<string> targets;

	for (const auto& mode : m_InteractionEffectCues)
	{
		for (const auto& action : mode)
		{
			for (const auto& cue : action)
			{
				if (const auto& id = cue.strEffectAssetId; CEffectCatalog::Contains(id))
				{
					const auto document = CEffectCatalog::Find(id);

					if (document && CEffectDocumentCodec::Validate_Drawable(*document, status) &&
						find(targets.begin(), targets.end(), id) == targets.end())
					{
						targets.push_back(id);
					}
				}
			}
		}
	}

	if (!targets.empty())
	{
		vector<string> admitted;

		if (!CEffectPresentationService::Queue_ProductTargets_Priority(targets, admitted, status))
		{
			OutputDebugStringA(("[Interaction] Effect preparation isolated: " + status + "\n").c_str());
		}
	}
}

void CCharacter::Commit_PendingClipChains()
{
	// 판단 1. m_pChain가 유효한 경우 또는 m_PendingChains가 비어 있는 경우 이 단계에서 반환한다. m_PendingChains의 내용을 m_Chains로 이동해 보관한다. m_PendingChains에 empty를 전달한다.
	if (nullptr != m_pChain || m_PendingChains.empty())
	{
		return;
	}

	m_Chains = move(m_PendingChains);
}

bool_t CCharacter::Start_Clip(const CLIP_STEP& Step)
{
	uint32_t iAnimation = UINT32_MAX;
	f32_t fSourceDurationSeconds = 0.f;

	// 판단 1. m_pBodyModel->Get_AnimationTickPerSecond도 iAnimation를 사용하므로 먼저 Resolve_ClipTiming의 결과를
	// 확인한다. 이 경우에는 false를 반환한다.
	if (!Resolve_ClipTiming(Step, iAnimation, fSourceDurationSeconds) || !Set_Animation(Step.clip.c_str(), Step.loop))
	{
		return false;
	}

	const f32_t fTicksPerSecond = m_pBodyModel->Get_AnimationTickPerSecond(iAnimation);
	const f32_t fSourceStartTicks = static_cast<f32_t>(Step.sourceStartMs) * 0.001f * fTicksPerSecond;

	if (!m_pBodyModel->Set_AnimTrackPosition(iAnimation, fSourceStartTicks))
	{
		return false;
	}

	if (0u != Step.sourceStartMs)
	{
		m_pBodyModel->Play_Animation(0.f);
	}

	m_pBodyModel->Set_AnimationSpeed(Step.playRate);

	return true;
}

// 호출 위치 · CCharacter::Apply_NetworkAction
// Clips가 비어 있는 경우 false를 반환한다. 입력 fActionAgeSeconds와 Timings, Sample를 CActionPresentationTimeline::Resolve_Sample에 전달한다.
bool_t CCharacter::Seek_ActiveStageForward(const f32_t fActionAgeSeconds)
{
	// 판단 1. fActionAgeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (nullptr == m_pChain || nullptr == m_pBodyModel || m_iChainStage < 0 ||
		m_iChainStage >= static_cast<int32_t>(m_pChain->stages.size()) || !isfinite(fActionAgeSeconds) ||
		fActionAgeSeconds < 0.f)
	{
		return false;
	}

	const vector<CLIP_STEP>& Clips = m_pChain->stages[m_iChainStage].clips;

	// 판단 2. Clips에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (Clips.empty())
	{
		return false;
	}

	vector<ACTION_PRESENTATION_CLIP_TIMING> Timings;
	vector<uint32_t> Animations;

	// 판단 3. CActionPresentationTimeline::Resolve_Sample도 Timings를 사용하므로 먼저 Build_ActiveStageTimeline의
	// 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Build_ActiveStageTimeline(Timings, &Animations))
	{
		return false;
	}

	ACTION_PRESENTATION_SAMPLE Sample;

	// 판단 4. Sample.iClipIndex를 Clips의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (!CActionPresentationTimeline::Resolve_Sample(Timings, fActionAgeSeconds, Sample) ||
		Sample.iClipIndex >= Clips.size() || Sample.iClipIndex >= Animations.size())
	{
		return false;
	}

	const CLIP_STEP& Step = Clips[Sample.iClipIndex];
	const uint32_t iAnimation = Animations[Sample.iClipIndex];

	if (!Start_Clip(Step))
	{
		return false;
	}

	const f32_t fTicksPerSecond = m_pBodyModel->Get_AnimationTickPerSecond(iAnimation);
	const f32_t fTrackPosition = Sample.fClipSourceTimeSeconds * fTicksPerSecond;

	if (!m_pBodyModel->Set_AnimTrackPosition(iAnimation, fTrackPosition))
	{
		return false;
	}

	m_pBodyModel->Play_Animation(0.f);
	m_iChainStep = static_cast<int32_t>(Sample.iClipIndex);

	return true;
}

// UINT32_MAX 값이 iOutAnimation와 같은 경우 false를 반환한다. UINT32_MAX 값을 인자 iOutAnimation에 기록한다. 0.f 값을 fOutSourceDurationSeconds에 대응시켜 기록한다.
bool_t CCharacter::Resolve_ClipTiming(
	const CLIP_STEP& Step, uint32_t& iOutAnimation, f32_t& fOutSourceDurationSeconds) const
{
	iOutAnimation = UINT32_MAX;
	fOutSourceDurationSeconds = 0.f;

	// 판단 1. Step.playRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (nullptr == m_pBodyModel || Step.clip.empty() || !isfinite(Step.playRate) || Step.playRate <= 0.f)
	{
		return false;
	}

	for (uint32_t iAnimation = 0u; iAnimation < m_pBodyModel->Get_NumAnimations(); ++iAnimation)
	{
		const char_t* pName = m_pBodyModel->Get_AnimationName(iAnimation);

		if (nullptr != pName && Step.clip == pName)
		{
			iOutAnimation = iAnimation;
			break;
		}
	}

	if (UINT32_MAX == iOutAnimation)
	{
		return false;
	}

	f32_t fPosition = 0.f;
	f32_t fDuration = 0.f;
	const f32_t fTicksPerSecond = m_pBodyModel->Get_AnimationTickPerSecond(iOutAnimation);

	if (!m_pBodyModel->Get_AnimationProgress(iOutAnimation, fPosition, fDuration) || !isfinite(fDuration) ||
		fDuration <= 0.f || !isfinite(fTicksPerSecond) || fTicksPerSecond <= 0.f)
	{
		return false;
	}

	fOutSourceDurationSeconds = fDuration / fTicksPerSecond;

	const f32_t fSourceStartSeconds = static_cast<f32_t>(Step.sourceStartMs) * 0.001f;

	return isfinite(fOutSourceDurationSeconds) && fOutSourceDurationSeconds > 0.f && isfinite(fSourceStartSeconds) &&
		   fSourceStartSeconds >= 0.f && fSourceStartSeconds < fOutSourceDurationSeconds;
}

bool_t CCharacter::Build_ActiveStageTimeline(
	vector<ACTION_PRESENTATION_CLIP_TIMING>& OutTimings, vector<uint32_t>* pOutAnimations) const
{
	OutTimings.clear();

	// 판단 1. pOutAnimations의 참조를 얻은 경우에만 멤버 clear에 접근한다.
	if (nullptr != pOutAnimations)
	{
		pOutAnimations->clear();
	}

	// 판단 2. m_pChain의 멤버 stages에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pChain || m_iChainStage < 0 || m_iChainStage >= static_cast<int32_t>(m_pChain->stages.size()))
	{
		return false;
	}

	const vector<CLIP_STEP>& Clips = m_pChain->stages[m_iChainStage].clips;
	OutTimings.reserve(Clips.size());

	if (nullptr != pOutAnimations)
	{
		pOutAnimations->reserve(Clips.size());
	}

	// 판단 3. OutTimings에 넣을 값은 Clips의 각 항목에서 가져온다.
	for (const CLIP_STEP& Step : Clips)
	{
		uint32_t iAnimation = UINT32_MAX;
		f32_t fModelSourceDurationSeconds = 0.f;

		// 판단 3-1. OutTimings.push_back도 fModelSourceDurationSeconds를 사용하므로 먼저 Resolve_ClipTiming의 결과를 확인한다.
		// 이 경우에는 false를 반환한다.
		if (!Resolve_ClipTiming(Step, iAnimation, fModelSourceDurationSeconds))
		{
			OutTimings.clear();

			// 판단 3-1-1. pOutAnimations의 참조를 얻은 경우에만 멤버 clear에 접근한다.
			if (nullptr != pOutAnimations)
			{
				pOutAnimations->clear();
			}

			return false;
		}

		OutTimings.push_back(
			{fModelSourceDurationSeconds,
			 Step.playMs,
			 Step.playRate,
			 Step.loop,
			 static_cast<f32_t>(Step.sourceStartMs) * 0.001f});

		// 판단 3-2. pOutAnimations의 참조를 얻은 경우에만 멤버 push_back에 접근한다.
		if (nullptr != pOutAnimations)
		{
			pOutAnimations->push_back(iAnimation);
		}
	}

	return !OutTimings.empty();
}

bool_t CCharacter::Is_ClipFinished() const
{
	// 판단 1. m_pBodyModel의 멤버 Get_CurrentAnimIndex에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pBodyModel)
	{
		return false;
	}

	const uint32_t iAnimation = m_pBodyModel->Get_CurrentAnimIndex();
	f32_t fPosition = 0.f;
	f32_t fDuration = 0.f;

	if (!m_pBodyModel->Get_AnimationProgress(iAnimation, fPosition, fDuration))
	{
		return false;
	}

	if (fDuration <= 0.f)
	{
		return false;
	}

	f32_t fLimit = fDuration;

	if (nullptr != m_pChain && m_iChainStage >= 0 && m_iChainStage < static_cast<int32_t>(m_pChain->stages.size()) &&
		m_iChainStep >= 0 && m_iChainStep < static_cast<int32_t>(m_pChain->stages[m_iChainStage].clips.size()))
	{
		const CLIP_STEP& Step = m_pChain->stages[m_iChainStage].clips[m_iChainStep];
		const f32_t fTicksPerSecond = m_pBodyModel->Get_AnimationTickPerSecond(iAnimation);

		if (0u != Step.playMs && isfinite(fTicksPerSecond) && fTicksPerSecond > 0.f)
		{
			fLimit = (min)(fDuration, static_cast<f32_t>(Step.sourceStartMs + Step.playMs) * 0.001f * fTicksPerSecond);
		}
	}

	/* CAnimation이 비반복 클립 종료를 판단하는 것과 같은 기준을 사용한다. 트랙 위치는
	끝에 고정하지 않고 종료 지점을 지나도록 둔다. */
	return fPosition >= fLimit;
}

void CCharacter::Update_Chain()
{
	if (nullptr == m_pChain || !Is_ClipFinished())
	{
		return;
	}

	/* 단계가 있는 스킬도 한 번의 입력으로 그 단계 전체가 승인된다. 같은 단계
	안의 클립은 끝까지 차례로 재생한다. */
	const vector<CLIP_STEP>& clips = m_pChain->stages[m_iChainStage].clips;

	if (m_iChainStep + 1 < static_cast<int32_t>(clips.size()))
	{
		++m_iChainStep;
		Start_Clip(clips[m_iChainStep]);
		return;
	}

	/* 콤보는 서버가 다음 단계를 확정할 때까지 현재 단계의 마지막 클립을
	유지한다. 다른 모드는 자체적으로 끝까지 진행한다. */
	if (m_pChain->isServerStaged)
	{
		return;
	}

	/* 저작 클립이 서버 동작보다 짧으면 복제된 동작이
	NONE이 될 때까지 마지막 자세를 유지한다. 서버 동작이
	끝나기 전에 이동 자세로 돌아가는 일을 막는다. */
	// 판단 1. m_iChainStep 갱신에 필요한 m_iChainStage의 조건을 먼저 확인한다. m_iChainStage + 1 >=
	// static_cast<int32_t>(m_pChain->stages.size())인 경우에는 이 호출을 끝낸다.
	if (m_iChainStage + 1 >= static_cast<int32_t>(m_pChain->stages.size()))
	{
		return;
	}

	++m_iChainStage;
	m_iChainStep = 0;
	Start_Clip(m_pChain->stages[m_iChainStage].clips[0]);
}

void CCharacter::Update_KnockdownPresentation()
{
	if (KNOCKDOWN_STEP::NONE == m_eKnockdownStep || KNOCKDOWN_STEP::DOWN == m_eKnockdownStep || !Is_ClipFinished())
	{
		return;
	}

	if (KNOCKDOWN_STEP::FALLING == m_eKnockdownStep)
	{
		if (m_isKnockbackAirborne)
		{
			return; // 공중 자세는 서버가 착지를 확정한 순간에만 해제한다.
		}

		if (Set_Animation(CHARACTER_ANIM::KNOCKDOWN_LAND, false))
		{
			m_eKnockdownStep = KNOCKDOWN_STEP::LANDING;
		}
		else
		{
			m_eKnockdownStep = KNOCKDOWN_STEP::DOWN;
		}

		return;
	}

	// 판단 1. KNOCKDOWN_STEP::LANDING 상태에 들어온 경우의 동작은 Set_Animation 호출로 처리한다.
	if (KNOCKDOWN_STEP::LANDING == m_eKnockdownStep)
	{
		/* 누운 자세 반복 클립이 없는 직업은 착지 클립의 마지막 자세를 유지한다. */
		Set_Animation(CHARACTER_ANIM::DOWN_LOOP, true);
		m_eKnockdownStep = KNOCKDOWN_STEP::DOWN;
		return;
	}

	if (KNOCKDOWN_STEP::STANDUP == m_eKnockdownStep)
	{
		m_eKnockdownStep = KNOCKDOWN_STEP::NONE;
		Set_Animation(m_isMoving ? CHARACTER_ANIM::RUN : CHARACTER_ANIM::IDLE, true);
	}
}

NS_END
