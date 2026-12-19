#include "ClientReplication.h"
#include "Client_StdDefines.h"
#include "ActionPresentationTimeline.h"
#include "Character.h"
#include "WaterpangActor.h"
#include "Transform.h"
#include "Effect_Presentation.h"
#include "Gameplay/MaharakaWaterpangContract.h"

using namespace LostArk::Shared;

// 호출 위치 · CClientReplication::Build_WaterGunEffectId
// 마하라카 물총 원형 ID를 해당 스킬 슬롯 문자열에 대응시킨다. 등록되지 않은 행동은 nullptr다.

NS_BEGIN(Client)

const char* CClientReplication::Find_WaterGunSlot(const string_view archetype)
{
	// 판단 1. 물총의 연사·폭탄·단발은 별도 슬롯을 쓴다. 표현 객체의 archetype을 실제 슬롯에 대응시킨다.
	if (archetype == "maharaka.watergun.burst")
	{
		return "q";
	}

	if (archetype == "maharaka.watergun.bomb")
	{
		return "w";
	}

	if (archetype == "maharaka.watergun.single")
	{
		return "r";
	}

	return nullptr;
}

// 호출 위치 · CClientReplication::Spawn_WaterGunProjectile
// 물총 스킬 슬롯과 표현 단계로 이펙트 ID를 만든다. 원형에서 슬롯을 찾을 수 없으면 빈 문자열이다.
string CClientReplication::Build_WaterGunEffectId(const string_view archetype, const char* phase)
{
	const char* slot = Find_WaterGunSlot(archetype);

	return slot ? string("effect.maharaka.watergun.") + slot + "." + phase : string{};
}

bool CClientReplication::Spawn_WaterGunProjectile(
	const LostArk::Shared::S2C_COMBAT_OBJECT_SPAWNED& spawned,
	COMBAT_OBJECT_PRESENTATION_HANDLE& handle,
	string& status)
{
	// 판단 1. desc.iLevelIndex 갱신은 Find_WaterGunSlot 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수
	// 없다.
	if (m_Desc.iLayerLevelIndex != ETOUI(LEVEL::MAHARAKA) || !Find_WaterGunSlot(spawned.strCombatObjectArchetypeId) ||
		spawned.strClientVisualId != spawned.strCombatObjectArchetypeId)
	{
		return false;
	}

	float age = 0.f;

	if (!CActionPresentationTimeline::Try_ResolveActionAgeSeconds(spawned.iServerTick, spawned.iSpawnTick, 30.f, age))
	{
		return false;
	}

	EFFECT_LEVEL_PLACEMENT_SPAWN_DESC desc;
	desc.iLevelIndex = m_Desc.iLayerLevelIndex;
	desc.strPlacementId = "maharaka.watergun.flight." + std::to_string(spawned.iCombatObjectId);
	desc.strEffectAssetId = Build_WaterGunEffectId(spawned.strCombatObjectArchetypeId, "flight");
	desc.iSpawnTick = spawned.iSpawnTick;
	desc.fInitialSampleTimeSeconds = age;
	desc.bOwnerSustainedSourceLoops = true;
	// 원본 +X에서 게임플레이 +Z로 보내는 축 변환은 저작 파티클 시스템에 한 번만 기록한다.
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

	if (age < .2f && spawned.strCombatObjectArchetypeId != "maharaka.watergun.bomb")
	{
		desc.strPlacementId = "maharaka.watergun.start." + std::to_string(spawned.iCombatObjectId);
		desc.strEffectAssetId = spawned.strCombatObjectArchetypeId == "maharaka.watergun.burst"
									? "effect.maharaka.watergun.q.start"
									: "effect.maharaka.watergun.shot.start";
		desc.bOwnerSustainedSourceLoops = false;

		const float scale = spawned.strCombatObjectArchetypeId == "maharaka.watergun.single" ? .7f : 1.f;

		XMStoreFloat4x4(
			&desc.RootWorld,
			XMMatrixScaling(scale, scale, scale) * XMMatrixRotationY(XMConvertToRadians(spawned.fYawDegrees)) *
				XMMatrixTranslation(spawned.fPositionX, spawned.fPositionY, spawned.fPositionZ));
		EFFECT_WORLD_ROOT_HANDLE start;

		// 선택적인 발사 물보라 표현이 실패해도 승인된 비행 이펙트의 핸들은 정상적으로 관리·해제한다.
		string splashStatus;

		if (!CEffectPresentationService::Spawn_LevelPlacement(desc, start, splashStatus))
		{
			m_strPendingPresentationFailure = splashStatus;
		}
	}

	return true;
}

