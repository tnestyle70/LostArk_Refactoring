#include "EstherSummon.h"
#include "Client_StdDefines.h"
#include "EffectV2_Runtime.h"
#include "Effect_Presentation.h"
#include "RuntimeAssetRoot.h"
#include "SoundCueCatalog.h"
#include "HitAreaWire.h"
#include "GameInstance.h"
#include "Model.h"
#include "Shader.h"
#include "Transform.h"
#include <random>

NS_BEGIN(Client)
// descriptor.fOutlineWidth 값을 m_fOutlineWidth에 대응시켜 기록한다.
HRESULT CEstherSummon::Initialize_Presentation(const ACTOR_DESC& descriptor)
{
	m_fOutlineWidth = descriptor.fOutlineWidth;
	m_vOutlineColor = descriptor.vOutlineColor;

	return S_OK;
}

// 애니메이션이 시작하면 실제 클립에 연결한 행동 이펙트 큐를 재생 대기 상태로 만든다.
void CEstherSummon::On_AnimationStarted(const char_t* clip, bool_t)
{
	Arm_ActionEffectCues(clip);
}

// 입력 delta를 Update_ActionEffectCues에 전달한다.
void CEstherSummon::After_AnimationUpdate(f32_t delta)
{
	Update_ActionEffectCues(delta);
}

// 입력 delta를 Draw_EstherStrikeDebug에 전달한다.
void CEstherSummon::Submit_PresentationDebug(f32_t delta)
{
#ifdef _DEBUG
	Draw_EstherStrikeDebug(delta);
#endif
}

// 셰이더의 "g_OutlineWidth", "g_OutlineColor" 슬롯을 현재 그리기 입력으로 바인딩한다. m_fOutlineWidth는 "g_OutlineWidth"에 전달한다.
HRESULT CEstherSummon::Render_Attachments()
{
	const uint32_t iNumMeshes = m_pModelCom->Get_NumMeshes();

	// 판단 1. 외곽선 두께가 있을 때만 해당 패스의 셰이더 입력이 필요하다. 일반 부착물 재질의 제출과 나눠 처리한다.
	if (m_fOutlineWidth > 0.f)
	{
		/* Pass 3 of the esther shader: front-culled hull pushed along the
		skinned normal, stencil-tested against the body drawn just above. */
		if (FAILED(m_pShaderCom->Bind_RawValue("g_OutlineWidth", &m_fOutlineWidth, sizeof(m_fOutlineWidth))) ||
			FAILED(m_pShaderCom->Bind_RawValue("g_OutlineColor", &m_vOutlineColor, sizeof(m_vOutlineColor))))
		{
			return E_FAIL;
		}

		for (uint32_t i = 0; i < iNumMeshes; ++i)
		{
			if (FAILED(Bind_DeferredMaterialInputs(*m_pModelCom, m_pShaderCom, i, {}, &m_HitFlash)) ||
				FAILED(m_pModelCom->Bind_BoneMatrices(m_pShaderCom, "g_BoneMatrices", i)) ||
				FAILED(m_pShaderCom->Begin(3)) || FAILED(m_pModelCom->Render(i)))
			{
				return E_FAIL;
			}
		}
	}

	return S_OK;
}

