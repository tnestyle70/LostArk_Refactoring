#pragma once

#include "Client_StdDefines.h"
#include "ActionPresentationTimeline.h"
#include "Network/PacketMessages.h"

NS_BEGIN(Client)

// PartyWindowView.cpp의 CPartyWindowView::Sync_From_Roster에서 지역 선언에 쓰는 형식이다.
struct REPLICATED_PLAYER_HEALTH final
{
	// 대표 호출 위치 · PartyWindowView.cpp의 CPartyWindowView::Sync_From_Roster
	// hasSnapshot && iMaximumHp > 0 조건을 만족하는 경우 static_cast<float>(iCurrentHp) / static_cast<float>(iMaximumHp)를 반환한다. 그 밖에는 0.f를 반환한다.
	float Get_Ratio() const
	{
		return hasSnapshot && iMaximumHp > 0 ? static_cast<float>(iCurrentHp) / static_cast<float>(iMaximumHp) : 0.f;
	}
	// 대표 호출 위치 · REPLICATED_PLAYER_HEALTH::Get_MadnessRatio
	// 서버 체력 스냅샷이 있고 최대 광기 수치가 양수일 때만 광기 게이지를 제공하는 상태로 본다.
	bool Has_Madness() const
	{
		return hasSnapshot && iMaximumMadness > 0u;
	}
	// 광기 최대치가 유효하면 현재 광기/최대 광기 비율을 반환한다. 광기를 사용하지 않는 경우에는 0이다.
	float Get_MadnessRatio() const
	{
		return Has_Madness() ? static_cast<float>(iCurrentMadness) / static_cast<float>(iMaximumMadness) : 0.f;
	}
	bool hasSnapshot = false;
	uint32_t iCurrentHp = 0u;
	uint32_t iMaximumHp = 0u;
	/* KoukuSaydon madness, same per-player snapshot truth; a maximum of 0 means the room
	   has no madness gauge (every other world). */
	uint32_t iCurrentMadness = 0u;
	uint32_t iMaximumMadness = 0u;
	// Server-confirmed protection verdict; zero means no occurrence in this snapshot.
	uint32_t iInvulnerabilityZonePulseTick = 0u;
	bool bRonaunGuard = false;
	uint32_t iRonaunGrantTick = 0u;
	// Read-only Server bind occurrence for world status text on the actual target.
	bool isPatternBound = false;
	uint32_t iPatternBindEndTick = 0u;
};

// Read-only presentation join keyed by the Server entity identity. Replacing
// the complete snapshot also removes HP for players no longer in this world.
class CReplicatedPlayerHealth final
{
public:
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot
	// 0u 값이 snapshot.iServerTick와 같은 경우 false를 반환한다. staged의 내용을 m_ByNetEntityId로 이동해 보관한다. snapshot.iServerTick 값을 m_iServerTick에 대응시켜 기록한다.
	bool Apply_Snapshot(const LostArk::Shared::S2C_WORLD_SNAPSHOT& snapshot)
	{
		if (0u == snapshot.iServerTick)
		{
			return false;
		}
		// 판단 1. 복제 스냅샷은 순방향 틱만 적용해야 한다. 늦게 도착한 이전 상태로 플레이어 정보를 덮어쓰지 않는다.
		if (!CActionPresentationTimeline::Is_ForwardTick(snapshot.iServerTick, m_iServerTick))
		{
			return true;
		}
		decltype(m_ByNetEntityId) staged;
		for (const auto& player : snapshot.Players)
		{
			if (LostArk::Shared::INVALID_NET_ENTITY_ID == player.iNetEntityId || 0u == player.iMaximumHp ||
				player.iCurrentHp > player.iMaximumHp ||
				!staged
					 .emplace(
						 player.iNetEntityId,
						 REPLICATED_PLAYER_HEALTH{
							 true,
							 player.iCurrentHp,
							 player.iMaximumHp,
							 player.iCurrentMadness,
							 player.iMaximumMadness,
							 player.iInvulnerabilityZonePulseTick,
							 player.bRonaunGuard,
							 player.iRonaunGrantTick,
							 player.isPatternBound,
							 player.iPatternBindEndTick})
					 .second)
			{
				return false;
			}
		}
		m_ByNetEntityId = std::move(staged);
		m_iServerTick = snapshot.iServerTick;
		return true;
	}

	// 대표 호출 위치 · PartyWindowView.cpp의 CPartyWindowView::Sync_From_Roster (entityId에 Member.iNetEntityId 전달)
	// entityId를 키로 m_ByNetEntityId에서 대응 항목을 찾는다.
	REPLICATED_PLAYER_HEALTH Find(LostArk::Shared::NET_ENTITY_ID entityId) const
	{
		const auto found = m_ByNetEntityId.find(entityId);
		return m_ByNetEntityId.end() != found ? found->second : REPLICATED_PLAYER_HEALTH{};
	}
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_Despawn (entityId에 despawned.iNetEntityId 전달)
	// m_ByNetEntityId에서 entityId에 해당하는 항목을 제거한다. m_ByNetEntityId에 erase를 전달한다. 이 단계에 사용하는 인자는 entityId이다.
	void Erase(LostArk::Shared::NET_ENTITY_ID entityId)
	{
		m_ByNetEntityId.erase(entityId);
	}
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Reset_World
	// m_ByNetEntityId를 비우고 m_iServerTick 값을 0u로 되돌린다.
	void Reset()
	{
		m_ByNetEntityId.clear();
		m_iServerTick = 0u;
	}

private:
	unordered_map<LostArk::Shared::NET_ENTITY_ID, REPLICATED_PLAYER_HEALTH> m_ByNetEntityId;
	uint32_t m_iServerTick = 0u;
};

NS_END