// 물총 피격 대상의 복제 레코드를 확인해 충돌 표현을 적용하고 실제 생성 여부를 반환한다.
bool CClientReplication::Apply_WaterGunImpact(
	const LostArk::Shared::S2C_COMBAT_OBJECT_PRESENTATION_EVENT& event)
{
	const auto* record = m_CombatObjectProjectionRuntime.Find(event.iCombatObjectId);

	// 판단 1. event.fPositionX가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	// 실패 조건 1. 워터건 충돌 이벤트는 해당 레벨·세션에서 식별 가능한 원본과 대상에만 적용한다.
	// 실패 조건 2. 위치·각도가 유한해야 그 지점에 충돌 표현을 만들 수 있다.
	if (m_Desc.iLayerLevelIndex != ETOUI(LEVEL::MAHARAKA) || !record ||
		record->iSourceNetEntityId != event.iSourceNetEntityId ||
		record->strCombatObjectArchetypeId != event.strCombatObjectArchetypeId ||
		record->Snapshot.PinnedDefinitionRevision != event.PinnedDefinitionRevision ||
		event.eKind != COMBAT_OBJECT_PRESENTATION_EVENT_KIND::HIT_PULSE ||
		event.strOwnerPatternId != "maharaka.watergun" || event.strOwnerStageActionId != "maharaka.watergun.shot" ||
		event.strHitId != "maharaka.watergun.impact" || !event.iEventSequence || !event.iServerTick ||
		event.iRepeatIndex != 0u || !std::isfinite(event.fPositionX) || !std::isfinite(event.fPositionY) ||
		!std::isfinite(event.fPositionZ) || !std::isfinite(event.fYawDegrees))
	{
		return false;
	}

	if (record->bPresentationCompleted)
	{
		return true;
	}

	EFFECT_LEVEL_PLACEMENT_SPAWN_DESC desc;
	desc.iLevelIndex = m_Desc.iLayerLevelIndex;
	desc.strPlacementId = "maharaka.watergun.impact." + std::to_string(event.iCombatObjectId);
	desc.strEffectAssetId = Build_WaterGunEffectId(event.strCombatObjectArchetypeId, "hit");
	desc.iSpawnTick = event.iServerTick;
	XMStoreFloat4x4(
		&desc.RootWorld,
		XMMatrixRotationY(XMConvertToRadians(event.fYawDegrees)) *
			XMMatrixTranslation(event.fPositionX, event.fPositionY, event.fPositionZ));
	EFFECT_WORLD_ROOT_HANDLE effect;
	const bool spawned =
		CEffectPresentationService::Spawn_LevelPlacement(desc, effect, m_strPendingPresentationFailure);
	COMBAT_OBJECT_PRESENTATION_SINK sink{*this};

	m_CombatObjectProjectionRuntime.Complete_Presentation(event.iCombatObjectId, sink);

	return spawned;
}

