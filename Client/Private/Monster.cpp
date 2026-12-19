#include "Monster.h"
#include "Loading_Monster.h"
#include "Effect_Presentation.h"
#include "Loading_EffectCatalog.h"
#include "RuntimeAssetRoot.h"
#include "SoundCueCatalog.h"
#include "GameInstance.h"
#include "Model.h"
#include "Transform.h"
#include <random>

NS_BEGIN(Client)

CMonster::CMonster(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context) : CActorObject(device, context)
{
}

// CClientReplication에서는 원본과 배치 ID만 넘긴다. 모델을 가진 몬스터가 현재 클립의 남은 시간을 초로 바꾼다.
bool_t CMonster::Schedule_ClipEndEffect(
	const string& effectAssetId, const uint32_t levelIndex, const string& occurrenceId)
{
	// 판단 1. 반복 동작에는 한 번으로 정해지는 종료 시점이 없다. 입력이 잘못됐을 때도 이전 예약은 그대로 둔다.
	if (effectAssetId.empty() || occurrenceId.empty() || levelIndex >= ETOUI(LEVEL::END) || !m_pModelCom ||
		m_isNetworkAnimationLoop || !CEffectCatalog::Contains(effectAssetId))
	{
		return false;
	}

	const uint32_t clip = m_pModelCom->Get_CurrentAnimIndex();
	f32_t position = 0.f, duration = 0.f;
	const f32_t rate = m_pModelCom->Get_AnimationTickPerSecond(clip) * m_fNetworkAnimationPlayRate;

	// 판단 2. 남은 틱을 실제 재생 속도(틱/초)로 나눈다. 다음 Update에서 프레임 경과 초를 차감한다.
	if (rate <= 0.f || !m_pModelCom->Get_AnimationProgress(clip, position, duration) || duration <= 0.f)
	{
		return false;
	}

	m_strClipEndEffect = effectAssetId;
	m_strClipEndEffectOccurrence = occurrenceId;
	m_iClipEndEffectLevel = levelIndex;
	m_fClipEndEffectRemaining = (std::max)(0.f, duration - position) / rate;

	return true;
}

// 피격 동작을 실제로 시작했을 때만 이전 동작으로 돌아갈 조건을 저장한다.
bool_t CMonster::Play_TransientNetworkAction(
	const char_t* pClipName,
	const f32_t fPlaybackRate,
	const f32_t fDurationSeconds,
	const char_t* pReturnClip,
	const bool_t isReturnLoop,
	const f32_t fReturnPlaybackRate,
	const f32_t fBlendSeconds)
{
	// 판단 1. fDurationSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (nullptr == pReturnClip || '\0' == pReturnClip[0] || !std::isfinite(fDurationSeconds) ||
		fDurationSeconds <= 0.f || fDurationSeconds > 5.f || !std::isfinite(fReturnPlaybackRate) ||
		fReturnPlaybackRate < 0.1f || fReturnPlaybackRate > 4.f ||
		!Play_NetworkAction(pClipName, false, fPlaybackRate, fBlendSeconds))
	{
		return false;
	}

	m_fTransientActionRemainingSeconds = fDurationSeconds;
	m_strTransientReturnClip = pReturnClip;
	m_fTransientReturnPlaybackRate = fReturnPlaybackRate;
	m_isTransientReturnLoop = isReturnLoop;

	return true;
}

// 서버가 새 동작을 지정하면 이전 동작에 딸린 예약은 더 이상 재생하지 않는다.
void CMonster::Reset_AnimationPlayback(bool_t networkAction)
{
	m_iPendingHitReactionSoundClip = UINT32_MAX;

	if (!networkAction)
	{
		return;
	}

	m_strClipEndEffect.clear();
	m_fClipEndEffectRemaining = 0.f;
	m_fTransientActionRemainingSeconds = 0.f;
	m_strTransientReturnClip.clear();
}

void CMonster::On_AnimationStarted(const char_t* clip, bool_t networkAction)
{
	// 판단 1. 서버 액션으로 애니메이션이 시작됐을 때만 해당 몬스터 클립의 피격 사운드를 예약한다.
	if (networkAction)
	{
		Arm_HitReactionSound(clip);
	}
}