// archetype가 비어 있는 경우 이 단계에서 반환한다. pClipName 값을 m_NpcActionEffectState.strClip에 기록한다. 0.f 값을 m_fDebugEstherStrikeAgeSeconds에 대응시켜 기록한다.
void CEstherSummon::Arm_ActionEffectCues(const char_t* pClipName)
{
	/* A new action edge is an explicit kill of the previous occurrence: its
	uncut sounds do not belong to this one. */
	Release_ActionEffectCues();
	m_NpcActionEffectState.Reset();
	m_strNpcActionEffectArchetype.clear();

	if (nullptr == pClipName || '\0' == pClipName[0])
	{
		return;
	}

	/* One identity for both presentation documents: an NPC without an explicit
	binding owner resolves its archetype from the model tag, exactly as the
	existing binding path does. */
	const string archetype = CEffectV2Runtime::Resolve_ArchetypeId(
		EFFECT_V2_TARGET::From_Actor(static_pointer_cast<CActorObject>(shared_from_this())));

	if (archetype.empty())
	{
		return;
	}
#ifdef _DEBUG
	m_pDebugEstherStrike = LostArk::Shared::EstherStrike::Find_ByArchetype(archetype.c_str());
	m_pDebugEstherGuard = LostArk::Shared::EstherStrike::Find_GuardByArchetype(archetype.c_str());
	m_pDebugEstherZone = LostArk::Shared::EstherStrike::Find_ZoneByArchetype(archetype.c_str());
	m_fDebugEstherStrikeAgeSeconds = 0.f;
#endif
	string status;

	// 판단 1. m_strNpcActionEffectArchetype 갱신은 Load 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수
	// 없다.
	if (!CNpcActionEffectCueDocument::Load(archetype, status))
	{
		OutputDebugStringA(("[Npc] Action Effect cues rejected for " + archetype + ": " + status + "\n").c_str());
		return;
	}

	if (!CNpcActionEffectCueDocument::Has_Clip(archetype, pClipName))
	{
		return;
	}

	/* Product spawn only consumes prepared targets, so register this
	archetype's documents once. Preparation settles on later frame seams;
	a cue whose target is not ready yet is isolated by Spawn itself. */
	if (!m_bNpcActionEffectTargetsQueued)
	{
		m_bNpcActionEffectTargetsQueued = true;
		vector<string> targets, admitted;

		for (const NPC_ACTION_EFFECT_CUE& cue : CNpcActionEffectCueDocument::Get_Cues(archetype))
		{
			if (std::find(targets.begin(), targets.end(), cue.strEffectAssetId) == targets.end())
			{
				targets.push_back(cue.strEffectAssetId);
			}
		}

		if (!targets.empty() && !CEffectPresentationService::Queue_ProductTargets_Priority(targets, admitted, status))
		{
			OutputDebugStringA(
				("[Npc] Action Effect targets rejected for " + archetype + ": " + status + "\n").c_str());
		}
	}

	m_strNpcActionEffectArchetype = archetype;
	m_NpcActionEffectState.strClip = pClipName;
	m_NpcActionEffectState.bActive = true;
	++m_iNpcActionEffectOccurrence;
}

