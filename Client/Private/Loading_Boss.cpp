#include "Loader.h"
#include "Loading_BossPrototype.h"
#include "Loading_BossValtan.h"
#include "Loading_BossKoukuSaydon.h"
#include "Loading_Npc.h"
#include "EstherCutinPresentationService.h"
#include "EstherActionSoundCueDocument.h"

NS_BEGIN(Client)

// 발탄의 본체와 유령 표현을 같은 Loading 단계에서 준비한다. 어느 쪽이든 필수 준비 실패를 호출자에게 전달한다.
// 호출 위치 · CLoader::Ready_For_ValtanArena
HRESULT CLoader::Ready_ValtanPresentation(const uint32_t iLevelIndex)
{
	if (FAILED(CLoading_BossValtan::Ensure_Prototypes(m_pDevice, m_pContext, iLevelIndex, "BOSS_VALTAN")))
	{
		return E_FAIL;
	}

	// 후반 연출이 반복해서 사용하는 유령 몸체·animation-set은 아레나 Loading에서 미리 준비한다.
	// 의존 보스가 처음 화면에 나타나는 시점에 원형을 준비하지 않는다.
	return CLoading_BossValtan::Ensure_Prototypes(m_pDevice, m_pContext, iLevelIndex, "BOSS_VALTAN_GHOST");
}

// 쿠크 아레나는 서버가 처음 생성하는 1관문 보스의 원형을 먼저 준비한다.
HRESULT CLoader::Ready_KoukuSaydonPresentation(const uint32_t iLevelIndex)
{
	return CLoading_BossKoukuSaydon::Ensure_Prototypes(
		m_pDevice,
		m_pContext,
		iLevelIndex,
		BossPrototype::KOUKU_ARCHETYPE);
}

// 캐릭터 선택과 레이드가 공유하는 Esther 모델·cutin·효과음을 미리 준비한다. 누락은 해당 표현만 격리하고 입장을 막지 않는다.
// 캐릭터 선택, 발탄 아레나, 쿠크 아레나의 Ready_For_*가 호출한다.
void CLoader::Ready_EstherSummonPresentation(const uint32_t iLevelIndex)
{
	for (const char* pEstherArchetypeId : {"NPC_59030", "NPC_58700", "NPC_59060", "NPC_59504", "NPC_59620"})
	{
		(void)CLoading_Npc::Ensure_Prototypes(m_pDevice, m_pContext, iLevelIndex, pEstherArchetypeId);
		(void)CEstherCutinPresentationService::Preload_Frames(m_pDevice.Get(), pEstherArchetypeId);
	}

	(void)CEstherActionSoundCueDocument::Preload_Sounds();
}

NS_END