// 이번 프레임에 일시 동작이 끝나면 기본 애니메이션을 평가하기 전에 복귀한다.
void CMonster::Before_AnimationUpdate(f32_t fTimeDelta)
{
	if (m_fTransientActionRemainingSeconds > 0.f)
	{
		m_fTransientActionRemainingSeconds -= fTimeDelta;

		// 판단 1. 일시 행동은 남은 시간이 0을 지나는 프레임에서 끝난다. 같은 행동을 계속 진행할 때와 이전 클립으로 돌아갈 때를 나눈다.
		if (m_fTransientActionRemainingSeconds <= 0.f)
		{
			const string returnClip = m_strTransientReturnClip;
			const f32_t returnRate = m_fTransientReturnPlaybackRate;
			const bool_t returnLoop = m_isTransientReturnLoop;

			m_fTransientActionRemainingSeconds = 0.f;
			m_strTransientReturnClip.clear();

			if (!returnClip.empty())
			{
				(void)Play_NetworkAction(returnClip.c_str(), returnLoop, returnRate, 0.05f);
			}
		}
	}
}

// 공통 Update가 포즈와 충돌체를 갱신한 뒤 호출한다. 이펙트 예약이 없어도 사운드 시각은 확인한다.
void CMonster::After_AnimationUpdate(f32_t frameDelta)
{
	Update_ClipEndEffect(frameDelta);
	Update_HitReactionSound();
}

void CMonster::Update_ClipEndEffect(f32_t frameDelta)
{
	if (m_strClipEndEffect.empty())
	{
		return;
	}

	m_fClipEndEffectRemaining -= frameDelta;

	// 판단 1. 한 프레임이 클립 끝을 지나쳤다면 초과한 초만큼 효과를 진행한 자세로 시작한다.
	if (m_fClipEndEffectRemaining <= 0.f)
	{
		EFFECT_LEVEL_PLACEMENT_SPAWN_DESC cue;
		cue.iLevelIndex = m_iClipEndEffectLevel;
		cue.strPlacementId = m_strClipEndEffectOccurrence;
		cue.strEffectAssetId = m_strClipEndEffect;
		cue.RootWorld = *m_pTransformCom->Get_WorldMatrixPtr();
		cue.fInitialSampleTimeSeconds = -m_fClipEndEffectRemaining;

		EFFECT_WORLD_ROOT_HANDLE handle;
		string status;

		if (!CEffectPresentationService::Spawn_LevelPlacement(cue, handle, status))
		{
			OutputDebugStringA(("[Npc] Clip-end Effect isolated: " + status + "\n").c_str());
		}

		// 실패한 배치도 여기서 소비한다. 다음 프레임에서 다시 생성하지 않는다.
		m_strClipEndEffect.clear();
	}
}

// 같은 이름의 피격 클립을 쓰는 모델도 있어 클립 이름과 원형을 함께 검사한다.
void CMonster::Arm_HitReactionSound(const char_t* pClipName)
{
	Cancel_HitReactionSound();

	if (!pClipName || !m_pModelCom || m_isNetworkAnimationLoop)
	{
		return;
	}

	const string_view clip(pClipName);

	if (clip == "mn_padd_01_sk.ao_dmg_idle_1" && Matches_Model("MONSTER_VALTAN_PADD_01"))
	{
		m_iPendingHitReactionSoundEvent = 0u;
	}
	else if (
		clip == "mn_sjfc_00_sk.ao_dmg_idle_1" &&
		(Matches_Model("MONSTER_VALTAN_SJFC_00_4") || Matches_Model("MONSTER_VALTAN_SJFC_ELITE")))
	{
		m_iPendingHitReactionSoundEvent = 1u;
	}
	else if (clip == "mn_0019_05_sk.ao_dmg_idle_1" && Matches_Model("MONSTER_VALTAN_0019_05"))
	{
		m_iPendingHitReactionSoundEvent = 2u;
	}
	else if (clip == "dmg_idle_1" && Matches_Model("MONSTER_KOUKU_CLOWN_BOX"))
	{
		m_iPendingHitReactionSoundEvent = 3u;
	}

	if (m_iPendingHitReactionSoundEvent != UINT32_MAX)
	{
		m_iPendingHitReactionSoundClip = m_pModelCom->Get_CurrentAnimIndex();
	}
}