// 호출 위치 · CEstherSummon::After_AnimationUpdate
// fTimeDelta가 유한하지 않은 경우 또는 fTimeDelta 값이 0.f 미만인 경우 이 단계에서 반환한다. live 항목을 m_NpcActionEffectState.LiveCues 끝에 추가해 수집한 순서를 보존한다.
void CEstherSummon::Update_ActionEffectCues(const f32_t fTimeDelta)
{
	if (!std::isfinite(fTimeDelta) || fTimeDelta < 0.f)
	{
		return;
	}

	const bool_t bCursorActive = m_NpcActionEffectState.bActive && nullptr != m_pTransformCom;

	/* A sound cut age can fall after the last notify of the clip, so the clock
	keeps running while any stop is still pending even once the cursor is
	exhausted. Without this the final sound would never be cut. */
	bool_t bPendingStop = false;

	for (const NPC_ACTION_EFFECT_LIVE_CUE& live : m_NpcActionEffectState.LiveCues)
	{
		if (0u != live.iSoundHandle && live.fSoundStopAtSeconds > 0.f)
		{
			bPendingStop = true;
		}
	}

	if (!bCursorActive && !bPendingStop)
	{
		return;
	}

	m_NpcActionEffectState.fElapsedSeconds += fTimeDelta;

	// 판단 1. m_NpcActionEffectState.LiveCues에는 개별 적용 대상이 들어 있다. live.iSoundHandle 갱신은 그 목록에서 꺼낸 항목마다
	// 수행한다.
	for (NPC_ACTION_EFFECT_LIVE_CUE& live : m_NpcActionEffectState.LiveCues)
	{
		if (0u == live.iSoundHandle || live.fSoundStopAtSeconds <= 0.f ||
			m_NpcActionEffectState.fElapsedSeconds < live.fSoundStopAtSeconds)
		{
			continue;
		}

		CGameInstance::Get().Stop_SoundCue(live.iSoundHandle);
		live.iSoundHandle = 0u;
		live.fSoundStopAtSeconds = 0.f;
	}

	if (!bCursorActive)
	{
		return;
	}

	const auto& cues = CNpcActionEffectCueDocument::Get_Cues(m_strNpcActionEffectArchetype);
	const uint32_t iLevel = CGameInstance::Get().Get_CurrentLevelID();

	while (m_NpcActionEffectState.iNextCue < cues.size())
	{
		const NPC_ACTION_EFFECT_CUE& cue = cues[m_NpcActionEffectState.iNextCue];

		if (cue.strClip != m_NpcActionEffectState.strClip)
		{
			++m_NpcActionEffectState.iNextCue;
			continue;
		}

		const f32_t fDue = static_cast<f32_t>(cue.iStartMs) * 0.001f;

		if (m_NpcActionEffectState.fElapsedSeconds < fDue)
		{
			break;
		}

		++m_NpcActionEffectState.iNextCue;

		/* Catch a cue the frame overshot so a long frame still starts it at
		its authored phase instead of from zero. */
		const f32_t fAge = m_NpcActionEffectState.fElapsedSeconds - fDue;
		NPC_ACTION_EFFECT_LIVE_CUE live;

		if (!cue.strEffectAssetId.empty())
		{
			EFFECT_LEVEL_PLACEMENT_SPAWN_DESC desc;
			desc.iLevelIndex = iLevel;
			desc.strPlacementId = cue.strCueId + ":" + std::to_string(m_iNpcActionEffectOccurrence);
			desc.strEffectAssetId = cue.strEffectAssetId;
			desc.RootWorld = *m_pTransformCom->Get_WorldMatrixPtr();
			desc.pAnchorOwner = static_pointer_cast<CActorObject>(shared_from_this());
			desc.fInitialSampleTimeSeconds = fAge;
			EFFECT_WORLD_ROOT_HANDLE handle;
			string status;

			if (!CEffectPresentationService::Spawn_LevelPlacement(desc, handle, status))
			{
				OutputDebugStringA(("[Npc] Action Effect cue isolated: " + cue.strCueId + " " + status + "\n").c_str());
			}
		}

		if (!cue.strSoundEvent.empty())
		{
			Play_ActionEffectCueSound(cue, fDue, fAge, live);
		}

		/* Only a cue that actually started something is tracked, so teardown
		never stops a handle it does not own. */
		if (0u != live.iSoundHandle)
		{
			m_NpcActionEffectState.LiveCues.push_back(live);
		}
	}

	if (m_NpcActionEffectState.iNextCue >= cues.size())
	{
		m_NpcActionEffectState.bActive = false;
	}
}

// m_NpcActionEffectState.LiveCues에 보관한 항목을 비운다.
void CEstherSummon::Release_ActionEffectCues()
{
	for (const NPC_ACTION_EFFECT_LIVE_CUE& live : m_NpcActionEffectState.LiveCues)
	{
		if (0u != live.iSoundHandle)
		{
			CGameInstance::Get().Stop_SoundCue(live.iSoundHandle);
		}
	}

	m_NpcActionEffectState.LiveCues.clear();
}

