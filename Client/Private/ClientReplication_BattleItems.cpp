#include "ClientReplication.h"
#include "Client_StdDefines.h"
#include "ActionPresentationTimeline.h"
#include "Character.h"
#include "Effect_Presentation.h"
#include "Model.h"

using namespace LostArk::Shared;

// 대표 호출 위치 · CClientReplication::Apply_BattleItemImpact
// 전투 아이템 원형 ID에 대응하는 월드 이펙트 ID를 선택한다. 대응하지 않는 아이템은 빈 ID를 반환한다.

NS_BEGIN(Client)

string CClientReplication::Find_BattleItemEffectId(const string_view archetype)
{
	if (archetype == "battle.item.destruction_bomb")
	{
		return "effect.world.item.destruction_bomb";
	}

	if (archetype == "battle.item.whirlwind_grenade")
	{
		return "effect.world.item.whirlwind_grenade";
	}

	return {};
}

// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_CombatObjectSpawn
// 파괴 폭탄이나 회오리 수류탄처럼 투사체를 생성하는 전투 아이템 원형인지 정확한 ID로 구분한다.
bool CClientReplication::Is_BattleItemProjectile(const string_view archetype)
{
	return archetype == "battle.item.destruction_bomb" || archetype == "battle.item.whirlwind_grenade";
}

// 호출 위치 · ClientReplication.cpp의 CClientReplication::Spawn_CombatObjectPresentation
// 서버가 지정한 전투 오브젝트 원형과 시각 ID가 대응하는지 확인하고 투사체 이펙트를 생성해 출력 핸들에 연결한다.
bool CClientReplication::Spawn_BattleItemProjectile(
	const LostArk::Shared::S2C_COMBAT_OBJECT_SPAWNED& spawned,
	COMBAT_OBJECT_PRESENTATION_HANDLE& handle,
	string& status)
{
	if (spawned.strClientVisualId != spawned.strCombatObjectArchetypeId)
	{
		return false;
	}

	float age = 0.f;

	// 판단 1. desc.iLevelIndex 갱신은 Try_ResolveActionAgeSeconds 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸
	// 것으로 처리할 수 없다.
	if (!CActionPresentationTimeline::Try_ResolveActionAgeSeconds(spawned.iServerTick, spawned.iSpawnTick, 30.f, age))
	{
		return false;
	}

	EFFECT_LEVEL_PLACEMENT_SPAWN_DESC desc;
	desc.iLevelIndex = m_Desc.iLayerLevelIndex;
	desc.strPlacementId = "battle.item.projectile." + std::to_string(spawned.iCombatObjectId);
	desc.strEffectAssetId = Find_BattleItemEffectId(spawned.strCombatObjectArchetypeId) + ".flight";
	desc.iSpawnTick = spawned.iSpawnTick;
	desc.fInitialSampleTimeSeconds = age;
	desc.bOwnerSustainedSourceLoops = true;
	XMStoreFloat4x4(
		&desc.RootWorld,
		XMMatrixRotationY(XMConvertToRadians(spawned.fYawDegrees)) *
			XMMatrixTranslation(spawned.fPositionX, spawned.fPositionY, spawned.fPositionZ));
	EFFECT_WORLD_ROOT_HANDLE effect;

	if (!CEffectPresentationService::Spawn_LevelPlacement(desc, effect, status))
	{
		return false;
	}

	handle.eKind = COMBAT_OBJECT_PRESENTATION_KIND::EFFECT_V1_LEVEL_ROOT;
	handle.iValue = effect.iValue;

	return true;
}

// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_CombatObjectPresentationEvent
bool CClientReplication::Apply_BattleItemImpact(
	const LostArk::Shared::S2C_COMBAT_OBJECT_PRESENTATION_EVENT& event)
{
	const auto* record = m_CombatObjectProjectionRuntime.Find(event.iCombatObjectId);

	// 판단 1. event.fPositionX가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!record || record->iSourceNetEntityId != event.iSourceNetEntityId ||
		record->strCombatObjectArchetypeId != event.strCombatObjectArchetypeId ||
		record->Snapshot.PinnedDefinitionRevision != event.PinnedDefinitionRevision ||
		event.eKind != COMBAT_OBJECT_PRESENTATION_EVENT_KIND::HIT_PULSE || event.strHitId != "battle.item.impact" ||
		!event.iEventSequence || !event.iServerTick || event.iRepeatIndex != 0u || !std::isfinite(event.fPositionX) ||
		!std::isfinite(event.fPositionY) || !std::isfinite(event.fPositionZ) || !std::isfinite(event.fYawDegrees))
	{
		return false;
	}

	if (record->bPresentationCompleted)
	{
		return true;
	}

	EFFECT_LEVEL_PLACEMENT_SPAWN_DESC desc;
	desc.iLevelIndex = m_Desc.iLayerLevelIndex;
	desc.strPlacementId = "battle.item.impact." + std::to_string(event.iCombatObjectId);
	desc.strEffectAssetId = Find_BattleItemEffectId(event.strCombatObjectArchetypeId);
	desc.iSpawnTick = event.iServerTick;
	XMStoreFloat4x4(
		&desc.RootWorld,
		XMMatrixRotationY(XMConvertToRadians(event.fYawDegrees)) *
			XMMatrixTranslation(event.fPositionX, event.fPositionY, event.fPositionZ));
	EFFECT_WORLD_ROOT_HANDLE effect;
	const bool spawned =
		CEffectPresentationService::Spawn_LevelPlacement(desc, effect, m_strPendingPresentationFailure);

	// 폭발 이펙트 리소스가 거절돼도 이미 폭발한 투사체는 화면에서 제거한다.
	COMBAT_OBJECT_PRESENTATION_SINK sink{*this};

	m_CombatObjectProjectionRuntime.Complete_Presentation(event.iCombatObjectId, sink);

	return spawned;
}

// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_PlayerSnapshot
void CClientReplication::Apply_BattleItemProtection(
	const LostArk::Shared::PLAYER_SNAPSHOT& player, const uint32_t serverTick, const shared_ptr<CCharacter>& character)
{
	for (const uint32_t buffId : {32282u, 33500u})
	{
		const auto key = std::make_pair(player.iNetEntityId, buffId);
		uint32_t endTick = 0u;

		if (player.iCurrentHp != 0u)
		{
			for (const auto& buff : player.ActiveBuffs)
			{
				if (buff.iBuffId == buffId && buff.iEndTick > serverTick)
				{
					endTick = buff.iEndTick;
				}
			}
		}

		auto found = m_BattleItemProtection.find(key);

		// 판단 1. found가 m_BattleItemProtection의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (found != m_BattleItemProtection.end())
		{
			if (endTick == found->second.endTick && found->second.owner.lock() == character)
			{
				continue;
			}

			CEffectPresentationService::Stop_CharacterOccurrence(found->second.owner.lock(), found->second.occurrence);
			m_BattleItemProtection.erase(found);
		}

		if (!endTick)
		{
			continue;
		}

		const uint32_t startTick = endTick >= 90u ? endTick - 90u : 0u;
		const float age = serverTick > startTick ? static_cast<float>(serverTick - startTick) / 30.f : 0.f;
		EFFECT_SPAWN_DESC desc;
		desc.strEffectAssetId = buffId == 33500u ? "effect.world.item.time_stop" : "effect.world.item.holy_charm";
		desc.pOwner = character;
		desc.strAnchorSlotId = "root";
		desc.strOccurrenceId = "battle.item.buff." + std::to_string(player.iNetEntityId) + "." +
							   std::to_string(buffId) + "." + std::to_string(endTick);
		desc.eFollowPolicy = EFFECT_FOLLOW_POLICY::FOLLOW;
		desc.eStopPolicy = EFFECT_STOP_POLICY::CUE_END;
		desc.iCueDurationMs = 3000u;
		// 버프는 받은 대상에게 속한다. 관계없는 스킬·동작이 바뀌어도 해당 버프는 유지한다.
		desc.iActionStartTick = 0u;
		desc.fInitialSampleTimeSeconds = age;

		if (CEffectPresentationService::Spawn(desc, m_strPendingPresentationFailure))
		{
			m_BattleItemProtection.emplace(
				key,
				BATTLE_ITEM_PROTECTION_PRESENTATION{character, endTick, desc.strOccurrenceId});
		}
	}
}

// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Reset_World
// 조건에 해당하는 전투 아이템 보호 표현을 종료하고 등록 항목을 지운다. 소유 캐릭터의 약한 참조도 함께 정리된다.
void CClientReplication::Clear_BattleItemProtection(const LostArk::Shared::NET_ENTITY_ID entity)
{
	// 판단 1. m_BattleItemProtection에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 it에 이어 받는다.
	for (auto it = m_BattleItemProtection.begin(); it != m_BattleItemProtection.end();)
	{
		if (entity != LostArk::Shared::INVALID_NET_ENTITY_ID && it->first.first != entity)
		{
			++it;
			continue;
		}

		CEffectPresentationService::Stop_CharacterOccurrence(it->second.owner.lock(), it->second.occurrence);
		it = m_BattleItemProtection.erase(it);
	}
}

// 아이템 대상으로 삼을 수 있는 복제 플레이어들에 광선을 검사해 가장 가까운 엔티티 ID를 고른다.
LostArk::Shared::NET_ENTITY_ID CClientReplication::Find_ItemTargetPlayerFromRay(
	const float3_t& origin, const float3_t& direction) const
{
	NET_ENTITY_ID target = INVALID_NET_ENTITY_ID;
	float nearest = (numeric_limits<float>::max)();
	const auto local = Get_LocalCharacter();

	for (const auto& player : m_Registry.Get_LivePlayers())
	{
		// 판단 1. player.pCharacter의 멤버 Get_BodyModel에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!player.pCharacter || player.pCharacter == local ||
			player.Record.eControlKind != PLAYER_CONTROL_KIND::HUMAN ||
			player.pCharacter->Is_WorldPresentationHidden() ||
			!m_PlayerHealth.Find(player.Record.iNetEntityId).iCurrentHp ||
			std::none_of(
				m_PartyRoster.Members.begin(),
				m_PartyRoster.Members.end(),
				[&](const auto& member)
				{
					return member.iNetEntityId == player.Record.iNetEntityId;
				}))
		{
			continue;
		}

		const auto model = player.pCharacter->Get_BodyModel();
		float4x4_t world;
		float distance = 0.f;

		if (model && player.pCharacter->Try_Get_PresentationRootMatrix(&world) &&
			model->Try_PickCurrentPose(world, origin, direction, distance) && distance < nearest)
		{
			target = player.Record.iNetEntityId;
			nearest = distance;
		}
	}

	return target;
}

NS_END