bool CMonster::Matches_Model(string_view archetype) const
{
	return m_strModelTag == CLoading_Monster::Get_ModelPrototypeTag(archetype);
}

void CMonster::Cancel_HitReactionSound()
{
	m_iPendingHitReactionSoundClip = UINT32_MAX;
	m_iPendingHitReactionSoundEvent = UINT32_MAX;
}

// 사운드 표의 시작 시각은 ms, 모델의 위치는 클립 틱이다. 둘을 초로 맞춰 이번 프레임의 재생 여부를 정한다.
void CMonster::Update_HitReactionSound()
{
	if (m_iPendingHitReactionSoundClip == UINT32_MAX)
	{
		return;
	}

	// Arm_HitReactionSound가 고른 번호로 공유하는 읽기 전용 표다.
	struct SOUND_NOTIFY final
	{
		const char* soundClass;
		const char* event;
		uint32_t startMs;
	};
	static constexpr array<SOUND_NOTIFY, 4u> notifies = {
		{{"Valtan", "Retch_Voice_Damage1", 10u},
		 {"Valtan", "FlameKerberos_Damage1", 10u},
		 {"Valtan", "Troll1_Damage1", 1u},
		 {"KoukuSaydon", "s_mob_c01.clownbox1_damage1", 1u}}};
	const uint32_t clip = m_iPendingHitReactionSoundClip;
	const uint32_t event = m_iPendingHitReactionSoundEvent;

	// 판단 1. 원래 예약을 건 클립이 아니거나 시각을 읽을 수 없으면 대기를 취소한다.
	if (event >= notifies.size() || !m_pModelCom || !Is_PresentationVisible() ||
		m_pModelCom->Get_CurrentAnimIndex() != clip)
	{
		Cancel_HitReactionSound();
		return;
	}

	float position = 0.f, duration = 0.f;
	const float ticksPerSecond = m_pModelCom->Get_AnimationTickPerSecond(clip);

	if (!std::isfinite(ticksPerSecond) || ticksPerSecond <= 0.f ||
		!m_pModelCom->Get_AnimationProgress(clip, position, duration) || !std::isfinite(position) ||
		!std::isfinite(duration) || duration <= 0.f)
	{
		Cancel_HitReactionSound();
		return;
	}

	// 판단 2. 시작 전에는 예약을 유지한다. 시작 시각에 닿으면 음원이 없어도 한 번만 시도한다.
	if (position / ticksPerSecond < notifies[event].startMs * .001f)
	{
		return;
	}

	Cancel_HitReactionSound();

	const auto& variants = CSoundCueCatalog::Find_Variants(notifies[event].soundClass, notifies[event].event);

	if (variants.empty())
	{
		return;
	}

	// 판단 3. 같은 종류를 재생한 모든 몬스터가 직전 음원 ID를 공유한다. 다른 후보가 없으면 반복을 허용한다.
	static array<string, notifies.size()> previousAssets;
	auto& previousAsset = previousAssets[event];
	vector<size_t> eligible;

	for (size_t i = 0u; i < variants.size(); ++i)
	{
		if (variants[i] != previousAsset)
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
	previousAsset = variants[variant];

	const auto path = CRuntimeAssetRoot::Resolve(variants[variant]);

	(void)CGameInstance::Get().Play_Sound(path.wstring(), 1.f);
}

// 등록 단계는 unique_ptr, 성공한 Clone만 Layer의 shared 소유권으로 전달한다.
// 호출 위치 · Loading_Monster.cpp의 CLoading_Monster::Ensure_Prototypes
unique_ptr<CMonster> CMonster::Create(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
{
	auto instance = unique_ptr<CMonster>(new CMonster(device, context));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(instance->Initialize_Prototype()))
	{
		MSG_BOX("Failed to create CMonster");
		return nullptr;
	}

	return instance;
}

// 가상 호출 경로 · CActorObject::Clone(ActorObject.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
shared_ptr<CPrototype> CMonster::Clone(void* argument)
{
	auto instance = shared_ptr<CMonster>(new CMonster(*this));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(instance->Initialize(argument)))
	{
		// 임시 clone의 component/부착물은 RAII로 정리되고 기존 prototype은 보존한다.
		MSG_BOX("Failed to clone CMonster");
		return nullptr;
	}

	return instance;
}

NS_END