// 호출 위치 · CEstherSummon::Update_ActionEffectCues
// variants가 비어 있는 경우 이 단계에서 반환한다. CGameInstance::Get().Play_SoundCue에 path.wstring(), 1.f, iAgeMs를 전달해 음향 재생을 요청한다.
void CEstherSummon::Play_ActionEffectCueSound(
	const NPC_ACTION_EFFECT_CUE& cue,
	const f32_t fDueSeconds,
	const f32_t fAgeSeconds,
	NPC_ACTION_EFFECT_LIVE_CUE& live)
{
	/* The source chooses between two events by the actor's DLChar. The model
	tag carries that identity here, so the alternate event wins only when the
	tag ends with the recorded suffix. Exactly one of the two ever plays. */
	const string* pEvent = &cue.strSoundEvent;

	if (!cue.strSoundEventAlternate.empty() && !cue.strSoundAlternateModelTagSuffix.empty())
	{
		wstring wide;
		wide.reserve(cue.strSoundAlternateModelTagSuffix.size());

		// 판단 1. wide에 넣을 값은 cue.strSoundAlternateModelTagSuffix의 각 항목에서 가져온다.
		for (const char_t character : cue.strSoundAlternateModelTagSuffix)
		{
			wide.push_back(static_cast<wchar_t>(static_cast<unsigned char>(character)));
		}

		if (m_strModelTag.size() >= wide.size() && !wide.empty() &&
			0 == m_strModelTag.compare(m_strModelTag.size() - wide.size(), wide.size(), wide))
		{
			pEvent = &cue.strSoundEventAlternate;
		}
	}

	const auto& variants = CSoundCueCatalog::Find_Variants(cue.strSoundClass, *pEvent);

	if (variants.empty())
	{
		return;
	}

	/* Equal weight, avoid repeat 1, keyed by asset id so catalog reordering
	never leaves a stale index behind. */
	vector<size_t> eligible;

	for (size_t i = 0u; i < variants.size(); ++i)
	{
		if (variants[i] != m_strLastActionEffectSoundAsset)
		{
			eligible.push_back(i);
		}
	}

	if (eligible.empty())
	{
		for (size_t i = 0u; i < variants.size(); ++i)
		{
			eligible.push_back(i);
		}
	}

	static std::mt19937 random(std::random_device{}());
	std::uniform_int_distribution<size_t> choose(0u, eligible.size() - 1u);
	const size_t variant = eligible[choose(random)];

	m_strLastActionEffectSoundAsset = variants[variant];

	/* A frame that overshot the notify starts the cue already aged, so a late
	join never replays a one-shot from its beginning. */
	const f32_t fClampedAge = std::clamp(fAgeSeconds, 0.f, 600.f);
	const uint32_t iAgeMs = static_cast<uint32_t>(fClampedAge * 1000.f);
	const auto path = CRuntimeAssetRoot::Resolve(variants[variant]);
	live.iSoundHandle = CGameInstance::Get().Play_SoundCue(path.wstring(), 1.f, iAgeMs);

	/* The source duration is min(media length, action remainder): a positive
	value cuts the sound at the action edge instead of letting it run on. */
	if (0u != live.iSoundHandle && 0u != cue.iDurationMs)
	{
		live.fSoundStopAtSeconds = fDueSeconds + static_cast<f32_t>(cue.iDurationMs) * 0.001f;
	}
}

