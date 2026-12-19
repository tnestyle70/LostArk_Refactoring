// 고정 tick마다 월드 개체 갱신 순서를 조율하고, 순회 앞뒤에서 소환·기믹 확정과 종료 개체 정리를 수행한다.

#include "GameRoom.h"
#include "Server_Defines.h"

NS_BEGIN(LostArk::Server)

//룸 worker의 고정 tick 진입점. 순회 중 entity 저장소를 늘리거나 지우지 않고
//생성·제거를 앞뒤 경계에서 확정한다. 실패한 하위 갱신 이후 단계는 실행하지 않는다.
// 호출 · CGameRoom::Update_BossesAndSupport(GameRoom_FixedTick.cpp)
void CGameRoom::Update_WorldEntities(const float fixedDeltaSeconds)
{
	const uint32_t updateTick = (numeric_limits<uint32_t>::max)() == m_iServerTick ? 1u : m_iServerTick + 1u;

	//플레이어 진입·이전 패턴 잔여 객체를 먼저 확정한 뒤 본체 순회
	// 일반 고정 틱에서는 플레이어를 갱신하기 전에 준비를 마친다. 시뮬레이션을 직접 호출한 경우도 지원하며 같은 틱에 다시 호출해도 준비를 중복 적용하지 않는다.
	Prepare_KoukuTestTick(updateTick);
	// 자식 패턴의 공격이 접촉 플레이어의 상태를 바꾸기 전에 포털 진입을 확정한다.
	// 입장하면서 단계 객체가 생성될 수 있으므로 엔티티 목록 순회 바깥에서 처리한다.
	Commit_KoukuMarioEntries();
	Update_KoukuPatternTails(updateTick);
	Update_KoukuGazeClones(updateTick);

	// 판단 1. 독립 보스와 연계된 종속 개체 갱신에 실패하면 그 틱의 월드 진행을 계속 신뢰할 수 없다. 방의 실행 오류로 남긴다.
	if (!Update_DependentBosses(updateTick))
	{
		Mark_RuntimeFailure("world-update.dependent-bosses-before-primary");
		return;
	}

	Update_PendingEstherSummons(fixedDeltaSeconds);
	Update_EstherZones(updateTick);

	//차용한 entity 참조는 이번 호출 동안만 사용. vector 순서와 조기 실패 유지
	for (SERVER_WORLD_ENTITY& entity : m_WorldEntities)
	{
		if (!Update_WorldEntity(entity, fixedDeltaSeconds, updateTick))
		{
			return;
		}
	}

	Tick_MvpLedgers();
	Grant_ValtanRaidClearRewards();

	if (!Despawn_FinishedWorldEntities(updateTick))
	{
		return;
	}

	//순회 종료 뒤 순간이동·분신 생성 확정. 생성으로 무효화될 참조를 보관하지 않는다.
	Commit_KoukuMechanicTriggers(updateTick);

	if (!Update_DependentBosses(updateTick))
	{
		Mark_RuntimeFailure("world-update.dependent-bosses-after-primary");
	}
}

// 월드 순회가 승인한 보스 하나를 해당 실행기로 넘긴다. 쿠크 분신·포털 러너는 앞 단계가 이미 처리한다.
// 발탄과 종속 보스는 단계별 이동에서 직접 충돌을 처리한다. 쿠크는 판정 이후 위치를 방의 차단 몸체에 반영한다.
bool CGameRoom::Update_BossWorldEntity(
	SERVER_WORLD_ENTITY& entity, const float fixedDeltaSeconds, const uint32_t updateTick)
{
	if (!CKoukuSaydonBrain::Is_ArenaBoss(m_eWorldId, entity))
	{
		return Update_ValtanWorldEntity(entity, fixedDeltaSeconds, updateTick);
	}

	// 판단 1. 다른 멤버가 실행 중일 때 선택되지 않은 아레나 보스는 원래 위치와 활성 세대를 유지한다.
	if (KOUKUSAYDON_PATTERN_TEST_PHASE::INACTIVE != m_KoukuSaydonPatternTest.ePhase &&
		!Find_KoukuTestMember(entity.iNetEntityId))
	{
		entity.PinnedDefinitionRevision = m_GameplayCatalog.Get_ActiveRevision();
		return true;
	}

	if (!Update_KoukuSaydonBoss(entity, updateTick))
	{
		Mark_RuntimeFailure("world-update.koukusaydon-arena-boss");
		return false;
	}

	(void)m_ServerCollisionSystem.Update_BlockingBody(
		entity.iNetEntityId,
		entity.fPositionX,
		entity.fPositionY + entity.fCollisionRadius,
		entity.fPositionZ);

	return true;
}

NS_END