// 직접 호출 · CClientReplication::Apply_PlayerSnapshot(ClientReplication.cpp)
// 플레이어의 물총 속도 효과 종료 틱을 확인해 표현을 해당 엔티티 ID에 등록한다.
void CClientReplication::Apply_WaterGunSpeed(
	const LostArk::Shared::PLAYER_SNAPSHOT& player, const uint32_t serverTick, const shared_ptr<CCharacter>& character)
{
	uint32_t endTick = 0u;

	if (m_Desc.iLayerLevelIndex == ETOUI(LEVEL::MAHARAKA) && player.iCurrentHp && player.isWaterpangArmed)
	{
		for (const auto& buff : player.ActiveBuffs)
		{
			if (buff.iBuffId == MAHARAKA_WATERGUN_SPEED_BUFF_ID && static_cast<int32_t>(buff.iEndTick - serverTick) > 0)
			{
				endTick = buff.iEndTick;
			}
		}
	}

	const auto npcView = m_WaterpangNpcPlayers.find(player.iNetEntityId);
	const auto npc = npcView != m_WaterpangNpcPlayers.end() ? npcView->second.npc.lock() : nullptr;
	const auto found = m_WaterGunSpeed.find(player.iNetEntityId);

	// 판단 1. found가 m_WaterGunSpeed의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (found != m_WaterGunSpeed.end())
	{
		if (found->second.endTick == endTick && found->second.owner.lock() == character &&
			found->second.npc.lock() == npc)
		{
			return;
		}

		if (found->second.worldRootHandle)
		{
			CEffectPresentationService::Stop_WorldRoot({found->second.worldRootHandle});
		}
		else
		{
			CEffectPresentationService::Stop_CharacterOccurrence(found->second.owner.lock(), found->second.occurrence);
		}

		m_WaterGunSpeed.erase(found);
	}

	if (!endTick)
	{
		return;
	}

	constexpr uint32_t durationTicks = 150u;
	const uint32_t remaining = endTick - serverTick;
	const float age = remaining < durationTicks ? float(durationTicks - remaining) / 30.f : 0.f;
	EFFECT_SPAWN_DESC desc;
	desc.strEffectAssetId = "effect.maharaka.watergun.e.speed";
	desc.pOwner = character;
	desc.strAnchorSlotId = "root";
	desc.strOccurrenceId =
		"maharaka.watergun.speed." + std::to_string(player.iNetEntityId) + "." + std::to_string(endTick);
	desc.eFollowPolicy = EFFECT_FOLLOW_POLICY::FOLLOW;
	desc.eStopPolicy = EFFECT_STOP_POLICY::CUE_END;
	desc.iCueDurationMs = 5000u;
	desc.fInitialSampleTimeSeconds = age;
	WATERGUN_SPEED_PRESENTATION presentation{character, npc, endTick, desc.strOccurrenceId};

	if (npc)
	{
		if (!npc->Get_Transform())
		{
			return;
		}

		EFFECT_LEVEL_PLACEMENT_SPAWN_DESC levelDesc;
		levelDesc.iLevelIndex = m_Desc.iLayerLevelIndex;
		levelDesc.strPlacementId = desc.strOccurrenceId;
		levelDesc.strEffectAssetId = desc.strEffectAssetId;
		levelDesc.iSpawnTick = serverTick;
		levelDesc.fInitialSampleTimeSeconds = age;
		levelDesc.pAnchorOwner = npc;
		levelDesc.RootWorld = *npc->Get_Transform()->Get_WorldMatrixPtr();
		EFFECT_WORLD_ROOT_HANDLE effect;

		if (!CEffectPresentationService::Spawn_LevelPlacement(levelDesc, effect, m_strPendingPresentationFailure))
		{
			return;
		}

		presentation.worldRootHandle = effect.iValue;
	}
	else if (!CEffectPresentationService::Spawn(desc, m_strPendingPresentationFailure))
	{
		return;
	}

	m_WaterGunSpeed.emplace(player.iNetEntityId, std::move(presentation));
}

// 진행 중인 물총 속도 표현의 앵커를 현재 복제 소유자의 월드 행렬로 옮겨 이동 중에도 효과가 따라오게 한다.
void CClientReplication::Update_WaterGunSpeedAnchors()
{
	for (const auto& [id, presentation] : m_WaterGunSpeed)
	{
		if (presentation.worldRootHandle)
		{
			// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
			if (const auto npc = presentation.npc.lock(); npc && npc->Get_Transform())
			{
				CEffectPresentationService::Update_WorldRoot(
					{presentation.worldRootHandle},
					*npc->Get_Transform()->Get_WorldMatrixPtr());
			}
		}
	}
}

// 직접 호출 · CClientReplication::Apply_Despawn(ClientReplication.cpp)
// 조건에 해당하는 물총 속도 효과 발생을 정지하고 엔티티별 등록 목록에서 제거한다.
void CClientReplication::Clear_WaterGunSpeed(const LostArk::Shared::NET_ENTITY_ID entity)
{
	// 판단 1. m_WaterGunSpeed에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 it에 이어 받는다.
	for (auto it = m_WaterGunSpeed.begin(); it != m_WaterGunSpeed.end();)
	{
		if (entity && it->first != entity)
		{
			++it;
			continue;
		}

		if (it->second.worldRootHandle)
		{
			CEffectPresentationService::Stop_WorldRoot({it->second.worldRootHandle});
		}
		else
		{
			CEffectPresentationService::Stop_CharacterOccurrence(it->second.owner.lock(), it->second.occurrence);
		}

		it = m_WaterGunSpeed.erase(it);
	}
}

NS_END