// device, context를 기반 클래스 CActorObject의 생성자에 그대로 넘긴다. 공통 인스턴스 상태의 초기화는 기반 클래스가 맡는다.
CEstherSummon::CEstherSummon(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
	: CActorObject(device, context)
{
}

CEstherSummon::~CEstherSummon()
{
	Release_ActionEffectCues();
}
NS_END
// 호출 위치 · CEstherSummon::Submit_PresentationDebug
// m_isSkillHitAreaDebugVisible 조건이 꺼진 경우 이 단계에서 반환한다. CHitAreaWire::Draw에 Root, Shape, ESTHER_HIT_COLOR_RGBA를 인자로 전달한다.
#ifdef _DEBUG
void CEstherSummon::Draw_EstherStrikeDebug(const f32_t fTimeDelta)
{
	if ((nullptr == m_pDebugEstherStrike && nullptr == m_pDebugEstherGuard && nullptr == m_pDebugEstherZone) ||
		nullptr == m_pTransformCom)
	{
		return;
	}

	m_fDebugEstherStrikeAgeSeconds += fTimeDelta;

	if (!m_isSkillHitAreaDebugVisible)
	{
		return;
	}

	constexpr uint32_t ESTHER_HIT_COLOR_RGBA = 255u | (70u << 8) | (60u << 16) | (255u << 24);
	constexpr uint32_t ESTHER_GUARD_COLOR_RGBA = 80u | (220u << 8) | (120u << 16) | (255u << 24);
	constexpr f32_t VISIBLE_WINDOW_MS = 300.f;
	constexpr f32_t GUARD_VISIBLE_WINDOW_MS = 1000.f;
	const f32_t fAgeMs = m_fDebugEstherStrikeAgeSeconds * 1000.f;
	const float4x4_t& World = *m_pTransformCom->Get_WorldMatrixPtr();

	// 판단 1. m_pDebugEstherGuard의 참조를 얻은 경우에만 멤버 iGrantTimeMs에 접근한다.
	if (nullptr != m_pDebugEstherGuard)
	{
		const f32_t fGrantMs = static_cast<f32_t>(m_pDebugEstherGuard->iGrantTimeMs);

		if (fAgeMs >= fGrantMs && fAgeMs <= fGrantMs + GUARD_VISIBLE_WINDOW_MS)
		{
			HIT_AREA_SHAPE Shape{};
			Shape.iAreaType = LostArk::Shared::EstherStrike::AREA_CIRCLE;
			Shape.iAreaRange = static_cast<int32_t>(std::lround(m_pDebugEstherGuard->fRadiusM * 100.f));
			Shape.iAreaOffsetX = static_cast<int32_t>(std::lround(m_pDebugEstherGuard->fOffsetForwardM * 100.f));
			CHitAreaWire::Draw(World, Shape, ESTHER_GUARD_COLOR_RGBA);
		}
	}

	if (nullptr != m_pDebugEstherZone)
	{
		const f32_t fStartMs = static_cast<f32_t>(m_pDebugEstherZone->iStartMs);

		if (fAgeMs >= fStartMs && fAgeMs <= fStartMs + static_cast<f32_t>(m_pDebugEstherZone->iDurationMs))
		{
			HIT_AREA_SHAPE Shape{};
			Shape.iAreaType = LostArk::Shared::EstherStrike::AREA_CIRCLE;
			Shape.iAreaRange = static_cast<int32_t>(std::lround(m_pDebugEstherZone->fRadiusM * 100.f));
			CHitAreaWire::Draw(World, Shape, ESTHER_GUARD_COLOR_RGBA);
		}
	}

	// 판단 2. m_pDebugEstherStrike의 멤버 iHitCount에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pDebugEstherStrike)
	{
		return;
	}

	const vector_t vRight = XMVector3Normalize(
		XMVector3Cross(XMVectorSet(0.f, 1.f, 0.f, 0.f), XMVectorSetY(XMLoadFloat4x4(&World).r[2], 0.f)));

	for (size_t iHit = 0; iHit < m_pDebugEstherStrike->iHitCount; ++iHit)
	{
		const LostArk::Shared::EstherStrike::HIT& Hit = m_pDebugEstherStrike->pHits[iHit];
		const f32_t fStartMs = static_cast<f32_t>(Hit.iTimeMs);

		if (fAgeMs < fStartMs || fAgeMs > fStartMs + VISIBLE_WINDOW_MS)
		{
			continue;
		}

		HIT_AREA_SHAPE Shape{};
		Shape.iAreaType = Hit.iAreaType;
		Shape.iAreaRange = static_cast<int32_t>(std::lround(Hit.fRangeM * 100.f));
		Shape.iAreaAngle = static_cast<int32_t>(std::lround(Hit.fWidthM * 100.f));
		Shape.iAreaOffsetX = static_cast<int32_t>(std::lround(Hit.fOffsetForwardM * 100.f));
		float4x4_t Root = World;
		Root._41 += XMVectorGetX(vRight) * Hit.fOffsetRightM;
		Root._43 += XMVectorGetZ(vRight) * Hit.fOffsetRightM;
		CHitAreaWire::Draw(Root, Shape, ESTHER_HIT_COLOR_RGBA);
	}
}
#endif

NS_BEGIN(Client)
// 등록 단계는 unique_ptr, 성공한 Clone만 Layer의 shared 소유권으로 전달한다.
unique_ptr<CEstherSummon> CEstherSummon::Create(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
{
	auto instance = unique_ptr<CEstherSummon>(new CEstherSummon(device, context));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(instance->Initialize_Prototype()))
	{
		MSG_BOX("Failed to create CEstherSummon");
		return nullptr;
	}

	return instance;
}

// 가상 호출 경로 · CActorObject::Clone(ActorObject.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
shared_ptr<CPrototype> CEstherSummon::Clone(void* argument)
{
	auto instance = shared_ptr<CEstherSummon>(new CEstherSummon(*this));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(instance->Initialize(argument)))
	{
		// 임시 clone의 component/부착물은 RAII로 정리되고 기존 prototype은 보존한다.
		MSG_BOX("Failed to clone CEstherSummon");
		return nullptr;
	}

	return instance;
}
NS_END
