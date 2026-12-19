// Server의 생성·제거·상태·전투 이벤트를 받아 Client 객체와 표현을 갱신하고 UI·연출용 조회 상태를 제공한다.

#include "ClientReplication.h"
#include "Client_StdDefines.h"
#include "Network/PacketType.h"

#include "Profiler.h"
#include "Gameplay/MaharakaWaterpangContract.h"
#include "LevelTransitionService.h"
#include "ActionPresentationTimeline.h"
#include "AnimationTargetService.h"
#include "ActorCatalog.h"
#include "Character.h"
#include "CharacterCatalog.h"
#include "CharacterSelectionState.h"
#include "ItemCatalog.h"
#include "CombatHUDViewModel.h"
#include "CustomizingView.h"
#include "Effect_Presentation.h"
#include "EffectV2_Catalog.h"
#include "EffectV2_Runtime.h"
#include "EffectFailureDiagnostic.h"
#include "EstherActionSoundCueDocument.h"
#include "GameInstance.h"
#include "Loading_MapNavigation.h"
#include "Model.h"
#include "NetworkManager.h"
#include "Loading_Monster.h"
#include "Loading_BossKoukuSaydon.h"
#include "ActorObject.h"
#include "Npc.h"
#include "Monster.h"
#include "KoukuSaydon.h"
#include "EstherSummon.h"
#include "WaterpangActor.h"
#include "Loading_NpcPlacement.h"
#include "Loading_Npc.h"
#include "Loading_Character.h"
#include "PlayerController.h"
#include "UIInputRouter.h"
#include "WorldSequenceObject.h"
#include "Transform.h"
#include "Valtan.h"
#include "ValtanPatternTestService.h"
#include "ValtanPatternFlowService.h"
#include "Loading_BossValtan.h"
#include "DeployPropRuntime.h"
#ifdef _DEBUG
#include "DataJson.h"
#include "HitAreaWire.h"
#include "ProjectDataRoot.h"
#endif

#include <cstdio>

#ifdef _DEBUG

#endif

using namespace LostArk::Shared;

NS_BEGIN(ClientReplicationDetail)
// 대표 호출 위치 · CClientReplication::Commit_DeferredLocalCharacterClassReplacement (player에 Pending.Snapshot 전달)
// 반환할 snapshot의 serverTick에 serverTick를 기록한다. processedMoveSequence에는 player.iLastProcessedMoveSequence를 대응시킨다.
Client::CLocalMovePrediction::Snapshot LocalMoveSnapshot(
	const LostArk::Shared::PLAYER_SNAPSHOT& player, const uint32_t serverTick)
{
	Client::CLocalMovePrediction::Snapshot snapshot{};
	snapshot.serverTick = serverTick;
	snapshot.processedMoveSequence = player.iLastProcessedMoveSequence;
	snapshot.position = {player.fPositionX, player.fPositionY, player.fPositionZ};
	snapshot.yawDegrees = player.fYawDegrees;
	snapshot.moveSpeed = player.fMoveSpeed;
	snapshot.canPredictMove = player.canPredictMove;
	snapshot.hasMoveGoal = player.hasMoveGoal;
	snapshot.nextWaypoint = {player.fMoveWaypointX, player.fMoveWaypointY, player.fMoveWaypointZ};

	return snapshot;
}

// 마하라카의 로컬 플레이어 행동 전환을 기록한다. 서버 행동이 NONE인데 몸체가 서버 위치에서 1.5m 넘게 벌어진 경우에도 진단 로그를 남긴다.
// 호출 위치 · CClientReplication::Apply_PlayerSnapshot
void Trace_MaharakaLocalPlayer(
	const Client::CCharacter& character, const LostArk::Shared::PLAYER_SNAPSHOT& player, const uint32_t serverTick)
{
	static uint32_t lastAction = UINT32_MAX, lastStartTick = 0u, lastLogTick = 0u, divergedLogs = 0u;
	const auto transform = character.Get_Transform();

	// 판단 1. transform의 멤버 Get_State에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == transform)
	{
		return;
	}

	float3_t visual{};

	XMStoreFloat3(&visual, transform->Get_State(STATE::POSITION));

	const float dx = visual.x - player.fPositionX, dy = visual.y - player.fPositionY, dz = visual.z - player.fPositionZ;
	const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
	const bool edge = static_cast<uint32_t>(player.eAction) != lastAction || player.iActionStartTick != lastStartTick;

	if (edge)
	{
		divergedLogs = 0u;
	}

	const bool diverged = LostArk::Shared::PLAYER_ACTION_STATE::NONE == player.eAction && distance > 1.5f &&
						  divergedLogs < 16u && serverTick - lastLogTick >= 30u;

	if (!edge && !diverged)
	{
		return;
	}

	if (diverged)
	{
		++divergedLogs;
	}

	lastAction = static_cast<uint32_t>(player.eAction);
	lastStartTick = player.iActionStartTick;
	lastLogTick = serverTick;
	char detail[512]{};
	std::snprintf(
		detail,
		sizeof(detail),
		"kind=%s tick=%u action=%u start=%u canPredict=%d moveGoal=%d moveSeq=%u "
		"server=(%.3f,%.3f,%.3f) visual=(%.3f,%.3f,%.3f) distance=%.3f",
		edge ? "edge" : "diverged",
		serverTick,
		static_cast<unsigned>(player.eAction),
		player.iActionStartTick,
		player.canPredictMove ? 1 : 0,
		player.hasMoveGoal ? 1 : 0,
		player.iLastProcessedMoveSequence,
		player.fPositionX,
		player.fPositionY,
		player.fPositionZ,
		visual.x,
		visual.y,
		visual.z,
		distance);
	Client::Write_EffectFailureDiagnostic("maharaka.localplayer", detail);
}

using Client::CValtan;
constexpr string_view KOUKU_SAYDON_BOSS_ARCHETYPE = "BOSS_KOUKUSAYDON_G1_KOUKU";
constexpr string_view KOUKU_SAYDON_ENCOUNTER = "ENCOUNTER_KOUKUSAYDON_G1";

// 대표 호출 위치 · CClientReplication::Apply_WorldEntitySpawn (archetypeId에 spawned.strArchetypeId 전달)
// archetypeId가 "BOSS_KOUKUSAYDON_G1_SAYDON", "BOSS_KOUKUSAYDON_G3_SAYDON", "BOSS_KOUKUSAYDON_G2_KOUKU" 허용 토큰 중 하나인지 확인한다.
bool Is_KoukuSaydonDependentArchetype(const string_view archetypeId)
{
	return archetypeId == "BOSS_KOUKUSAYDON_G1_SAYDON" || archetypeId == "BOSS_KOUKUSAYDON_G3_SAYDON" ||
		   archetypeId == "BOSS_KOUKUSAYDON_G2_KOUKU";
}

// 아레나 보스와 같은 몸체를 쓰는 분신은 catalog 계열을 공유하지만 NetEntityId별 CKoukuSaydon을 소유한다.
// 대표 호출 위치 · CClientReplication::Apply_KoukuBundleState (archetypeId에 entity.strArchetypeId 전달)
bool Is_KoukuSaydonArenaBoss(
	const string_view archetypeId,
	const string_view encounterId,
	const LostArk::Shared::NET_ENTITY_ID ownerBossNetEntityId)
{
	return (LostArk::Shared::INVALID_NET_ENTITY_ID == ownerBossNetEntityId ||
			Is_KoukuSaydonDependentArchetype(archetypeId)) &&
		   encounterId == KOUKU_SAYDON_ENCOUNTER &&
		   Client::CLoading_BossKoukuSaydon::Is_ArenaBossArchetype(archetypeId);
}

Client::COMBAT_DEBUG_VISIBILITY_SNAPSHOT g_CombatDebugVisibility = []
{
	Client::COMBAT_DEBUG_VISIBILITY_SNAPSHOT Visibility{};
	Visibility.iRevision = 1u;
	return Visibility;
}();

// 대표 호출 위치 · CClientReplication::Reload_PrimaryValtanPresentationAuthoring
// 발탄 오디션과 패턴 흐름의 최신 상태를 반영하고 재생 중인 사운드 변경을 차단하는 조건이 있는지 검사한다.
bool_t Can_ReloadValtanPresentationWithoutResettingLiveSound(string& strOutStatus)
{
	// 판단 1. 차단 사유는 상태 문자열로 돌려준다.
	Client::CValtanPatternTestService& Test = Client::CValtanPatternTestService::Get();

	Client::CValtanPatternFlowService& Flow = Client::CValtanPatternFlowService::Get();
	Test.Update();
	Flow.Update();

	if (Test.Has_PatternSoundMutationBarrier() || Flow.Has_PatternSoundMutationBarrier())
	{
		strOutStatus =
			"Authoritative Valtan presentation reload is blocked while a Pattern/Restart/Next/Flow occurrence owns the pinned Pattern Sound receipt; cue attempt state was preserved.";
		return false;
	}

	strOutStatus.clear();

	return true;
}

// 대표 호출 위치 · CClientReplication::Apply_Spawn (spawned에 pending->second 전달)
// 반환할 record의 iPlayerId에 spawned.iPlayerId를 기록한다. iNetEntityId에는 spawned.iNetEntityId를 대응시킨다.
Client::NET_PLAYER_RECORD Make_Record(const LostArk::Shared::S2C_PLAYER_SPAWNED& spawned)
{
	Client::NET_PLAYER_RECORD record{};

	record.iPlayerId = spawned.iPlayerId;

	record.iNetEntityId = spawned.iNetEntityId;

	record.eCharacterClass = spawned.eCharacterClass;
	record.eControlKind = spawned.eControlKind;

	record.strNickName = spawned.strNickName;
	record.strWaterpangNpcArchetypeId = spawned.strWaterpangNpcArchetypeId;
	record.iVoiceType = spawned.iVoiceType;
	record.strAppearanceJson = spawned.strAppearanceJson;

	record.fPositionX = spawned.fPositionX;
	record.fPositionY = spawned.fPositionY;
	record.fPositionZ = spawned.fPositionZ;

	record.fYawDegrees = spawned.fYawDegrees;

	return record;
}
// 같은 NetEntityId의 생성 통지를 다시 받으면 두 생성 기록을 비교한다. 동일한 생성은 한 번만 적용하고 서로 다른 신원은 거절한다.
// 호출 위치 · CClientReplication::Apply_Spawn
bool Is_Same_Record(const Client::NET_PLAYER_RECORD& left, const Client::NET_PLAYER_RECORD& right)
{
	return left.iPlayerId == right.iPlayerId && left.iNetEntityId == right.iNetEntityId &&
		   left.eCharacterClass == right.eCharacterClass && left.eControlKind == right.eControlKind &&
		   left.strNickName == right.strNickName &&
		   left.strWaterpangNpcArchetypeId == right.strWaterpangNpcArchetypeId && left.iVoiceType == right.iVoiceType &&
		   left.strAppearanceJson == right.strAppearanceJson && left.fPositionX == right.fPositionX &&
		   left.fPositionY == right.fPositionY && left.fPositionZ == right.fPositionZ &&
		   left.fYawDegrees == right.fYawDegrees;
}

// 호출 위치 · CClientReplication::Apply_WorldSnapshot (iTargetNetEntityId에 entity.iPatternTargetNetEntityId 전달)
CValtan::PATTERN_TARGET_SNAPSHOT_POSE Resolve_ValtanPatternTargetSnapshotPose(
	const span<const LostArk::Shared::PLAYER_SNAPSHOT> players, const LostArk::Shared::NET_ENTITY_ID iTargetNetEntityId)
{
	CValtan::PATTERN_TARGET_SNAPSHOT_POSE pose;
	pose.iNetEntityId = iTargetNetEntityId;

	// 판단 1. LostArk::Shared::INVALID_NET_ENTITY_ID 상태에서는 호출자에게 pose를 반환한다.
	if (LostArk::Shared::INVALID_NET_ENTITY_ID == iTargetNetEntityId)
	{
		return pose;
	}

	bool_t bFound = false;

	for (const LostArk::Shared::PLAYER_SNAPSHOT& player : players)
	{
		// 판단 2. 이번 순회가 찾는 엔티티 ID는 iTargetNetEntityId다. player.iNetEntityId가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (player.iNetEntityId != iTargetNetEntityId)
		{
			continue;
		}

		// 판단 3. 대상 ID가 여러 번 나오면 어느 위치가 유효한지 결정할 수 없다. 진단에 쓸 ID는 보존하고 이 연출의 위치만 무효화한다.
		if (bFound)
		{
			pose.bHasFinitePose = false;
			return pose;
		}

		bFound = true;

		// 판단 4. player.fPositionX가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(player.fPositionX) || !std::isfinite(player.fPositionY) ||
			!std::isfinite(player.fPositionZ) || !std::isfinite(player.fYawDegrees))
		{
			continue;
		}

		pose.vPosition = float3_t(player.fPositionX, player.fPositionY, player.fPositionZ);
		pose.fYawDegrees = player.fYawDegrees;
		pose.bHasFinitePose = true;
	}

	return pose;
}
NS_END

using namespace ClientReplicationDetail;

NS_BEGIN(Client)

COMBAT_DEBUG_VISIBILITY_SNAPSHOT CClientReplication::Get_GlobalCombatDebugVisibility()
{
	return g_CombatDebugVisibility;
}

// 전투 디버그 가시성이 실제로 바뀌었을 때 새 리비전과 표시값을 함께 기록한다. 각 복제 인스턴스는 이 리비전으로 갱신을 감지한다.
void CClientReplication::Set_GlobalCombatDebugVisibility(const COMBAT_DEBUG_VISIBILITY_SNAPSHOT& Visibility)
{
	if (g_CombatDebugVisibility.Has_SameVisibility(Visibility))
	{
		return;
	}

	const uint64_t iNextRevision = COMBAT_DEBUG_VISIBILITY_SNAPSHOT::Next_Revision(g_CombatDebugVisibility.iRevision);
	g_CombatDebugVisibility = Visibility;
	g_CombatDebugVisibility.iRevision = iNextRevision;
}

// 호출 위치 · CClientReplication::Reset_World
// 기존 쿠크 응답을 비우고 앞으로 기다릴 요청 순번과 현재 월드 수신 세대를 저장해 이전 요청의 응답과 구별한다.
void CClientReplication::Expect_KoukuRaidReply(const uint32_t requestSequence)
{
	m_KoukuRaidReply = {};
	m_iKoukuRaidReplyRequestSequence = requestSequence;
	m_iKoukuRaidReplyWorldGeneration = requestSequence ? CNetworkManager::Get().Get_WorldInboundGeneration() : 0u;
}

// 호출 위치 · CClientReplication::Are_ColosseumCharactersReady
// 네트워크 관리자가 받은 투기장 경기 상태를 읽어 레벨에 제공한다.
const LostArk::Shared::S2C_COLOSSEUM_MATCH_STATE& CClientReplication::Get_ColosseumMatchState() const
{
	return CNetworkManager::Get().Get_ColosseumMatchState();
}

// 투기장 경기 시계를 계산할 기준인 네트워크 관리자의 서버 틱을 조회한다.
double CClientReplication::Get_ColosseumServerTick() const
{
	return CNetworkManager::Get().Get_ColosseumServerTick();
}

// 현재 경기 참가자의 복제 캐릭터와 필요한 행동 표현이 모두 준비됐는지 확인한다. 하나라도 미준비이면 입장 표현을 기다린다.
bool CClientReplication::Are_ColosseumCharactersReady() const
{
	const auto& state = Get_ColosseumMatchState();

	if (!state.iMatchId || state.Participants.empty() || state.Participants.size() != state.iExpectedPlayers)
	{
		return false;
	}

	vector<REPLICATED_PLAYER_VIEW> players;

	Collect_PlayerViews(players);

	for (const auto& participant : state.Participants)
	{
		if (m_PendingPlayerSpawns.contains(participant.iNetEntityId) ||
			m_PendingPlayerPresentations.contains(participant.iNetEntityId) ||
			m_FailedPlayerSpawnClasses.contains(participant.iNetEntityId) ||
			m_FailedAvatarPresentations.contains(participant.iNetEntityId) ||
			!m_AppliedAvatarByNetEntityId.contains(participant.iNetEntityId))
		{
			return false;
		}

		const auto found = std::find_if(
			players.begin(),
			players.end(),
			[&](const auto& player)
			{
				return player.iPlayerId == participant.iPlayerId && player.iNetEntityId == participant.iNetEntityId;
			});

		// 판단 1. players의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (found == players.end())
		{
			return false;
		}

		const auto character = found->pCharacter.lock();
		LostArk::Shared::PLAYER_ACTION_STATE action{};

		if (!character || !character->Get_Transform() || !character->Try_Get_NetworkActionState(action))
		{
			return false;
		}
	}

	return true;
}

// 레벨의 메인 스레드가 한 프레임에 도착한 사건을 처리한다. 서버가 보낸 순서를 지키고,
// 아직 사건이 없는 프레임도 이전에 시작한 모델 준비와 연출을 계속 진행한다.
bool CClientReplication::Update()
{
	// 피격 표시는 한 프레임만 유효하다. 다음 스냅샷을 읽기 전에 미소비 ID를 버린다.
	m_PendingWorldCombatHits.clear();

	// Engine::CProfilerScope updateScope(
	//     CGameInstance::Get().Get_Profiler(), "Replication.Update");

	// 판단 1. 레벨의 장치와 레이어가 준비되기 전에는 사건을 꺼내지 않는다.
	if (!m_isInitialized)
	{
		return false;
	}

	Sync_GlobalCombatDebugVisibility();
	CNetworkManager& networkManager = CNetworkManager::Get();

	// 판단 2. 연결이 끊긴 첫 프레임에만 캐릭터 상태를 보관하고 레벨에 복귀를 알린다.
	if (!networkManager.Is_Connected())
	{
		if (m_wasConnected)
		{
			CCharacterSelectionState::Capture_ActiveWorldState();
			Reset_World();
			m_hasPendingConnectionLoss = true;
		}

		// 끊어진 연결의 사건은 적용할 월드가 없다. 다음 연결로 넘어가지 않도록 비운다.
		CLIENT_REPLICATION_EVENT ignored{};

		while (networkManager.Try_Consume_ReplicationEvent(ignored))
		{
		}

		m_wasConnected = false;
		return true;
	}

	// 판단 3. 전환 승인이 끝난 뒤에도 이전 레벨이 한 번 더 갱신될 수 있다.
	// 연결은 살아 있으므로 목적지 레벨이 읽을 사건을 큐에 그대로 둔다.
	if (!Owns_WorldInbound())
	{
		return true;
	}

	m_wasConnected = true;

	// 판단 4. 처리 중 복원 거절이나 월드 전환이 일어나면 다음 사건을 꺼내기 전에 멈춘다.
	// 개별 적용 실패만으로는 그 뒤에 도착한 제거 통지나 최신 스냅샷을 건너뛰지 않는다.
	bool allSucceeded = true;
	CLIENT_REPLICATION_EVENT event{};

	while (Owns_WorldInbound() && networkManager.Try_Consume_ReplicationEvent(event))
	{
		if (!Apply_ReplicationEvent(event))
		{
			allSucceeded = false;
		}
	}

	// 판단 5. 마지막 사건으로 세대가 바뀐 경우에도 이전 월드의 연출은 더 이상 갱신하지 않는다.
	if (!Owns_WorldInbound())
	{
		return allSucceeded;
	}

	if (!Advance_PlayerAssetPreparation())
	{
		allSucceeded = false;
	}

	Advance_GuideBubbles();
	Update_DeathPresentations();
	Update_WaterGunSpeedAnchors();
#ifdef _DEBUG
	if (m_CombatDebugVisibility.bCombatObjectHit)
	{
		Draw_CombatObjectHitAreaDebug();
	}
#endif
	return allSucceeded;
}

// Initialize에서 받은 세대가 지금도 유효한지 매번 확인한다. 0은 월드 소유권을 받기 전의 값이다.
bool CClientReplication::Owns_WorldInbound() const
{
	return m_iOwnedWorldInboundGeneration != 0u &&
		   m_iOwnedWorldInboundGeneration == CNetworkManager::Get().Get_WorldInboundGeneration();
}

// Update가 꺼낸 사건 하나를 차용한다. 다음 반복이 같은 event를 덮어쓰므로 레벨이 나중에
// 소비할 투표, 요청 결과, 시퀀스 등은 해당 멤버에 값을 복사한다.
bool CClientReplication::Apply_ReplicationEvent(const CLIENT_REPLICATION_EVENT& event)
{
	switch (event.eType)
	{
	// 생성과 제거는 서버 ID로 객체를 찾는다. 각각의 적용 결과는 Update가 프레임 단위로 모은다.
	case CLIENT_REPLICATION_EVENT_TYPE::PLAYER_SPAWNED:
		return Apply_Spawn(event.PlayerSpawned);
	case CLIENT_REPLICATION_EVENT_TYPE::WORLD_ENTITY_SPAWNED:
		return Apply_WorldEntitySpawn(event.WorldEntitySpawned);
	case CLIENT_REPLICATION_EVENT_TYPE::COMBAT_OBJECT_SPAWNED:
		return Apply_CombatObjectSpawn(event.CombatObjectSpawned);
	case CLIENT_REPLICATION_EVENT_TYPE::COMBAT_OBJECT_PRESENTATION:
		return Apply_CombatObjectPresentationEvent(event.CombatObjectPresentation);
	case CLIENT_REPLICATION_EVENT_TYPE::WORLD_ENTITY_DESPAWNED:
		return Apply_WorldEntityDespawn(event.WorldEntityDespawned);
	case CLIENT_REPLICATION_EVENT_TYPE::COMBAT_OBJECT_DESPAWNED:
		return Apply_CombatObjectDespawn(event.CombatObjectDespawned);
	case CLIENT_REPLICATION_EVENT_TYPE::PLAYER_DESPAWNED:
		return Apply_Despawn(event.PlayerDespawned);

	// 월드의 한 틱을 표시할 상태와 맵에 누적할 파괴 변경은 각각의 처리기가 검증한다.
	case CLIENT_REPLICATION_EVENT_TYPE::WORLD_SNAPSHOT:
		return Apply_WorldSnapshot(event.WorldSnapshot);
	case CLIENT_REPLICATION_EVENT_TYPE::WORLD_DESTRUCTION_FULL_SYNC:
		return Apply_WorldDestructionFullSync(event.WorldDestructionFullSync);
	case CLIENT_REPLICATION_EVENT_TYPE::WORLD_DESTRUCTION_DELTA:
		return Apply_WorldDestructionDelta(event.WorldDestructionDelta);
	case CLIENT_REPLICATION_EVENT_TYPE::ENCOUNTER_PROP_SYNC:
		return Apply_EncounterPropSync(event.EncounterPropSync);

	// 캐릭터 회수와 복원은 현재 요청을 확인한다. 강화 응답과 인벤토리 전체 상태는 별개로 도착한다.
	case CLIENT_REPLICATION_EVENT_TYPE::CAPTURE_CHARACTER_RESULT:
		CCharacterSelectionState::Apply_CaptureResult(event.CaptureCharacterResult, m_iOwnedWorldInboundGeneration);
		break;
	case CLIENT_REPLICATION_EVENT_TYPE::UPGRADE_EQUIPMENT_RESULT:
		CCombatHUDViewModel::Get().Apply_UpgradeEquipmentResult(event.UpgradeEquipmentResult);
		break;
	case CLIENT_REPLICATION_EVENT_TYPE::RESTORE_CHARACTER_RESULT:
		Apply_RestoreCharacterResult(event.RestoreCharacterResult);
		break;
	case CLIENT_REPLICATION_EVENT_TYPE::INVENTORY_SNAPSHOT:
		return Apply_InventorySnapshot(event.InventorySnapshot);

	// 이동 결과와 투표는 레벨 UI가 한 번 꺼내 읽을 때까지 마지막 응답을 보관한다.
	case CLIENT_REPLICATION_EVENT_TYPE::PARTY_INVITE_RECEIVED:
		Apply_PartyInviteReceived(event.PartyInviteReceived);
		break;
	case CLIENT_REPLICATION_EVENT_TYPE::PARTY_ROSTER:
		Apply_PartyRoster(event.PartyRoster);
		break;
	case CLIENT_REPLICATION_EVENT_TYPE::PARTY_TRANSFER_RESULT:
		m_PendingPartyTransferResult = event.PartyTransferResult;
		m_hasPendingPartyTransferResult = true;
		break;
	case CLIENT_REPLICATION_EVENT_TYPE::RAID_ENTRY_PROMPT:
		m_PendingRaidEntryPrompt = event.RaidEntryPrompt;
		m_hasPendingRaidEntryPrompt = true;
		break;
	case CLIENT_REPLICATION_EVENT_TYPE::RAID_ENTRY_VOTE:
		m_PendingRaidEntryVote = event.RaidEntryVote;
		m_hasPendingRaidEntryVote = true;
		break;

	// 화면에 띄울 시각과 대사 수명은 각 표현 코드가 정한다.
	case CLIENT_REPLICATION_EVENT_TYPE::GUIDE_PROMPT:
		Apply_GuidePrompt(event.GuidePrompt);
		break;
	case CLIENT_REPLICATION_EVENT_TYPE::GUIDE_STATE:
		Apply_GuideState(event.GuideState);
		break;
	case CLIENT_REPLICATION_EVENT_TYPE::CHAT_RECEIVED:
		Apply_ChatReceived(event.ChatReceived);
		break;
	case CLIENT_REPLICATION_EVENT_TYPE::INTERACT_PROMPT:
		// 판단 1. 이전 배치의 늦은 해제 통지가 새 안내를 닫지 않도록 현재 ID를 확인한다.
		if (event.InteractPrompt.bAvailable)
		{
			m_strInteractPromptTriggerId = event.InteractPrompt.strTriggerPlacementId;
		}
		else if (m_strInteractPromptTriggerId == event.InteractPrompt.strTriggerPlacementId)
		{
			m_strInteractPromptTriggerId.clear();
		}
		CCombatHUDViewModel::Get().Set_InteractPromptTriggerId(m_strInteractPromptTriggerId);
		break;

	case CLIENT_REPLICATION_EVENT_TYPE::KOUKUSAYDON_RAID_STATE:
		Apply_KoukuRaidState(event.KoukuRaidState);
		break;
	case CLIENT_REPLICATION_EVENT_TYPE::KOUKUSAYDON_BUNDLE_STATE:
		Apply_KoukuBundleState(event.KoukuBundleState);
		break;
	case CLIENT_REPLICATION_EVENT_TYPE::WORLD_SEQUENCE_PLAY:
		// 판단 2. 전투 아이템은 복제한 버프 만료 시각에 맞춰 표현하므로 레벨에서 중복 재생하지 않는다.
		if (!event.WorldSequencePlay.strSequenceInstanceId.starts_with("world.item.use."))
		{
			m_PendingWorldSequencePlays.push_back(event.WorldSequencePlay);
		}
		break;
	}

	// 위에서 bool을 반환하지 않은 통지는 자체 상태와 진단을 갱신하고 프레임의 누적 결과를 유지한다.
	return true;
}

// 복원 거절은 로비 복귀 절차가 처리한다. 연결을 닫으면 Update가 다음 사건의 세대를 다시 확인한다.
void CClientReplication::Apply_RestoreCharacterResult(const LostArk::Shared::S2C_RESTORE_CHARACTER_RESULT& result)
{
	// 판단 1. 현재 요청과 맞지 않는 응답은 칭호와 연결 상태를 그대로 둔다.
	if (!CCharacterSelectionState::Apply_RestoreResult(result))
	{
		return;
	}

	// 판단 2. 복원이 승인되면 서버가 확정한 칭호를 복구한다.
	if (result.eResult == LostArk::Shared::CHARACTER_RESTORE_RESULT::APPLIED)
	{
		CCombatHUDViewModel::Get().Apply_RestoredHonorTitle(result.iHonorTitleId);
		return;
	}

	CLevelTransitionService::Report_Recovery(
		LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_IDENTITY_COMMIT_FAILED,
		"character.restore-rejected",
		"Server rejected the session character state. The session roster was preserved.",
		E_FAIL);
	CNetworkManager::Get().Close_ServerConnection();
	CLevelTransitionService::Request_Load(LEVEL::LOBBY, "character.restore-rejected");
}

// 하나의 패킷이 요청자에 대한 회신과 참가자 전체에 대한 진행 통지를 겸할 수 있다.
// 두 기록은 덮어쓸 수 있는 조건이 달라 각각 검사한다.
void CClientReplication::Apply_KoukuRaidState(const LostArk::Shared::S2C_KOUKUSAYDON_RAID_STATE& state)
{
	// 판단 1. 수신 레벨과 패킷이 모두 쿠크 아레나일 때만 두 기록을 갱신한다.
	if (m_Desc.iLayerLevelIndex != ETOUI(LEVEL::KOUKUSAYDON_ARENA) ||
		state.eWorldId != LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA)
	{
		return;
	}

	// 판단 2. 이 세대에 내가 보낸 요청의 첫 응답만 받는다. 실행 번호가 있으면 소유자도 일치해야 한다.
	const CNetworkManager& networkManager = CNetworkManager::Get();

	if (m_iKoukuRaidReplyRequestSequence && !m_KoukuRaidReply.iRequestSequence &&
		m_iKoukuRaidReplyWorldGeneration == networkManager.Get_WorldInboundGeneration() &&
		state.iRequestSequence == m_iKoukuRaidReplyRequestSequence &&
		(!state.iRunEpoch || state.iOwnerPlayerId == networkManager.Get_LocalPlayerId()))
	{
		m_KoukuRaidReply = state;
	}

	// 판단 3. 실행 번호가 없는 응답은 현재 진행 중인 레이드를 지우지 않는다.
	if (state.iRunEpoch && state.iRunEpoch >= m_KoukuRaidState.iRunEpoch)
	{
		m_KoukuRaidState = state;
	}
}

// 진행 중인 쿠크 실행이 참조하는 원본과 편집본이 달라지면 다음 스냅샷에서 동작을 다시 연결한다.
void CClientReplication::Apply_KoukuBundleState(const LostArk::Shared::S2C_KOUKUSAYDON_BUNDLE_STATE& state)
{
	// 판단 1. 다른 월드나 이전 실행의 늦은 통지는 현재 표현을 바꾸지 않는다.
	if (m_Desc.iLayerLevelIndex != ETOUI(LEVEL::KOUKUSAYDON_ARENA) ||
		state.eWorldId != LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA ||
		state.iRunEpoch < m_KoukuBundleState.iRunEpoch)
	{
		return;
	}

	// 판단 2. 새 실행이거나 고정된 자료가 바뀌었을 때만 다시 준비한다.
	if (state.iRunEpoch != m_KoukuBundleState.iRunEpoch || !CLoading_BossKoukuSaydon::Matches_AdmittedRun(
															   state.iPinnedSourceRevision,
															   state.DraftRowsRevision,
															   state.iRunEpoch))
	{
		string status;

		if (!CLoading_BossKoukuSaydon::Admit_RunProduct(
				m_Desc.iLayerLevelIndex,
				state.iPinnedSourceRevision,
				state.DraftRowsRevision,
				state.iRunEpoch,
				status))
		{
			// 표현 승인 실패의 진단을 남겨도 아래에서 서버가 보낸 실행 상태는 보관한다.
			m_strPendingPresentationFailure = status;
			OutputDebugStringA(("[KoukuSaydonAnimation] " + status + "\n").c_str());
		}

		// 같은 큐의 스냅샷이 먼저 도착했을 수 있다. 해당 보스만 이전 바인딩을 무효화한다.
		for (auto& [id, entity] : m_WorldEntities)
		{
			if (Is_KoukuSaydonArenaBoss(entity.strArchetypeId, entity.strEncounterId, entity.iOwnerBossNetEntityId))
			{
				entity.strActiveActionId.clear();
			}
		}
	}

	m_KoukuBundleState = state;
}

void CClientReplication::Set_WorldCombatTargets(const vector<WORLD_COMBAT_TARGET>& targets)
{
	m_WorldCombatTargets.clear();

	// 판단 1. m_WorldCombatTargets에 넣을 값은 targets의 각 항목에서 가져온다.
	for (const auto& target : targets)
	{
		// 판단 1-1. target.object의 멤버 Trigger_HitFlash에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (target.iBodyNetEntityId == LostArk::Shared::INVALID_NET_ENTITY_ID ||
			m_WorldEntities.contains(target.iBodyNetEntityId) || !target.object || !target.object->Is_Visible())
		{
			continue;
		}

		m_WorldCombatTargets.push_back({target.iBodyNetEntityId, target.object});

		if (m_PendingWorldCombatHits.contains(target.iBodyNetEntityId))
		{
			target.object->Trigger_HitFlash();
		}
	}

	// 객체 풀에서 같은 자리를 재사용할 때 방금 끝난 연출의 피격이 새 객체에 적용되지 않게 한다.
	m_PendingWorldCombatHits.clear();
}

// 파괴 투영 대상과 전체 동기화 메시지를 확인해 월드 파괴 표현을 맞춘다. 반영 후 표현 세대를 갱신한다.
bool CClientReplication::Apply_WorldDestructionFullSync(
	const LostArk::Shared::S2C_WORLD_DESTRUCTION_FULL_SYNC& fullSync)
{
	if (nullptr == m_Desc.pWorldDestructionProjection || nullptr == m_Desc.pDeployPropRuntime)
	{
		m_strPendingPresentationFailure = "World destruction projection is not configured for this level.";
		m_hasFatalWorldDestructionFailure = true;
		return false;
	}

	string status;

	if (m_Desc.beforeWorldDestructionProjection && !m_Desc.beforeWorldDestructionProjection(status))
	{
		m_strPendingPresentationFailure = "World preview cleanup failed: " + status;
		m_hasFatalWorldDestructionFailure = true;
		return false;
	}

	// 판단 1. m_WorldDestructionLiveEvents.clear 호출은 Apply_Full 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸
	// 것으로 처리할 수 없다.
	if (!m_WorldDestructionProjectionRuntime
			 .Apply_Full(*m_Desc.pWorldDestructionProjection, fullSync, *m_Desc.pDeployPropRuntime, status))
	{
		m_strPendingPresentationFailure = std::move(status);
		m_hasFatalWorldDestructionFailure = true;
		return false;
	}

	m_WorldDestructionLiveEvents.clear();
	m_WorldDestructionDiagnostics = fullSync.Diagnostics;
	++m_iWorldDestructionPresentationGeneration;

	if (0u == m_iWorldDestructionPresentationGeneration)
	{
		++m_iWorldDestructionPresentationGeneration;
	}

	return true;
}

bool CClientReplication::Apply_EncounterPropSync(const LostArk::Shared::S2C_ENCOUNTER_PROP_SYNC& sync)
{
	// 판단 1. 소품 상태는 슬롯 전체를 교체한다. 이전 encounter 세대나 같은 세대의 오래된 틱은 무시해 사라진 기둥이 다시 나타나는 것을 막는다.
	if (sync.iEncounterEpoch < m_EncounterPropState.iEncounterEpoch ||
		(sync.iEncounterEpoch == m_EncounterPropState.iEncounterEpoch &&
		 sync.iServerTick < m_EncounterPropState.iServerTick))
	{
		return true;
	}

	m_EncounterPropState = sync;

	return true;
}

bool CClientReplication::Apply_InventorySnapshot(const LostArk::Shared::S2C_INVENTORY_SNAPSHOT& snapshot)
{
	// 서버는 현재 인벤토리 전체를 보내므로 이전 목록을 새 스냅샷으로 교체한다.
	m_InventoryState = snapshot;
	// F1과 제품 UI는 공통 HUD 모델을 읽는다. 레벨별 복제 상태와 같은 인벤토리를 그 모델에도 반영한다.
	CCombatHUDViewModel::Get().Apply_Inventory(snapshot);

	return true;
}

void CClientReplication::Apply_PartyInviteReceived(const LostArk::Shared::S2C_PARTY_INVITE_RECEIVED& received)
{
	// 대상에게 보류되는 초대는 서버에서도 하나다. 읽기 전에 더 최근 초대가 오면 새 초대로 교체한다.
	m_PendingPartyInvite = received;
	m_hasPendingPartyInvite = true;
}

bool CClientReplication::Try_Consume_PartyInviteReceived(LostArk::Shared::S2C_PARTY_INVITE_RECEIVED& outInvite)
{
	if (!m_hasPendingPartyInvite)
	{
		return false;
	}

	outInvite = m_PendingPartyInvite;
	m_hasPendingPartyInvite = false;

	return true;
}

void CClientReplication::Apply_PartyRoster(const LostArk::Shared::S2C_PARTY_ROSTER& roster)
{
	// 서버 roster 한 건이 멤버 전체를 담으므로 이전 멤버 목록을 교체한다.
	m_PartyRoster = roster;
	// 개인 가이드는 서버가 지정한 소유자 entity에 귀속된다. 가이드 despawn과 월드 초기화에서 안내 상태를 정리한다.
}

bool CClientReplication::Try_Consume_PartyTransferResult(LostArk::Shared::S2C_PARTY_TRANSFER_RESULT& outResult)
{
	// 판단 1. 서버 파티 이동 결과를 대기 플래그가 켜진 경우에만 출력으로 전달하고 플래그를 내린다. 같은 이동 결과는 한 번만 소비한다.
	if (!m_hasPendingPartyTransferResult)
	{
		return false;
	}

	outResult = m_PendingPartyTransferResult;
	m_hasPendingPartyTransferResult = false;

	return true;
}

bool CClientReplication::Try_Consume_RaidEntryPrompt(LostArk::Shared::S2C_RAID_ENTRY_PROMPT& outPrompt)
{
	// 판단 1. outPrompt 갱신에 필요한 m_hasPendingRaidEntryPrompt의 조건을 먼저 확인한다. !m_hasPendingRaidEntryPrompt인
	// 경우에는 false를 반환한다.
	if (!m_hasPendingRaidEntryPrompt)
	{
		return false;
	}

	outPrompt = m_PendingRaidEntryPrompt;
	m_hasPendingRaidEntryPrompt = false;

	return true;
}

// 대기 중인 레이드 입장 투표 결과를 넘긴 뒤 대기 플래그를 내린다. 대기 결과가 없으면 false다.
bool CClientReplication::Try_Consume_RaidEntryVote(LostArk::Shared::S2C_RAID_ENTRY_VOTE& outVote)
{
	// 판단 1. outVote 갱신에 필요한 m_hasPendingRaidEntryVote의 조건을 먼저 확인한다. !m_hasPendingRaidEntryVote인 경우에는
	// false를 반환한다.
	if (!m_hasPendingRaidEntryVote)
	{
		return false;
	}

	outVote = m_PendingRaidEntryVote;
	m_hasPendingRaidEntryVote = false;

	return true;
}

void CClientReplication::Apply_GuidePrompt(const LostArk::Shared::S2C_GUIDE_PROMPT& prompt)
{
	// 판단 1. 소유 상태는 개인 대사보다 먼저 온다. 안내가 끝났거나 소유자가 달라졌으면 이전에 예약된 대사를 버린다.
	if (!m_GuideState || m_GuideState->iGuideNetEntityId != prompt.iGuideNetEntityId ||
		!m_GuideState->iOwnerNetEntityId ||
		m_GuideState->iOwnerNetEntityId != CNetworkManager::Get().Get_LocalEntityId())
	{
		return;
	}

	// 생성 통지와 대사는 같은 순서 보장 큐를 지난다. 몸체를 준비 중이어도 서버가 지정한 ID로 대사를 보류할 수 있다.
	const auto* record = m_Registry.Find_Record(prompt.iGuideNetEntityId);
	const auto pending = m_PendingPlayerSpawns.find(prompt.iGuideNetEntityId);
	const bool committed = record && record->eControlKind == PLAYER_CONTROL_KIND::GUIDE_AI;
	const bool staged =
		pending != m_PendingPlayerSpawns.end() && pending->second.eControlKind == PLAYER_CONTROL_KIND::GUIDE_AI;

	if (!committed && !staged)
	{
		return;
	}

	auto& lastSequence = m_GuidePromptSequences[prompt.iGuideNetEntityId];

	if (prompt.iEventSequence <= lastSequence)
	{
		return;
	}

	lastSequence = prompt.iEventSequence;
	auto& pendingBubbles = m_PendingGuideBubbles[prompt.iGuideNetEntityId];

	if (pendingBubbles.size() >= 16u)
	{
		pendingBubbles.pop_front();
	}

	pendingBubbles.push_back(prompt);

	if (m_PendingChatLines.size() >= MAX_PENDING_CHAT_LINES)
	{
		m_PendingChatLines.erase(m_PendingChatLines.begin());
	}

	m_PendingChatLines.push_back(
		CHAT_LINE{committed ? record->strNickName : pending->second.strNickName, prompt.strText});
}

void CClientReplication::Advance_GuideBubbles()
{
	const auto now = std::chrono::steady_clock::now();

	for (auto& [entityId, queue] : m_PendingGuideBubbles)
	{
		// 판단 1. queue에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
		if (queue.empty())
		{
			continue;
		}

		OBJECT_HANDLE handle{};

		// 판단 2. m_ChatBubblesByNetEntityId.find도 entityId를 사용하므로 먼저 Find_Handle의 결과를 확인한다. 이 항목은 건너뛴다.
		if (!m_Registry.Find_Handle(entityId, handle) || !m_Registry.Resolve(handle))
		{
			continue;
		}

		const auto active = m_ChatBubblesByNetEntityId.find(entityId);

		// 판단 3. active와 m_ChatBubblesByNetEntityId.end가 일치하는 항목만 대상으로 삼기 위해 나머지는 이번 순회에서 건너뛴다.
		if (active != m_ChatBubblesByNetEntityId.end() && active->second.ExpireAt > now)
		{
			continue;
		}

		// 실제 캐릭터가 준비되어 말풍선을 표시할 수 있는 순간부터 표시 시간을 잰다.
		const auto& prompt = queue.front();

		m_ChatBubblesByNetEntityId[entityId] =
			CHAT_BUBBLE_ENTRY{prompt.strText, now + std::chrono::milliseconds(prompt.iDurationMs)};
		queue.pop_front();
	}
}

// 가이드 엔티티를 복제 레지스트리에서 찾고 해당 가이드 표현을 서버 상태에 맞춘 뒤 최근 가이드 상태를 기록한다.
void CClientReplication::Apply_GuideState(const LostArk::Shared::S2C_GUIDE_STATE& state)
{
	const auto* record = m_Registry.Find_Record(state.iGuideNetEntityId);
	const auto pending = m_PendingPlayerSpawns.find(state.iGuideNetEntityId);

	// 판단 1. 가이드 상태가 도착하는 순서와 캐릭터 생성 등록 순서가 다를 수 있다. 레지스트리에 아직 없으면 대기 중인 생성 정보도 확인한다.
	if ((!record || record->eControlKind != LostArk::Shared::PLAYER_CONTROL_KIND::GUIDE_AI) &&
		(pending == m_PendingPlayerSpawns.end() ||
		 pending->second.eControlKind != LostArk::Shared::PLAYER_CONTROL_KIND::GUIDE_AI))
	{
		return;
	}

	if (m_GuideState && m_GuideState->iGuideNetEntityId == state.iGuideNetEntityId &&
		state.iServerTick < m_GuideState->iServerTick)
	{
		return;
	}

	if (!state.iOwnerNetEntityId || !m_GuideState || m_GuideState->iOwnerNetEntityId != state.iOwnerNetEntityId)
	{
		m_PendingGuideBubbles.erase(state.iGuideNetEntityId);
		m_ChatBubblesByNetEntityId.erase(state.iGuideNetEntityId);
	}

	m_GuideState = state;
}

void CClientReplication::Apply_ChatReceived(const LostArk::Shared::S2C_CHAT& received)
{
	m_ChatBubblesByNetEntityId[received.iFromNetEntityId] =
		CHAT_BUBBLE_ENTRY{received.strText, std::chrono::steady_clock::now() + CHAT_BUBBLE_DURATION};

	// 판단 1. 보낸 사람의 채팅도 서버 방송에서 한 번만 추가한다. 방의 모든 참가자가 같은 닉네임과 본문을 읽는다.
	if (m_PendingChatLines.size() >= MAX_PENDING_CHAT_LINES)
	{
		m_PendingChatLines.erase(m_PendingChatLines.begin());
	}

	m_PendingChatLines.push_back(CHAT_LINE{received.strFromNickname, received.strText});
}

void CClientReplication::Drain_ChatLines(vector<CHAT_LINE>& outLines)
{
	outLines = std::move(m_PendingChatLines);
	m_PendingChatLines.clear();
}

// 직접 호출 · CWorldPlayerChatBubbleView::Render(WorldPlayerChatBubbleView.cpp)
// 네트워크 엔티티 ID로 활성 말풍선을 찾아 표시할 텍스트를 복사한다. 유효한 말풍선이 없는 캐릭터에는 텍스트를 제공하지 않는다.
bool CClientReplication::Try_Get_ActiveChatBubble(
	const LostArk::Shared::NET_ENTITY_ID netEntityId, string& outText) const
{
	const auto found = m_ChatBubblesByNetEntityId.find(netEntityId);

	// 판단 1. m_ChatBubblesByNetEntityId의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (m_ChatBubblesByNetEntityId.end() == found || std::chrono::steady_clock::now() >= found->second.ExpireAt)
	{
		return false;
	}

	outText = found->second.strText;

	return true;
}

bool CClientReplication::Initialize(const DESC& desc)
{
	// 판단 1. 장치·레이어와 파괴 연출의 짝을 확인하고 맵 내비게이션까지 준비한 뒤 이 레벨이 소비할 월드 세대를 보관한다.
	// 실패 조건 1. HUD를 만들 장치와 컨텍스트, 입력 인수가 모두 있어야 한다.
	// 실패 조건 2. HUD 뷰 모델까지 준비해야 첫 프레임이 사용할 상태가 완성된다.
	if (nullptr == desc.pDevice || nullptr == desc.pContext || desc.strMapAreaId.empty() ||
		desc.strPlayerLayerTag.empty() || desc.strWorldEntityLayerTag.empty() ||
		((nullptr == desc.pDeployPropRuntime) != (nullptr == desc.pWorldDestructionProjection)) ||
		(nullptr != desc.pWorldDestructionProjection && !desc.pWorldDestructionProjection->Is_Ready()) ||
		!CCombatHUDViewModel::Get().Initialize_Definitions())
	{
		return false;
	}

	MAP_NAVIGATION_CONTRACT navigationContract{};
	string navigationStatus;

	if (!CMapNavigationContract::Resolve_Area(desc.strMapAreaId, navigationContract, navigationStatus) ||
		!navigationContract.runtimeGridAvailable || navigationContract.prototypeTag.empty())
	{
		OutputDebugStringA(("Client replication navigation unavailable: " + navigationStatus + "\n").c_str());
		return false;
	}

	m_Desc = desc;
	m_strLocalPlayerNavigationPrototypeTag = std::move(navigationContract.prototypeTag);
	m_isInitialized = true;
	m_wasConnected = CNetworkManager::Get().Is_Connected();
	m_iOwnedWorldInboundGeneration = CNetworkManager::Get().Get_WorldInboundGeneration();
	m_hasPendingConnectionLoss = !m_wasConnected;
	m_hasFatalWorldDestructionFailure = false;
	m_WorldDestructionProjectionRuntime.Reset();
	Clear_DeferredLocalCharacterClassReplacement();
	m_iNextDeferredLocalCharacterClassReplacementGeneration = 1u;
	Sync_GlobalCombatDebugVisibility();

	return true;
}

// 투영 대상에 서버가 보낸 파괴 변경분을 적용하고 동일 메시지의 진단 정보를 보관한다.
bool CClientReplication::Apply_WorldDestructionDelta(const LostArk::Shared::S2C_WORLD_DESTRUCTION_DELTA& delta)
{
	if (nullptr == m_Desc.pWorldDestructionProjection || nullptr == m_Desc.pDeployPropRuntime)
	{
		m_strPendingPresentationFailure = "World destruction projection is not configured for this level.";
		m_hasFatalWorldDestructionFailure = true;
		return false;
	}

	string status;
	vector<LostArk::Shared::WORLD_DESTRUCTION_EVENT_WIRE> liveEvents;

	if (m_Desc.beforeWorldDestructionProjection && !m_Desc.beforeWorldDestructionProjection(status))
	{
		m_strPendingPresentationFailure = "World preview cleanup failed: " + status;
		m_hasFatalWorldDestructionFailure = true;
		return false;
	}

	if (!m_WorldDestructionProjectionRuntime
			 .Apply_Delta(*m_Desc.pWorldDestructionProjection, delta, *m_Desc.pDeployPropRuntime, status, &liveEvents))
	{
		m_strPendingPresentationFailure = std::move(status);
		m_hasFatalWorldDestructionFailure = true;
		return false;
	}

	constexpr size_t MAX_PENDING_PRESENTATION_EVENTS = LostArk::Shared::MAX_WORLD_DESTRUCTION_EVENTS * 2u;

	// 판단 1. m_WorldDestructionLiveEvents에 넣을 값은 liveEvents의 각 항목에서 가져온다.
	for (LostArk::Shared::WORLD_DESTRUCTION_EVENT_WIRE& event : liveEvents)
	{
		if (m_WorldDestructionLiveEvents.size() >= MAX_PENDING_PRESENTATION_EVENTS)
		{
			m_strPendingPresentationFailure = "World destruction debris cue queue reached its presentation-only limit.";
			break;
		}

		m_WorldDestructionLiveEvents.push_back(std::move(event));
	}

	m_WorldDestructionDiagnostics = delta.Diagnostics;

	return true;
}

// 현재 m_hasPendingConnectionLoss 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
bool CClientReplication::Has_PendingConnectionLoss() const
{
	return m_hasPendingConnectionLoss;
}

// 연결 끊김 통지를 처리한 호출자가 대기 플래그를 내린다. 후속 프레임에서 같은 연결 손실을 다시 처리하지 않게 한다.
void CClientReplication::Acknowledge_ConnectionLoss()
{
	m_hasPendingConnectionLoss = false;
}

// 현재 월드의 복제 표현을 정리하고 이전 연결 상태와 보류된 연결 손실 플래그를 초기화한다.
void CClientReplication::Reset()
{
	Reset_World();
	m_wasConnected = false;
	m_hasPendingConnectionLoss = false;
}

// 직접 호출 · CLevel_CharacterSelect::Update_ServerArena(Level_CharacterSelect.cpp)
// 복제된 월드 엔티티들의 표현을 검사해 요청한 종류·배치 조건에 맞는 대상이 있는지 판정한다.
bool CClientReplication::Has_WorldEntity(const string_view archetypeId) const
{
	// 판단 1. m_WorldEntities의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
	for (const auto& [entityId, presentation] : m_WorldEntities)
	{
		(void)entityId;

		const bool_t hasLivePresentation =
			(LostArk::Shared::WORLD_ENTITY_KIND::NPC == presentation.eKind && !presentation.pActor.expired()) ||
			(LostArk::Shared::WORLD_ENTITY_KIND::MONSTER == presentation.eKind && !presentation.pActor.expired()) ||
			(LostArk::Shared::WORLD_ENTITY_KIND::BOSS == presentation.eKind &&
			 (!presentation.pValtan.expired() || (Is_KoukuSaydonArenaBoss(
													  presentation.strArchetypeId,
													  presentation.strEncounterId,
													  presentation.iOwnerBossNetEntityId) &&
												  !presentation.pActor.expired())));

		if (presentation.strArchetypeId == archetypeId && hasLivePresentation)
		{
			return true;
		}
	}

	return false;
}

// 대표 발탄 표현을 찾는 공통 판정을 사용한다. 소비할 대상을 확정하지 못하면 nullptr를 돌려준다.
shared_ptr<CValtan> CClientReplication::Find_PrimaryValtanPresentation() const
{
	shared_ptr<CValtan> result;
	string status;

	return Resolve_PrimaryValtan("BOSS_VALTAN", LostArk::Shared::INVALID_NET_ENTITY_ID, result, status) ? result
																										: nullptr;
}

// 호출 위치 · CClientReplication::Find_PrimaryValtanPresentation
// 기존 출력 참조를 먼저 비우고 월드 엔티티에서 대표 발탄을 확인한다. 사용할 대상을 확정하지 못한 이유는 상태에 기록한다.
bool_t CClientReplication::Resolve_PrimaryValtan(
	const string_view strArchetypeId,
	const LostArk::Shared::NET_ENTITY_ID iOwnerBossNetEntityId,
	shared_ptr<CValtan>& pOutValtan,
	string& strOutStatus) const
{
	pOutValtan.reset();

	for (const auto& [entityId, presentation] : m_WorldEntities)
	{
		(void)entityId;

		// 판단 1. 이번 순회의 ID 기준은 strArchetypeId이다. presentation.strArchetypeId 값이 다르면 이 항목을 건너뛴다.
		if (LostArk::Shared::WORLD_ENTITY_KIND::BOSS != presentation.eKind ||
			presentation.strArchetypeId != strArchetypeId ||
			presentation.iOwnerBossNetEntityId != iOwnerBossNetEntityId)
		{
			continue;
		}

		const shared_ptr<CValtan> Candidate = presentation.pValtan.lock();

		if (nullptr == Candidate)
		{
			strOutStatus = "The primary replicated Valtan registry entry has no live presentation consumer.";
			return false;
		}

		if (nullptr != pOutValtan)
		{
			pOutValtan.reset();
			strOutStatus = "Multiple primary replicated Valtan presentation consumers were found.";
			return false;
		}

		pOutValtan = Candidate;
	}

	strOutStatus =
		nullptr == pOutValtan
			? "No active primary replicated Valtan; the next admitted spawn will load the saved presentation source."
			: "Resolved the authoritative primary replicated Valtan presentation consumer.";

	return true;
}

// 호출 위치 · CClientReplication::Reload_PrimaryValtanPresentationAuthoring
// 전달한 발탄 객체에 대응하는 월드 엔티티 표현을 찾아 주소를 빌려준다. 객체가 없거나 연결되지 않았으면 nullptr다.
CClientReplication::WORLD_ENTITY_PRESENTATION* CClientReplication::Find_ValtanPresentation(
	const shared_ptr<CValtan>& pValtan)
{
	if (nullptr == pValtan)
	{
		return nullptr;
	}

	// 판단 1. m_WorldEntities의 항목이 조건을 만족하면 &presentation을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (auto& [entityId, presentation] : m_WorldEntities)
	{
		(void)entityId;

		if (presentation.pValtan.lock().get() == pValtan.get())
		{
			return &presentation;
		}
	}

	return nullptr;
}

// 호출 위치 · CClientReplication::Apply_WorldSnapshot
// 발탄 연출의 원본 리비전과 현재 준비 상태를 대조해 표현을 맞춘다. 유령 풀 준비·갱신의 결과도 상태에 남긴다.
bool_t CClientReplication::Ensure_ValtanPresentationRevision(
	WORLD_ENTITY_PRESENTATION& Presentation,
	const shared_ptr<CValtan>& pValtan,
	const LostArk::Shared::GameplayDataRevision& ExpectedRevision,
	const bool_t bIsPrimary,
	string& strOutStatus)
{
	using LostArk::Shared::Format_GameplayDataRevision;

	// 판단 1. pValtan의 멤버 Reload_PatternPresentationAuthoring에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pValtan || !ExpectedRevision.Is_Valid())
	{
		strOutStatus = "Valtan snapshot has no live presentation or exact occurrence revision.";
		return false;
	}

	Presentation.PinnedDefinitionRevision = ExpectedRevision;

	if (!Presentation.bPresentationIsolated && Presentation.AdmittedPresentationRevision == ExpectedRevision)
	{
		strOutStatus.clear();
		return true;
	}

	if (Presentation.bPresentationIsolated && Presentation.RejectedPresentationRevision == ExpectedRevision)
	{
		strOutStatus = "Valtan presentation remains isolated for previously rejected occurrence revision " +
					   Format_GameplayDataRevision(ExpectedRevision) + ".";
		return false;
	}

	VALTAN_PRESENTATION_GENERATION_RECEIPT Receipt;
	string ReceiptStatus;
	string ReloadStatus;
	const bool_t bHasReceipt =
		CNetworkManager::Get().Try_Get_ValtanPresentationGenerationReceipt(ExpectedRevision, Receipt, ReceiptStatus);

	const bool_t bEntryReceiptRecoveryPending =
		!bHasReceipt && CNetworkManager::Get().Get_GameplayRevisionState().hasPendingEntryPresentationBaselineRecovery;

	const bool_t bReloaded =
		bHasReceipt && pValtan->Reload_PatternPresentationAuthoring(ExpectedRevision, Receipt, ReloadStatus);

	if (!bReloaded)
	{
		Presentation.AdmittedPresentationRevision = {};
		Presentation.RejectedPresentationRevision =
			bEntryReceiptRecoveryPending ? LostArk::Shared::GameplayDataRevision{} : ExpectedRevision;
		Presentation.bPresentationIsolated = true;
		CEffectPresentationService::Stop_BossOwner(pValtan);
		strOutStatus = "Valtan occurrence presentation revision " + Format_GameplayDataRevision(ExpectedRevision) +
					   (bEntryReceiptRecoveryPending
							? " is waiting for the saved entry presentation JSON after a canonical transaction: "
							: " was isolated after one exact reload attempt: ") +
					   (bHasReceipt ? ReloadStatus : ReceiptStatus);
		m_strPendingPresentationFailure = strOutStatus;

		if (bIsPrimary && !bEntryReceiptRecoveryPending)
		{
			m_PrimaryValtanJoinedPresentationFreshness.Reject(strOutStatus);
			m_PrimaryValtanCombatObjectSoundFreshness.Reject(strOutStatus);
		}

		return false;
	}

	Presentation.AdmittedPresentationRevision = ExpectedRevision;
	Presentation.RejectedPresentationRevision = {};
	Presentation.bPresentationIsolated = false;
	strOutStatus = ReloadStatus;

	if (bIsPrimary)
	{
		m_PrimaryValtanJoinedPresentationFreshness.Admit(ExpectedRevision, ReloadStatus);
		m_PrimaryValtanCombatObjectSoundFreshness.Admit(ExpectedRevision, ReloadStatus);
		LostArk::Shared::NET_ENTITY_ID primaryEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;

		for (const auto& [entityId, Candidate] : m_WorldEntities)
		{
			if (&Candidate == &Presentation)
			{
				primaryEntityId = entityId;
				break;
			}
		}

		string PoolStatus;

		if (LostArk::Shared::INVALID_NET_ENTITY_ID == primaryEntityId || !Prepare_ValtanGhostPresentationPool(
																			 primaryEntityId,
																			 Presentation.fCollisionRadius,
																			 ExpectedRevision,
																			 Receipt,
																			 pValtan,
																			 PoolStatus))
		{
			if (!m_strPendingPresentationFailure.empty())
			{
				m_strPendingPresentationFailure += " ";
			}

			m_strPendingPresentationFailure += "Ghost presentation pool refresh failed: " + PoolStatus;
		}
	}

	return true;
}

NS_END

// 호출 위치 · CClientReplication::Ensure_ValtanPresentationRevision
bool_t Client::CClientReplication::Prepare_ValtanGhostPresentationPool(
	const LostArk::Shared::NET_ENTITY_ID ownerBossNetEntityId,
	const f32_t collisionRadius,
	const LostArk::Shared::GameplayDataRevision& revision,
	const VALTAN_PRESENTATION_GENERATION_RECEIPT& receipt,
	const shared_ptr<CValtan>& primaryValtan,
	string& strOutStatus)
{
	using LostArk::Shared::INVALID_NET_ENTITY_ID;
	strOutStatus.clear();

	// 판단 1. collisionRadius가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (INVALID_NET_ENTITY_ID == ownerBossNetEntityId || nullptr == primaryValtan || !revision.Is_Valid() ||
		!receipt.Is_Valid() || receipt.ServerGameplayRevision != revision || !std::isfinite(collisionRadius) ||
		collisionRadius <= 0.f)
	{
		strOutStatus = "Valtan ghost presentation pool input is invalid.";
		return false;
	}

	if (VALTAN_GHOST_PRESENTATION_POOL_CAPACITY == m_ValtanGhostPresentationPool.size())
	{
		const bool_t bExactReady = std::all_of(
			m_ValtanGhostPresentationPool.begin(),
			m_ValtanGhostPresentationPool.end(),
			[ownerBossNetEntityId, collisionRadius, &revision, &receipt](
				const VALTAN_GHOST_PRESENTATION_POOL_SLOT& Slot)
			{
				return nullptr != Slot.pValtan && Slot.iOwnerBossNetEntityId == ownerBossNetEntityId &&
					   Slot.fCollisionRadius == collisionRadius && Slot.AdmittedPresentationRevision == revision &&
					   Slot.AdmittedPresentationReceipt == receipt;
			});

		if (bExactReady)
		{
			if (m_DeferredValtanGhostPresentationPoolRefresh.bPending &&
				m_DeferredValtanGhostPresentationPoolRefresh.PresentationReceipt == receipt)
			{
				m_DeferredValtanGhostPresentationPoolRefresh = {};
			}

			strOutStatus = "Valtan ghost presentation pool is already ready.";
			return true;
		}
	}

	if (std::any_of(
			m_ValtanGhostPresentationPool.begin(),
			m_ValtanGhostPresentationPool.end(),
			[](const VALTAN_GHOST_PRESENTATION_POOL_SLOT& Slot)
			{
				return Slot.bCheckedOut;
			}))
	{
		m_DeferredValtanGhostPresentationPoolRefresh.bPending = true;
		m_DeferredValtanGhostPresentationPoolRefresh.iOwnerBossNetEntityId = ownerBossNetEntityId;
		m_DeferredValtanGhostPresentationPoolRefresh.fCollisionRadius = collisionRadius;
		m_DeferredValtanGhostPresentationPoolRefresh.PresentationRevision = revision;
		m_DeferredValtanGhostPresentationPoolRefresh.PresentationReceipt = receipt;
		m_DeferredValtanGhostPresentationPoolRefresh.pPrimaryValtan = primaryValtan;
		strOutStatus =
			"Valtan ghost presentation pool generation refresh is deferred until every checked-out slot returns.";
		return false;
	}

	if (m_RejectedValtanGhostPoolReceipt == receipt)
	{
		if (m_DeferredValtanGhostPresentationPoolRefresh.bPending &&
			m_DeferredValtanGhostPresentationPoolRefresh.PresentationReceipt == receipt)
		{
			m_DeferredValtanGhostPresentationPoolRefresh = {};
		}

		strOutStatus = "Valtan ghost presentation pool remains isolated for its rejected revision.";
		return false;
	}

	Clear_ValtanGhostPresentationPool();

	const BOSS_ACTOR_ENTRY* ghostActor = CActorCatalog::Find_Boss("BOSS_VALTAN_GHOST");

	// 판단 2. ghostActor의 멤버 presentationScale에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == ghostActor || ghostActor->clientPresentationId != "boss.valtan.client.v1" ||
		FAILED(
			CLoading_BossValtan::Ensure_Prototypes(
				m_Desc.pDevice,
				m_Desc.pContext,
				m_Desc.iPrototypeLevelIndex,
				"BOSS_VALTAN_GHOST")))
	{
		m_RejectedValtanGhostPoolReceipt = receipt;
		strOutStatus = "Valtan ghost presentation pool has no admitted ghost prototype.";
		return false;
	}

	vector<VALTAN_GHOST_PRESENTATION_POOL_SLOT> Staged;
	Staged.reserve(VALTAN_GHOST_PRESENTATION_POOL_CAPACITY);

	const auto Rollback = [this, &Staged]()
	{
		for (VALTAN_GHOST_PRESENTATION_POOL_SLOT& Slot : Staged)
		{
			if (nullptr == Slot.pValtan)
			{
				continue;
			}

			CEffectV2Runtime::Set_Ignored(EFFECT_V2_TARGET::From_Valtan(Slot.pValtan), false);
			CGameInstance::Get().Remove_GameObject_from_Layer(
				m_Desc.iLayerLevelIndex,
				m_Desc.strWorldEntityLayerTag,
				Slot.pValtan);
		}

		Staged.clear();
	};

	for (size_t iSlot = 0u; iSlot < VALTAN_GHOST_PRESENTATION_POOL_CAPACITY; ++iSlot)
	{
		CValtan::VALTAN_DESC desc{};
		desc.iPrototypeLevelIndex = m_Desc.iPrototypeLevelIndex;
		desc.vPosition = {};
		desc.fScale = ghostActor->presentationScale;
		desc.isServerAuthoritative = true;
		desc.bStartReplicationDormant = true;
		desc.strArchetypeId = "BOSS_VALTAN_GHOST";
		desc.iOwnerBossNetEntityId = ownerBossNetEntityId;
		desc.fCollisionRadius = collisionRadius;
		shared_ptr<CGameObject> gameObject;

		if (FAILED(
				CGameInstance::Get().Add_GameObject_to_Layer(
					m_Desc.iPrototypeLevelIndex,
					TEXT("Prototype_GameObject_Valtan"),
					m_Desc.iLayerLevelIndex,
					m_Desc.strWorldEntityLayerTag,
					&desc,
					&gameObject)))
		{
			Rollback();
			m_RejectedValtanGhostPoolReceipt = receipt;
			strOutStatus = "Valtan ghost presentation pool could not clone a dormant slot.";
			return false;
		}

		const shared_ptr<CValtan> valtan = std::dynamic_pointer_cast<CValtan>(gameObject);

		if (nullptr != valtan)
		{
			// 복제를 레이어에 등록하고 풀에서 처음 꺼내기 전까지는 V2 이펙트가 이 대기 객체를 대상으로 찾을 수 없게 한다.
			CEffectV2Runtime::Set_Ignored(EFFECT_V2_TARGET::From_Valtan(valtan), true);
		}

		string CopyStatus;

		if (nullptr == valtan ||
			!valtan->Copy_AdmittedPatternPresentationFrom(*primaryValtan, revision, receipt, CopyStatus))
		{
			if (nullptr != valtan)
			{
				CEffectV2Runtime::Set_Ignored(EFFECT_V2_TARGET::From_Valtan(valtan), false);
			}

			if (nullptr != gameObject)
			{
				CGameInstance::Get().Remove_GameObject_from_Layer(
					m_Desc.iLayerLevelIndex,
					m_Desc.strWorldEntityLayerTag,
					gameObject);
			}

			Rollback();
			m_RejectedValtanGhostPoolReceipt = receipt;
			strOutStatus =
				CopyStatus.empty() ? "Valtan ghost presentation pool could not admit a dormant slot." : CopyStatus;
			return false;
		}
#ifdef _DEBUG
		valtan->Set_CombatDebugVisibility(
			m_CombatDebugVisibility.bBossBodyCollider,
			m_CombatDebugVisibility.bBossPatternHitPulse,
			m_CombatDebugVisibility.bBossStageGeometry,
			m_CombatDebugVisibility.bCounterProxy);
#endif
		VALTAN_GHOST_PRESENTATION_POOL_SLOT Slot;
		Slot.iOwnerBossNetEntityId = ownerBossNetEntityId;
		Slot.fCollisionRadius = collisionRadius;
		Slot.AdmittedPresentationRevision = revision;
		Slot.AdmittedPresentationReceipt = receipt;
		Slot.pValtan = valtan;
		Staged.push_back(std::move(Slot));
	}

	m_ValtanGhostPresentationPool = std::move(Staged);
	m_RejectedValtanGhostPoolReceipt = {};
	strOutStatus = "Prepared four dormant Valtan ghost presentation slots.";

	return true;
}

NS_BEGIN(Client)

// 호출 위치 · CClientReplication::Apply_WorldEntitySpawn
// 준비한 발탄 유령 표현 풀에서 빌릴 수 있는 슬롯을 찾아 객체를 반환한다. 사용할 슬롯이 없으면 nullptr다.
shared_ptr<CValtan> CClientReplication::Checkout_ValtanGhostPresentation(
	const LostArk::Shared::NET_ENTITY_ID ownerBossNetEntityId,
	const f32_t collisionRadius,
	const LostArk::Shared::GameplayDataRevision& revision,
	const VALTAN_PRESENTATION_GENERATION_RECEIPT& receipt,
	const float3_t& position,
	const f32_t yawDegrees,
	const bool_t bHoldBodyHiddenUntilPatternSnapshot)
{
	for (VALTAN_GHOST_PRESENTATION_POOL_SLOT& Slot : m_ValtanGhostPresentationPool)
	{
		// 판단 1. 이번 순회가 찾는 엔티티 ID는 ownerBossNetEntityId다. Slot.iOwnerBossNetEntityId가 다른 항목에는 같은 처리를 적용하지
		// 않는다.
		if (Slot.bCheckedOut || nullptr == Slot.pValtan || Slot.iOwnerBossNetEntityId != ownerBossNetEntityId ||
			Slot.fCollisionRadius != collisionRadius || Slot.AdmittedPresentationRevision != revision ||
			Slot.AdmittedPresentationReceipt != receipt || !Slot.pValtan->Is_ReplicationDormant())
		{
			continue;
		}

		if (!Slot.pValtan->Activate_ReplicatedPoolOccurrence(position, yawDegrees, bHoldBodyHiddenUntilPatternSnapshot))
		{
			return nullptr;
		}

		Slot.bCheckedOut = true;
		return Slot.pValtan;
	}

	return nullptr;
}

// 대여한 발탄 유령을 대응하는 슬롯으로 돌려보낸다. 반환 후 풀이 요구하는 표현 리비전 갱신 결과도 확인한다.
bool_t CClientReplication::Checkin_ValtanGhostPresentation(const shared_ptr<CValtan>& valtan)
{
	// 판단 1. valtan의 멤버 Return_ToReplicatedPool에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == valtan)
	{
		return false;
	}

	bool_t bReturned = false;

	for (VALTAN_GHOST_PRESENTATION_POOL_SLOT& Slot : m_ValtanGhostPresentationPool)
	{
		if (Slot.pValtan.get() != valtan.get())
		{
			continue;
		}

		if (!Slot.bCheckedOut || !valtan->Return_ToReplicatedPool())
		{
			return false;
		}

		Slot.bCheckedOut = false;
		bReturned = true;
		break;
	}

	if (!bReturned)
	{
		return false;
	}

	const bool_t bAllSlotsReturned = std::none_of(
		m_ValtanGhostPresentationPool.begin(),
		m_ValtanGhostPresentationPool.end(),
		[](const VALTAN_GHOST_PRESENTATION_POOL_SLOT& Slot)
		{
			return Slot.bCheckedOut;
		});

	if (bAllSlotsReturned && m_DeferredValtanGhostPresentationPoolRefresh.bPending)
	{
		string RefreshStatus;

		if (!Retry_DeferredValtanGhostPresentationPoolRefresh(RefreshStatus))
		{
			if (!m_strPendingPresentationFailure.empty())
			{
				m_strPendingPresentationFailure += " ";
			}

			m_strPendingPresentationFailure +=
				"Deferred Valtan ghost presentation pool refresh failed: " + RefreshStatus;
		}
	}

	return true;
}

bool_t CClientReplication::Retry_DeferredValtanGhostPresentationPoolRefresh(string& strOutStatus)
{
	strOutStatus.clear();

	if (!m_DeferredValtanGhostPresentationPoolRefresh.bPending)
	{
		return true;
	}

	// 준비 함수가 풀을 교체하며 보류 요청도 정리한다. 이번에 적용할 요청은 그 전에 값으로 보관한다.
	const DEFERRED_VALTAN_GHOST_PRESENTATION_POOL_REFRESH Pending = m_DeferredValtanGhostPresentationPoolRefresh;
	const shared_ptr<CValtan> PrimaryValtan = Pending.pPrimaryValtan.lock();

	// 판단 1. Client::CClientReplication::Checkin_ValtanGhostPresentation에서 이 반환값을 받으면 m_strPendingPresentationFailure 값을 갱신한다.
	if (nullptr == PrimaryValtan)
	{
		m_DeferredValtanGhostPresentationPoolRefresh = {};
		strOutStatus = "Deferred Valtan ghost presentation donor no longer exists.";
		return false;
	}

	return Prepare_ValtanGhostPresentationPool(
		Pending.iOwnerBossNetEntityId,
		Pending.fCollisionRadius,
		Pending.PresentationRevision,
		Pending.PresentationReceipt,
		PrimaryValtan,
		strOutStatus);
}

// 발탄 유령 풀의 각 슬롯과 거절한 준비 기록을 비워 이전 장면의 표현이 남지 않게 한다.
void CClientReplication::Clear_ValtanGhostPresentationPool()
{
	for (VALTAN_GHOST_PRESENTATION_POOL_SLOT& Slot : m_ValtanGhostPresentationPool)
	{
		// 판단 1. Slot.pValtan의 멤버 Return_ToReplicatedPool에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == Slot.pValtan)
		{
			continue;
		}

		if (Slot.bCheckedOut)
		{
			(void)Slot.pValtan->Return_ToReplicatedPool();
		}

		CEffectPresentationService::Stop_BossOwner(Slot.pValtan);
		CEffectV2Runtime::Set_Ignored(EFFECT_V2_TARGET::From_Valtan(Slot.pValtan), false);
		CGameInstance::Get().Remove_GameObject_from_Layer(
			m_Desc.iLayerLevelIndex,
			m_Desc.strWorldEntityLayerTag,
			Slot.pValtan);
	}

	m_ValtanGhostPresentationPool.clear();
	m_DeferredValtanGhostPresentationPoolRefresh = {};
	m_RejectedValtanGhostPoolReceipt = {};
}

bool_t CClientReplication::Reload_PrimaryValtanPresentationAuthoring(
	const LostArk::Shared::GameplayDataRevision& ExpectedRevision, string& strOutStatus)
{
	static constexpr string_view PRIMARY_ARCHETYPE_ID = "BOSS_VALTAN";
	static constexpr LostArk::Shared::NET_ENTITY_ID PRIMARY_OWNER_ID = LostArk::Shared::INVALID_NET_ENTITY_ID;

	if (!Can_ReloadValtanPresentationWithoutResettingLiveSound(strOutStatus))
	{
		return false;
	}

	if (!ExpectedRevision.Is_Valid())
	{
		strOutStatus = "Authoritative primary Valtan presentation reload requires one exact Server-active revision.";
		m_PrimaryValtanJoinedPresentationFreshness.Reject(strOutStatus);
		m_PrimaryValtanCombatObjectSoundFreshness.Reject(strOutStatus);
		return false;
	}

	Client::VALTAN_PRESENTATION_GENERATION_RECEIPT PresentationReceipt;
	string ReceiptStatus;

	if (!CNetworkManager::Get()
			 .Try_Get_ValtanPresentationGenerationReceipt(ExpectedRevision, PresentationReceipt, ReceiptStatus))
	{
		strOutStatus = "Authoritative primary Valtan has no exact presentation generation receipt: " + ReceiptStatus;
		m_PrimaryValtanJoinedPresentationFreshness.Reject(strOutStatus);
		m_PrimaryValtanCombatObjectSoundFreshness.Reject(strOutStatus);
		m_strPendingPresentationFailure = strOutStatus;
		return false;
	}

	shared_ptr<CValtan> PrimaryValtan;
	string ResolveStatus;

	if (!Resolve_PrimaryValtan(PRIMARY_ARCHETYPE_ID, PRIMARY_OWNER_ID, PrimaryValtan, ResolveStatus))
	{
		m_PrimaryValtanJoinedPresentationFreshness.Reject(ResolveStatus);
		m_strPendingPresentationFailure = ResolveStatus;
		strOutStatus = ResolveStatus;
		return false;
	}

	// 판단 1. PrimaryValtan의 멤버 Reload_PatternPresentationAuthoring에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == PrimaryValtan)
	{
		string FreshnessStatus;

		if (!m_PrimaryValtanJoinedPresentationFreshness.Can_Play(ExpectedRevision, FreshnessStatus))
		{
			strOutStatus = ResolveStatus + " " + FreshnessStatus +
						   " The next primary spawn must admit a successful joined reload.";
			return false;
		}

		strOutStatus = ResolveStatus;
		return true;
	}

	WORLD_ENTITY_PRESENTATION* const Presentation = Find_ValtanPresentation(PrimaryValtan);

	// 판단 2. Presentation의 멤버 AdmittedPresentationRevision에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == Presentation || Presentation->PinnedDefinitionRevision != ExpectedRevision)
	{
		strOutStatus = "Authoritative primary Valtan reload revision does not match its Server-pinned occurrence.";
		m_PrimaryValtanJoinedPresentationFreshness.Reject(strOutStatus);
		m_PrimaryValtanCombatObjectSoundFreshness.Reject(strOutStatus);
		m_strPendingPresentationFailure = strOutStatus;
		return false;
	}

	string ReloadStatus;

	if (!PrimaryValtan->Reload_PatternPresentationAuthoring(ExpectedRevision, PresentationReceipt, ReloadStatus))
	{
		strOutStatus = "Authoritative primary Valtan joined presentation reload rejected: " + ReloadStatus;
		Presentation->AdmittedPresentationRevision = {};
		Presentation->RejectedPresentationRevision = ExpectedRevision;
		Presentation->bPresentationIsolated = true;
		CEffectPresentationService::Stop_BossOwner(PrimaryValtan);
		m_PrimaryValtanJoinedPresentationFreshness.Reject(strOutStatus);
		m_PrimaryValtanCombatObjectSoundFreshness.Reject(strOutStatus);
		m_strPendingPresentationFailure = strOutStatus;
		return false;
	}

	Presentation->AdmittedPresentationRevision = ExpectedRevision;
	Presentation->RejectedPresentationRevision = {};
	Presentation->bPresentationIsolated = false;
	m_PrimaryValtanJoinedPresentationFreshness.Admit(ExpectedRevision, ReloadStatus);
	// 애니메이션·이펙트·패턴음·전투 객체음·흔들림을 같은 게시 세대로 준비해 함께 교체한다.
	m_PrimaryValtanCombatObjectSoundFreshness.Admit(ExpectedRevision, ReloadStatus);
	LostArk::Shared::NET_ENTITY_ID primaryEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;

	for (const auto& [entityId, Candidate] : m_WorldEntities)
	{
		if (&Candidate == Presentation)
		{
			primaryEntityId = entityId;
			break;
		}
	}

	string PoolStatus;

	if (LostArk::Shared::INVALID_NET_ENTITY_ID == primaryEntityId || !Prepare_ValtanGhostPresentationPool(
																		 primaryEntityId,
																		 Presentation->fCollisionRadius,
																		 ExpectedRevision,
																		 PresentationReceipt,
																		 PrimaryValtan,
																		 PoolStatus))
	{
		if (!m_strPendingPresentationFailure.empty())
		{
			m_strPendingPresentationFailure += " ";
		}

		m_strPendingPresentationFailure += "Ghost presentation pool refresh failed: " + PoolStatus;
	}

	strOutStatus = "Authoritative primary Valtan joined presentation reloaded. " + ReloadStatus;

	return true;
}

bool_t CClientReplication::Reload_PrimaryValtanCombatObjectSoundCues(
	const LostArk::Shared::GameplayDataRevision& ExpectedRevision, string& strOutStatus)
{
	static constexpr string_view PRIMARY_ARCHETYPE_ID = "BOSS_VALTAN";
	static constexpr LostArk::Shared::NET_ENTITY_ID PRIMARY_OWNER_ID = LostArk::Shared::INVALID_NET_ENTITY_ID;

	if (!Can_ReloadValtanPresentationWithoutResettingLiveSound(strOutStatus))
	{
		return false;
	}

	if (!ExpectedRevision.Is_Valid())
	{
		strOutStatus =
			"Authoritative primary Valtan combat-object Sound reload requires one exact Server-active revision.";
		m_PrimaryValtanJoinedPresentationFreshness.Reject(strOutStatus);
		m_PrimaryValtanCombatObjectSoundFreshness.Reject(strOutStatus);
		return false;
	}

	Client::VALTAN_PRESENTATION_GENERATION_RECEIPT PresentationReceipt;
	string ReceiptStatus;

	if (!CNetworkManager::Get()
			 .Try_Get_ValtanPresentationGenerationReceipt(ExpectedRevision, PresentationReceipt, ReceiptStatus))
	{
		strOutStatus = "Authoritative primary Valtan has no exact presentation generation receipt: " + ReceiptStatus;
		m_PrimaryValtanJoinedPresentationFreshness.Reject(strOutStatus);
		m_PrimaryValtanCombatObjectSoundFreshness.Reject(strOutStatus);
		m_strPendingPresentationFailure = strOutStatus;
		return false;
	}

	shared_ptr<CValtan> PrimaryValtan;
	string ResolveStatus;

	if (!Resolve_PrimaryValtan(PRIMARY_ARCHETYPE_ID, PRIMARY_OWNER_ID, PrimaryValtan, ResolveStatus))
	{
		m_PrimaryValtanCombatObjectSoundFreshness.Reject(ResolveStatus);
		m_strPendingPresentationFailure = ResolveStatus;
		strOutStatus = ResolveStatus;
		return false;
	}

	// 판단 1. PrimaryValtan의 멤버 Reload_PatternPresentationAuthoring에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == PrimaryValtan)
	{
		string FreshnessStatus;

		if (!m_PrimaryValtanCombatObjectSoundFreshness.Can_Play(ExpectedRevision, FreshnessStatus))
		{
			strOutStatus = ResolveStatus + " " + FreshnessStatus +
						   " The next primary spawn must admit a successful combat-object Sound reload.";
			return false;
		}

		strOutStatus = ResolveStatus;
		return true;
	}

	WORLD_ENTITY_PRESENTATION* const Presentation = Find_ValtanPresentation(PrimaryValtan);

	// 판단 2. Presentation의 멤버 AdmittedPresentationRevision에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == Presentation || Presentation->PinnedDefinitionRevision != ExpectedRevision)
	{
		strOutStatus =
			"Authoritative primary Valtan combat-object Sound reload revision does not match its Server-pinned occurrence.";
		m_PrimaryValtanJoinedPresentationFreshness.Reject(strOutStatus);
		m_PrimaryValtanCombatObjectSoundFreshness.Reject(strOutStatus);
		m_strPendingPresentationFailure = strOutStatus;
		return false;
	}

	string ReloadStatus;

	if (!PrimaryValtan->Reload_PatternPresentationAuthoring(ExpectedRevision, PresentationReceipt, ReloadStatus))
	{
		strOutStatus = "Authoritative primary Valtan combat-object Sound reload rejected: " + ReloadStatus;
		Presentation->AdmittedPresentationRevision = {};
		Presentation->RejectedPresentationRevision = ExpectedRevision;
		Presentation->bPresentationIsolated = true;
		CEffectPresentationService::Stop_BossOwner(PrimaryValtan);
		m_PrimaryValtanCombatObjectSoundFreshness.Reject(strOutStatus);
		m_PrimaryValtanJoinedPresentationFreshness.Reject(strOutStatus);
		m_strPendingPresentationFailure = strOutStatus;
		return false;
	}

	Presentation->AdmittedPresentationRevision = ExpectedRevision;
	Presentation->RejectedPresentationRevision = {};
	Presentation->bPresentationIsolated = false;
	// CValtan의 기존 진입점도 모델 재생 바인딩을 같은 세대로 함께 교체하는 경로를 사용한다.
	m_PrimaryValtanJoinedPresentationFreshness.Admit(ExpectedRevision, ReloadStatus);
	m_PrimaryValtanCombatObjectSoundFreshness.Admit(ExpectedRevision, ReloadStatus);
	LostArk::Shared::NET_ENTITY_ID primaryEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;

	for (const auto& [entityId, Candidate] : m_WorldEntities)
	{
		if (&Candidate == Presentation)
		{
			primaryEntityId = entityId;
			break;
		}
	}

	string PoolStatus;

	if (LostArk::Shared::INVALID_NET_ENTITY_ID == primaryEntityId || !Prepare_ValtanGhostPresentationPool(
																		 primaryEntityId,
																		 Presentation->fCollisionRadius,
																		 ExpectedRevision,
																		 PresentationReceipt,
																		 PrimaryValtan,
																		 PoolStatus))
	{
		if (!m_strPendingPresentationFailure.empty())
		{
			m_strPendingPresentationFailure += " ";
		}

		m_strPendingPresentationFailure += "Ghost presentation pool refresh failed: " + PoolStatus;
	}

	strOutStatus = "Authoritative primary Valtan combat-object Sound reloaded. " + ReloadStatus;

	return true;
}

// 대표 발탄의 결합 연출이 현재 판정에 맞게 준비돼야 재생을 허용한다.
bool_t CClientReplication::Can_Play_PrimaryValtanPresentation(
	const LostArk::Shared::GameplayDataRevision& ExpectedRevision, string& strOutStatus) const
{
	// 판단 1. 재생할 수 없는 이유는 상태로 넘긴다.
	if (!m_PrimaryValtanJoinedPresentationFreshness.Can_Play(ExpectedRevision, strOutStatus))
	{
		return false;
	}

	if (!m_PrimaryValtanCombatObjectSoundFreshness.Can_Play(ExpectedRevision, strOutStatus))
	{
		return false;
	}

	strOutStatus.clear();

	return true;
}

// 대표 발탄에 연결된 패턴 음향의 원본 확인 기록을 찾아 반환한다. 정확한 기록을 확보하지 못하면 실패 이유를 남긴다.
bool_t CClientReplication::Get_PrimaryValtanPatternSoundSourceReceipt(
	VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& OutReceipt, string& strOutStatus) const
{
	static constexpr string_view PRIMARY_ARCHETYPE_ID = "BOSS_VALTAN";
	static constexpr LostArk::Shared::NET_ENTITY_ID PRIMARY_OWNER_ID = LostArk::Shared::INVALID_NET_ENTITY_ID;
	shared_ptr<CValtan> PrimaryValtan;

	// 판단 1. PrimaryValtan의 멤버 Get_PatternSoundSourceReceipt에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Resolve_PrimaryValtan(PRIMARY_ARCHETYPE_ID, PRIMARY_OWNER_ID, PrimaryValtan, strOutStatus) ||
		nullptr == PrimaryValtan)
	{
		if (strOutStatus.empty())
		{
			strOutStatus = "Pattern playback requires one active primary replicated Valtan presentation consumer.";
		}

		return false;
	}

	const VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& Receipt = PrimaryValtan->Get_PatternSoundSourceReceipt();

	if (!Receipt.Is_Valid())
	{
		strOutStatus = "The primary replicated Valtan has no exact admitted Pattern Sound source receipt.";
		return false;
	}

	OutReceipt = Receipt;
	strOutStatus = "Resolved the primary replicated Valtan's exact Pattern Sound source receipt.";

	return true;
}

bool CClientReplication::Try_Consume_PresentationFailure(string& outStatus)
{
	if (m_strPendingPresentationFailure.empty())
	{
		return false;
	}

	outStatus = std::move(m_strPendingPresentationFailure);
	m_strPendingPresentationFailure.clear();

	return true;
}

// 서버에서 도착한 월드 파괴 이벤트를 FIFO 순서로 한 건 꺼낸다. 먼저 넣은 이벤트부터 화면에 반영한다.
bool CClientReplication::Try_Consume_WorldDestructionLiveEvent(
	LostArk::Shared::WORLD_DESTRUCTION_EVENT_WIRE& outEvent)
{
	// 판단 1. m_WorldDestructionLiveEvents에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_WorldDestructionLiveEvents.empty())
	{
		return false;
	}

	outEvent = std::move(m_WorldDestructionLiveEvents.front());
	m_WorldDestructionLiveEvents.pop_front();

	return true;
}

// 복제한 월드 엔티티에서 아레나 보스에 해당하는 쿠크 객체를 찾는다. 살아 있는 대응 객체가 없으면 nullptr다.
// 직접 호출 위치 · CLevel_KoukuSaydonArena::Debug_FindArenaBoss(Level_KoukuSaydonArena.h).
shared_ptr<CKoukuSaydon> CClientReplication::Find_ArenaBoss(const string_view archetypeId) const
{
	// 판단 1. m_WorldEntities의 항목이 조건을 만족하면 boss을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const auto& [netEntityId, presentation] : m_WorldEntities)
	{
		(void)netEntityId;

		// 판단 1-1. 이번 순회의 ID 기준은 archetypeId이다. presentation.strArchetypeId 값이 다르면 이 항목을 건너뛴다.
		if (LostArk::Shared::WORLD_ENTITY_KIND::BOSS != presentation.eKind ||
			presentation.strArchetypeId != archetypeId ||
			LostArk::Shared::INVALID_NET_ENTITY_ID != presentation.iOwnerBossNetEntityId)
		{
			continue;
		}

		if (const auto boss = std::dynamic_pointer_cast<CKoukuSaydon>(presentation.pActor.lock()))
		{
			return boss;
		}
	}

	return nullptr;
}

shared_ptr<CCharacter> CClientReplication::Get_LocalCharacter() const
{
	return m_Registry.Resolve(m_LocalCharacterHandle);
}

// 관전 엔티티 ID를 무효화하고 보관한 관전 객체·직전 생존 상태를 비워 로컬 카메라로 전환할 수 있게 한다.
void CClientReplication::Reset_SpectateTarget()
{
	m_iSpectateEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	m_pSpectateDeathTarget.reset();
	m_bSpectateTargetWasAlive = false;
}

bool_t CClientReplication::Cycle_SpectateTarget()
{
	const auto local = m_PlayerHealth.Find(CNetworkManager::Get().Get_LocalEntityId());

	// 판단 1. 관전 대상 순환은 로컬 플레이어의 사망이 스냅샷으로 확인된 뒤에만 연다. 아직 HP를 받지 못한 상태를 사망으로 간주하지 않는다.
	if (!local.hasSnapshot || local.iCurrentHp != 0u)
	{
		return false;
	}

	vector<REPLICATED_PLAYER_VIEW> players;

	Collect_PlayerViews(players);

	// 파티원은 화면에 나온 순서로 순회한다. 파티 밖의 시험 참가자는 안정적인 entity 순서로 뒤에 둔다.
	const auto order = [this](const auto id)
	{
		const auto it = std::find_if(
			m_PartyRoster.Members.begin(),
			m_PartyRoster.Members.end(),
			[id](const auto& member)
			{
				return member.iNetEntityId == id;
			});

		return static_cast<size_t>(std::distance(m_PartyRoster.Members.begin(), it));
	};

	std::stable_sort(
		players.begin(),
		players.end(),
		[&](const auto& a, const auto& b)
		{
			return order(a.iNetEntityId) < order(b.iNetEntityId);
		});

	const auto current = std::find_if(
		players.begin(),
		players.end(),
		[this](const auto& p)
		{
			return p.iNetEntityId == m_iSpectateEntityId;
		});
	const size_t start = current == players.end()
							 ? 0u
							 : (static_cast<size_t>(std::distance(players.begin(), current)) + 1u) % players.size();

	for (size_t offset = 0u; offset < players.size(); ++offset)
	{
		const auto& player = players[(start + offset) % players.size()];
		const auto health = m_PlayerHealth.Find(player.iNetEntityId);
		const auto character = player.pCharacter.lock();

		if (player.isLocal || player.eControlKind != PLAYER_CONTROL_KIND::HUMAN || !health.hasSnapshot ||
			health.iCurrentHp == 0u || !character || !character->Get_Transform())
		{
			continue;
		}

		m_iSpectateEntityId = player.iNetEntityId;
		m_pSpectateDeathTarget.reset();
		m_bSpectateTargetWasAlive = false;
		return true;
	}

	return false;
}

// 일반 플레이에서는 로컬 캐릭터를 반환한다.
shared_ptr<CCharacter> CClientReplication::Get_CameraCharacter() const
{
	// 판단 1. 관전 중이면 등록된 관전 대상 ID를 현재 객체 핸들로 다시 해석한다.
	if (!Is_Spectating())
	{
		return Get_LocalCharacter();
	}

	OBJECT_HANDLE handle;

	return m_Registry.Find_Handle(m_iSpectateEntityId, handle) ? m_Registry.Resolve(handle) : nullptr;
}

bool_t CClientReplication::Is_SpectateTargetDead() const
{
	// 판단 1. 관전 대상의 복제 체력과 카메라 캐릭터 유효 여부로 사망 상태를 판정한다.
	const auto local = m_PlayerHealth.Find(CNetworkManager::Get().Get_LocalEntityId());

	if (!Is_Spectating() || (local.hasSnapshot && local.iCurrentHp > 0u))
	{
		return false;
	}

	const auto health = m_PlayerHealth.Find(m_iSpectateEntityId);

	return !health.hasSnapshot || health.iCurrentHp == 0u || !Get_CameraCharacter();
}

// 현재 카메라 캐릭터에서 추적할 Transform을 얻는다.
shared_ptr<CTransform> CClientReplication::Get_CameraTarget() const
{
	// 판단 1. 현재 대상에 연결할 변환이 없으면 nullptr다.
	const auto character = Get_CameraCharacter();

	if (Is_Spectating())
	{
		const auto health = m_PlayerHealth.Find(m_iSpectateEntityId);

		if (!health.hasSnapshot || health.iCurrentHp == 0u || !character)
		{
			return m_pSpectateDeathTarget;
		}
	}

	return character ? character->Get_Transform() : nullptr;
}

// 로컬 및 관전 대상의 복제 생존 상태를 확인해 관전 대상 전환을 처리하고 이번 프레임에 추적할 Transform을 반환한다.
shared_ptr<CTransform> CClientReplication::Resolve_CameraTarget()
{
	const auto local = m_PlayerHealth.Find(CNetworkManager::Get().Get_LocalEntityId());

	// 판단 1. 부활한 로컬 플레이어는 다시 자기 캐릭터를 따라야 한다. 관전 중 받은 생존 스냅샷을 대상 복귀의 기준으로 쓴다.
	if (Is_Spectating() && local.hasSnapshot && local.iCurrentHp > 0u)
	{
		Reset_SpectateTarget();
	}

	const auto character = Get_CameraCharacter();

	if (Is_Spectating() && character && character->Get_Transform())
	{
		const auto health = m_PlayerHealth.Find(m_iSpectateEntityId);
		const bool_t alive = health.hasSnapshot && health.iCurrentHp > 0u;

		if (!m_pSpectateDeathTarget)
		{
			m_pSpectateDeathTarget = CTransform::Create(m_Desc.pDevice, m_Desc.pContext);

			if (m_pSpectateDeathTarget)
			{
				m_pSpectateDeathTarget->Initialize(nullptr);
			}
		}

		if (m_pSpectateDeathTarget && (alive || m_bSpectateTargetWasAlive))
		{
			const auto source = character->Get_Transform();

			for (const auto state : {STATE::RIGHT, STATE::UP, STATE::LOOK, STATE::POSITION})
			{
				m_pSpectateDeathTarget->Set_State(state, source->Get_State(state));
			}
		}

		m_bSpectateTargetWasAlive = alive;
	}

	return Get_CameraTarget();
}

// 호출 위치 · CClientReplication::Get_KoukuWorldUISubjectId
// 일반·관전 상태에서 카메라가 향하는 엔티티 ID를 골라 같은 플레이어의 복제 스냅샷을 찾는다.
const LostArk::Shared::PLAYER_SNAPSHOT* CClientReplication::Get_CameraPlayerSnapshot() const
{
	const auto id = Is_Spectating() ? m_iSpectateEntityId : CNetworkManager::Get().Get_LocalEntityId();

	const auto found = std::find_if(
		m_CameraPlayerSnapshots.begin(),
		m_CameraPlayerSnapshots.end(),
		[id](const auto& player)
		{
			return player.iNetEntityId == id;
		});

	return found != m_CameraPlayerSnapshots.end() ? &*found : nullptr;
}

LostArk::Shared::NET_ENTITY_ID CClientReplication::Get_KoukuWorldUISubjectId() const
{
	if (m_Desc.iLayerLevelIndex != ETOUI(LEVEL::KOUKUSAYDON_ARENA))
	{
		return LostArk::Shared::INVALID_NET_ENTITY_ID;
	}

	const auto* subject = Get_CameraPlayerSnapshot();

	return subject && subject->iMarioStage >= 1u && subject->iMarioStage <= 4u ? subject->iNetEntityId
																			   : LostArk::Shared::INVALID_NET_ENTITY_ID;
}

// 직접 호출 · CLevel_KoukuSaydonArena::Should_ShowMadnessGauge(Level_KoukuSaydonArena.cpp)
// 쿠크 월드 UI의 표시 주체가 정해졌으면 그 엔티티에만 표시한다. 주체가 무효 ID이면 제한하지 않는다.
bool_t CClientReplication::Should_ShowKoukuPlayerWorldUI(const LostArk::Shared::NET_ENTITY_ID entityId) const
{
	const auto subject = Get_KoukuWorldUISubjectId();

	return subject == LostArk::Shared::INVALID_NET_ENTITY_ID || entityId == subject;
}

// 직접 호출 위치 · CLevel_KoukuSaydonArena::Should_ShowDamageWorldUI(Level_KoukuSaydonArena.h).
bool_t CClientReplication::Should_ShowKoukuDamageWorldUI(
	const LostArk::Shared::NET_ENTITY_ID targetId, const LostArk::Shared::PLAYER_ID sourcePlayerId) const
{
	const auto subject = Get_KoukuWorldUISubjectId();

	if (subject == INVALID_NET_ENTITY_ID || targetId == subject)
	{
		return true;
	}

	// 다른 플레이어가 받은 피해·회복은 여기서 제외한다. 앞 분기는 관전 대상이 직접 받은 사건을 포함한다.
	const auto players = m_Registry.Get_LivePlayers();

	if (std::any_of(
			players.begin(),
			players.end(),
			[targetId](const auto& player)
			{
				return player.Record.iNetEntityId == targetId;
			}))
	{
		return false;
	}

	// 적에게 준 피해는 사건의 공격자 PlayerId가 현재 관전 대상과 일치할 때 표시한다.
	return sourcePlayerId != INVALID_PLAYER_ID && std::any_of(
													  players.begin(),
													  players.end(),
													  [subject, sourcePlayerId](const auto& player)
													  {
														  return player.Record.iNetEntityId == subject &&
																 player.Record.iPlayerId == sourcePlayerId;
													  });
}

// NPC 종류와 placementId가 일치하는 월드 엔티티의 약한 객체 참조를 잠가 반환한다. 해당 배치가 없으면 nullptr다.
// 직접 호출 위치 · CLevel_Development::Initialize(Level_Development.cpp), CLevel_Development::Find_MapAuthoringNpc(Level_Development.h).
shared_ptr<CActorObject> CClientReplication::Find_NpcPlacement(const string_view placementId) const
{
	// 판단 1. m_WorldEntities의 항목이 조건을 만족하면 presentation.pActor.lock()을 돌려준다. 끝까지 일치하지 않을 때의 결과는
	// nullptr이다.
	for (const auto& [id, presentation] : m_WorldEntities)
	{
		if (presentation.eKind == LostArk::Shared::WORLD_ENTITY_KIND::NPC && presentation.strPlacementId == placementId)
		{
			return presentation.pActor.lock();
		}
	}

	return nullptr;
}

bool_t CClientReplication::Try_Get_DeferredLocalCharacterClassReplacement(
	DEFERRED_LOCAL_CHARACTER_CLASS_REPLACEMENT_VIEW& OutView) const
{
	// 판단 1. 보류된 로컬 직업 교체가 있으면 해당 스냅샷 정보와 서버 틱을 조회용 출력에 담는다. 출력을 먼저 비워 오래된 정보를 재사용하지 않게 한다.
	OutView = {};

	if (!m_DeferredLocalCharacterClassReplacement.isPending)
	{
		return false;
	}

	OutView.iGeneration = m_DeferredLocalCharacterClassReplacement.iGeneration;
	OutView.iNetEntityId = m_DeferredLocalCharacterClassReplacement.Snapshot.iNetEntityId;
	OutView.eCharacterClass = m_DeferredLocalCharacterClassReplacement.Snapshot.eCharacterClass;
	OutView.iServerTick = m_DeferredLocalCharacterClassReplacement.iServerTick;

	return true;
}

// 보류 중인 로컬 직업 교체가 현재 월드·플레이어 조건에 맞는지 확인하고 준비된 캐릭터 표현을 교체한다. 호출자는 결과 코드로 완료 여부를 구분한다.
DEFERRED_LOCAL_CHARACTER_CLASS_REPLACEMENT_RESULT CClientReplication::
	Commit_DeferredLocalCharacterClassReplacement()
{
	if (!m_DeferredLocalCharacterClassReplacement.isPending)
	{
		return DEFERRED_LOCAL_CHARACTER_CLASS_REPLACEMENT_RESULT::NO_PENDING;
	}

	const DEFERRED_LOCAL_CHARACTER_CLASS_REPLACEMENT Pending = m_DeferredLocalCharacterClassReplacement;
	const NET_ENTITY_ID iLocalEntityId = CNetworkManager::Get().Get_LocalEntityId();

	const NET_PLAYER_RECORD* pCurrentRecord = m_Registry.Find_Record(Pending.Snapshot.iNetEntityId);

	if (INVALID_NET_ENTITY_ID == iLocalEntityId || Pending.Snapshot.iNetEntityId != iLocalEntityId ||
		nullptr == pCurrentRecord)
	{
		Clear_DeferredLocalCharacterClassReplacement();
		m_strPendingPresentationFailure = "Deferred local class replacement lost its stable player identity.";
		return DEFERRED_LOCAL_CHARACTER_CLASS_REPLACEMENT_RESULT::FATAL_FAILURE;
	}

	if (pCurrentRecord->eCharacterClass == Pending.Snapshot.eCharacterClass &&
		pCurrentRecord->eMadnessForm == Pending.Snapshot.eMadnessForm)
	{
		Clear_DeferredLocalCharacterClassReplacement();
		return DEFERRED_LOCAL_CHARACTER_CLASS_REPLACEMENT_RESULT::COMMITTED;
	}

	const CHARACTER_REPLACE_RESULT ReplaceResult = Replace_CharacterClass(Pending.Snapshot);

	if (CHARACTER_REPLACE_RESULT::RECOVERED_FAILURE == ReplaceResult)
	{
		return DEFERRED_LOCAL_CHARACTER_CLASS_REPLACEMENT_RESULT::RECOVERED_FAILURE;
	}

	// 판단 1. CHARACTER_REPLACE_RESULT::FATAL_FAILURE 상태에 들어온 경우의 동작은
	// Clear_DeferredLocalCharacterClassReplacement 호출로 처리한다.
	if (CHARACTER_REPLACE_RESULT::FATAL_FAILURE == ReplaceResult)
	{
		Clear_DeferredLocalCharacterClassReplacement();
		return DEFERRED_LOCAL_CHARACTER_CLASS_REPLACEMENT_RESULT::FATAL_FAILURE;
	}

	const shared_ptr<CCharacter> pCharacter = Get_LocalCharacter();
	const float3_t Position(Pending.Snapshot.fPositionX, Pending.Snapshot.fPositionY, Pending.Snapshot.fPositionZ);
	const bool_t isMoving = Pending.Snapshot.eLocomotionState == PLAYER_LOCOMOTION_STATE::MOVING;

	if (pCharacter)
	{
		pCharacter->Apply_LocalMoveSnapshot(
			LocalMoveSnapshot(Pending.Snapshot, Pending.iServerTick),
			Pending.Snapshot.eAction == LostArk::Shared::PLAYER_ACTION_STATE::SKILL);
	}

	// 실패 조건 1. 교체할 캐릭터가 존재하고 새 클래스·행동 상태를 적용할 수 있어야 한다.
	// 실패 조건 2. 어느 준비 단계든 실패하면 보류 중인 교체를 해제하고 표현 실패 원인을 남긴다.
	if (nullptr == pCharacter ||
		!pCharacter->Apply_NetworkState(Position, Pending.Snapshot.fYawDegrees, isMoving, Pending.iServerTick) ||
		!pCharacter->Apply_MarioPresentation(
			Pending.Snapshot.iMarioStage >= 1u && Pending.Snapshot.iMarioStage <= 4u) ||
		!pCharacter->Apply_NetworkAction(
			Pending.Snapshot.eAction,
			Pending.Snapshot.iSkillId,
			Pending.iServerTick,
			Pending.Snapshot.iActionStartTick,
			Pending.Snapshot.fYawDegrees,
			Pending.Snapshot.iComboStage,
			Pending.Snapshot.hasSkillTarget,
			float3_t(Pending.Snapshot.fSkillTargetX, Pending.Snapshot.fSkillTargetY, Pending.Snapshot.fSkillTargetZ),
			Pending.Snapshot.eKoukuHudMode,
			Pending.Snapshot.eAttachmentSlot,
			Pending.Snapshot.isKnockbackAirborne))
	{
		Clear_DeferredLocalCharacterClassReplacement();
		m_strPendingPresentationFailure = "Deferred local class replacement could not apply its latest snapshot.";
		return DEFERRED_LOCAL_CHARACTER_CLASS_REPLACEMENT_RESULT::FATAL_FAILURE;
	}

	pCharacter->Apply_NetworkStance(Pending.Snapshot.eStance);
	pCharacter->Apply_NetworkPresentationHidden(
		(Pending.Snapshot.CardMaze.flags & LostArk::Shared::CARD_MAZE_ENTRY_HIDDEN) != 0u);
	CCombatHUDViewModel::Get().Apply_LocalPlayer(
		Pending.iServerTick,
		Pending.Snapshot.eCharacterClass,
		Pending.Snapshot);
	Clear_DeferredLocalCharacterClassReplacement();

	return DEFERRED_LOCAL_CHARACTER_CLASS_REPLACEMENT_RESULT::COMMITTED;
}

// 이전 미니맵 스냅샷을 비우고 현재 복제 객체에서 플레이어·NPC에 표시할 마커를 수집한다.
void CClientReplication::Collect_MinimapMarkers(MINIMAP_MARKER_SNAPSHOT& outSnapshot) const
{
	outSnapshot = {};

	const shared_ptr<CCharacter> localCharacter = m_Registry.Resolve(m_LocalCharacterHandle);
	const auto ReadGroundXZ = [](const shared_ptr<Engine::CTransform>& pTransform, f32_t& outX, f32_t& outZ) -> bool_t
	{
		// 판단 1. pTransform의 멤버 Get_State에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == pTransform)
		{
			return false;
		}

		float4_t vPosition{};

		XMStoreFloat4(&vPosition, pTransform->Get_State(STATE::POSITION));
		outX = vPosition.x;
		outZ = vPosition.z;
		return true;
	};

	if (nullptr != localCharacter &&
		ReadGroundXZ(localCharacter->Get_Transform(), outSnapshot.fLocalX, outSnapshot.fLocalZ))
	{
		outSnapshot.hasLocal = true;
		float4_t vLook{};

		XMStoreFloat4(&vLook, localCharacter->Get_Transform()->Get_State(STATE::LOOK));
		outSnapshot.fLocalYawDegrees = XMConvertToDegrees(std::atan2(vLook.x, vLook.z));
	}

	// 판단 2. outSnapshot.Players에 넣을 값은 m_Registry.Get_LivePlayers()의 각 항목에서 가져온다.
	for (const LIVE_NET_PLAYER& player : m_Registry.Get_LivePlayers())
	{
		// 판단 2-1. player.pCharacter의 멤버 Get_Transform에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == player.pCharacter || player.pCharacter == localCharacter)
		{
			continue;
		}

		MINIMAP_MARKER marker{};

		if (!ReadGroundXZ(player.pCharacter->Get_Transform(), marker.fX, marker.fZ))
		{
			continue;
		}

		marker.bParty = (m_PartyRoster.GuideCompanion &&
						 m_PartyRoster.GuideCompanion->iNetEntityId == player.Record.iNetEntityId) ||
						std::any_of(
							m_PartyRoster.Members.begin(),
							m_PartyRoster.Members.end(),
							[&](const LostArk::Shared::PARTY_ROSTER_MEMBER& member)
							{
								return member.iNetEntityId == player.Record.iNetEntityId;
							});
		outSnapshot.Players.push_back(marker);
	}

	for (const auto& [entityId, presentation] : m_WorldEntities)
	{
		(void)entityId;

		if (LostArk::Shared::WORLD_ENTITY_KIND::BOSS != presentation.eKind)
		{
			continue;
		}

		shared_ptr<Engine::CTransform> pTransform;

		// 판단 3. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const shared_ptr<CValtan> pValtan = presentation.pValtan.lock())
		{
			pTransform = pValtan->Get_Transform();
		}
		// 판단 3-1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		else if (const shared_ptr<CActorObject> pNpc = presentation.pActor.lock())
		{
			pTransform = pNpc->Get_Transform();
		}

		MINIMAP_MARKER marker{};

		if (ReadGroundXZ(pTransform, marker.fX, marker.fZ))
		{
			outSnapshot.Bosses.push_back(marker);
		}
	}

	for (const auto& [entityId, presentation] : m_WorldEntities)
	{
		(void)entityId;

		if (LostArk::Shared::WORLD_ENTITY_KIND::NPC != presentation.eKind)
		{
			continue;
		}

		const shared_ptr<CActorObject> pNpc = presentation.pActor.lock();
		MINIMAP_MARKER_SNAPSHOT::NPC_MARKER marker{};

		if (nullptr == pNpc || !ReadGroundXZ(pNpc->Get_Transform(), marker.fX, marker.fZ))
		{
			continue;
		}

		marker.strPlacementId = presentation.strPlacementId;
		outSnapshot.Npcs.push_back(std::move(marker));
	}
}

void CClientReplication::Collect_KoukuPresentationViews(
	vector<KOUKU_BOSS_PRESENTATION_VIEW>& bosses, vector<KOUKU_CARD_PRESENTATION_VIEW>& cards) const
{
	bosses.clear();
	cards.clear();

	if (m_Desc.iLayerLevelIndex != ETOUI(LEVEL::KOUKUSAYDON_ARENA))
	{
		return;
	}

	for (const auto& [id, entity] : m_WorldEntities)
	{
		if (entity.eKind == LostArk::Shared::WORLD_ENTITY_KIND::BOSS && !entity.pActor.expired() &&
			!entity.bPresentationIsolated && entity.KoukuSnapshot.iNetEntityId == id)
		{
			if (const auto boss = std::dynamic_pointer_cast<CKoukuSaydon>(entity.pActor.lock()))
			{
				bosses.push_back(
					{boss,
					 entity.KoukuSnapshot,
					 m_iLastServerTick,
					 entity.iOwnerBossNetEntityId,
					 entity.strArchetypeId});
			}
		}
	}

	const auto& raid = Get_KoukuRaidState();
	using LostArk::Shared::KOUKUSAYDON_RAID_PHASE;
	const bool running =
		raid.ePhase == KOUKUSAYDON_RAID_PHASE::PREPARING || raid.ePhase == KOUKUSAYDON_RAID_PHASE::CINEMATIC ||
		raid.ePhase == KOUKUSAYDON_RAID_PHASE::COMBAT || raid.ePhase == KOUKUSAYDON_RAID_PHASE::WAIT_GATE ||
		raid.ePhase == KOUKUSAYDON_RAID_PHASE::WAIT_MINIGAME || raid.ePhase == KOUKUSAYDON_RAID_PHASE::WAIT_ENTRY;
	const auto live = m_Registry.Get_LivePlayers();

	// 판단 1. cards에 넣을 값은 m_CameraPlayerSnapshots의 각 항목에서 가져온다.
	for (const auto& snapshot : m_CameraPlayerSnapshots)
	{
		OBJECT_HANDLE handle;

		if (m_Registry.Find_Handle(snapshot.iNetEntityId, handle))
		{
			if (auto character = m_Registry.Resolve(handle))
			{
				const auto player = std::find_if(
					live.begin(),
					live.end(),
					[&](const auto& value)
					{
						return value.Record.iNetEntityId == snapshot.iNetEntityId;
					});
				const bool participant = !running || (player != live.end() &&
													  std::find(
														  raid.ParticipantPlayerIds.begin(),
														  raid.ParticipantPlayerIds.end(),
														  player->Record.iPlayerId) != raid.ParticipantPlayerIds.end());

				cards.push_back({character, snapshot, participant});
			}
		}
	}
}

void CClientReplication::Collect_KoukuMazeTargets(vector<KOUKU_MAZE_TARGET_VIEW>& targets) const
{
	targets.clear();

	// 판단 1. 미로 타깃은 쿠크 아레나의 월드 상태에서만 의미가 있다. 다른 레벨의 복제 엔티티를 같은 목록에 섞지 않는다.
	if (m_Desc.iLayerLevelIndex != ETOUI(LEVEL::KOUKUSAYDON_ARENA))
	{
		return;
	}

	for (const auto& [id, entity] : m_WorldEntities)
	{
		if (entity.eKind == LostArk::Shared::WORLD_ENTITY_KIND::MONSTER && !entity.pActor.expired() &&
			!entity.bPresentationIsolated && entity.KoukuSnapshot.iNetEntityId == id &&
			entity.KoukuSnapshot.iCurrentHp > 0u)
		{
			if (const auto monster = std::dynamic_pointer_cast<CMonster>(entity.pActor.lock()))
			{
				targets.push_back({monster, id, entity.strArchetypeId});
			}
		}
	}
}

// 살아 있는 복제 플레이어 목록에서 표시용 정보를 모아 네트워크 엔티티 ID 순으로 정렬한다.
void CClientReplication::Collect_PlayerViews(vector<REPLICATED_PLAYER_VIEW>& outPlayers) const
{
	const vector<LIVE_NET_PLAYER> livePlayers = m_Registry.Get_LivePlayers();
	const shared_ptr<CCharacter> localCharacter = m_Registry.Resolve(m_LocalCharacterHandle);

	outPlayers.resize(livePlayers.size());

	for (size_t index = 0u; index < livePlayers.size(); ++index)
	{
		const LIVE_NET_PLAYER& source = livePlayers[index];
		REPLICATED_PLAYER_VIEW& target = outPlayers[index];
		target.iPlayerId = source.Record.iPlayerId;
		target.iNetEntityId = source.Record.iNetEntityId;
		target.eCharacterClass = source.Record.eCharacterClass;
		target.eControlKind = source.Record.eControlKind;
		target.strNickname = source.Record.strNickName;

		if (const auto title = m_HonorTitleByNetEntityId.find(source.Record.iNetEntityId);
			m_HonorTitleByNetEntityId.end() != title)
		{
			target.iHonorTitleId = title->second;
		}

		target.isLocal = nullptr != localCharacter && source.pCharacter == localCharacter;
		target.pCharacter = source.pCharacter;
	}

	std::sort(
		outPlayers.begin(),
		outPlayers.end(),
		[](const REPLICATED_PLAYER_VIEW& left, const REPLICATED_PLAYER_VIEW& right)
		{
			return left.iNetEntityId < right.iNetEntityId;
		});
}

// 전역 디버그 가시성의 현재 스냅샷을 읽고 이 복제 인스턴스의 표시 상태에 반영한다.
void CClientReplication::Sync_GlobalCombatDebugVisibility()
{
	const COMBAT_DEBUG_VISIBILITY_SNAPSHOT Visibility = Get_GlobalCombatDebugVisibility();

	if (Visibility.iRevision == m_CombatDebugVisibility.iRevision)
	{
		return;
	}

	Apply_CombatDebugVisibility(Visibility);
}

NS_END

// 전달받은 가시성 스냅샷을 저장하고 복제된 대상의 전투 디버그 표시 옵션을 같은 값으로 맞춘다.
void Client::CClientReplication::Apply_CombatDebugVisibility(const COMBAT_DEBUG_VISIBILITY_SNAPSHOT& Visibility)
{
	m_CombatDebugVisibility = Visibility;

	for (const shared_ptr<CCharacter>& character : m_Registry.Get_LiveObjects())
	{
		// 판단 1. character의 참조를 얻은 경우에만 멤버 Set_CombatColliderDebugVisible에 접근한다.
		if (nullptr != character)
		{
			character->Set_CombatColliderDebugVisible(Visibility.bPlayerBodyCollider);
#ifdef _DEBUG
			character->Set_SkillHitAreaDebugVisible(Visibility.bPlayerSkillHitGeometry);
#endif
		}
	}

	for (auto& [netEntityId, presentation] : m_WorldEntities)
	{
		(void)netEntityId;

		if (LostArk::Shared::WORLD_ENTITY_KIND::BOSS == presentation.eKind)
		{
			// 판단 2. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
			if (const shared_ptr<CKoukuSaydon> boss =
					std::dynamic_pointer_cast<CKoukuSaydon>(presentation.pActor.lock()))
			{
				boss->Set_CombatColliderDebugVisible(Visibility.bBossBodyCollider);
			}
		}
#ifdef _DEBUG
		if (LostArk::Shared::WORLD_ENTITY_KIND::NPC == presentation.eKind)
		{
			if (const auto summon = std::dynamic_pointer_cast<CEstherSummon>(presentation.pActor.lock()))
			{
				summon->Set_SkillHitAreaDebugVisible(Visibility.bPlayerSkillHitGeometry);
			}
		}
		if (shared_ptr<CValtan> valtan = presentation.pValtan.lock())
		{
			valtan->Set_CombatDebugVisibility(
				Visibility.bBossBodyCollider,
				Visibility.bBossPatternHitPulse,
				Visibility.bBossStageGeometry,
				Visibility.bCounterProxy);
		}
#endif
	}
}

// 전투 오브젝트 타격 영역 디버그 자료의 로드 시도를 기록한 뒤 사용할 수 있는 표시 기하를 준비한다.
#ifdef _DEBUG
NS_BEGIN(Client)

bool_t CClientReplication::Load_CombatObjectHitAreaDebug(string& strOutStatus)
{
	m_isCombatObjectHitAreaDebugLoadAttempted = true;

	const std::filesystem::path Path =
		CProjectDataRoot::Resolve(std::filesystem::path(L"Encounters") / L"Valtan" / L"ValtanCombatObjects.json");

	// 판단 1. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (Path.empty())
	{
		strOutStatus = "Combat-object hit Debug document resolved outside Project Data root.";
		return false;
	}

	ifstream Input(Path, std::ios::binary);

	// 판단 2. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (!Input.is_open())
	{
		strOutStatus = "Combat-object hit Debug document is missing.";
		return false;
	}

	const string Text{std::istreambuf_iterator<char>(Input), std::istreambuf_iterator<char>()};
	DATA_JSON_VALUE Root;

	// 판단 3. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (!CDataJson::Parse(Text, Root, strOutStatus) || !Root.Is_Object())
	{
		if (strOutStatus.empty())
		{
			strOutStatus = "Combat-object hit Debug document root is invalid.";
		}

		return false;
	}

	const auto Field =
		[](const DATA_JSON_VALUE& Object, const char* const pName, const DATA_JSON_TYPE eType) -> const DATA_JSON_VALUE*
	{
		const DATA_JSON_VALUE* pValue = Object.Find(pName);

		return nullptr != pValue && pValue->Get_Type() == eType ? pValue : nullptr;
	};
	const auto ReadString =
		[&Field](const DATA_JSON_VALUE& Object, const char* const pName, string& strOutValue) -> bool_t
	{
		const DATA_JSON_VALUE* pValue = Field(Object, pName, DATA_JSON_TYPE::STRING);

		// 판단 4. pValue의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == pValue || pValue->Get_String().empty())
		{
			return false;
		}

		strOutValue = pValue->Get_String();
		return true;
	};
	const auto ReadU32 = [&Field](const DATA_JSON_VALUE& Object, const char* const pName, uint32_t& iOutValue) -> bool_t
	{
		const DATA_JSON_VALUE* pValue = Field(Object, pName, DATA_JSON_TYPE::NUMBER);

		// 판단 5. pValue의 멤버 Get_Number에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == pValue)
		{
			return false;
		}

		const double Value = pValue->Get_Number();

		// 판단 6. Value가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(Value) || std::floor(Value) != Value || Value < 0.0 ||
			Value > static_cast<double>((numeric_limits<uint32_t>::max)()))
		{
			return false;
		}

		iOutValue = static_cast<uint32_t>(Value);
		return true;
	};
	const auto ReadFloat = [&Field](const DATA_JSON_VALUE& Object, const char* const pName, f32_t& fOutValue) -> bool_t
	{
		const DATA_JSON_VALUE* pValue = Field(Object, pName, DATA_JSON_TYPE::NUMBER);

		if (nullptr == pValue || !std::isfinite(pValue->Get_Number()) || std::abs(pValue->Get_Number()) > 100000.0)
		{
			return false;
		}

		fOutValue = static_cast<f32_t>(pValue->Get_Number());
		return std::isfinite(fOutValue);
	};

	string Schema;
	string EncounterId;
	uint32_t iFormatVersion = 0u;
	const DATA_JSON_VALUE* pObjects = Field(Root, "objects", DATA_JSON_TYPE::ARRAY);

	if (!ReadString(Root, "schema", Schema) || "lostark.valtan-combat-objects" != Schema ||
		!ReadU32(Root, "formatVersion", iFormatVersion) || 1u != iFormatVersion ||
		!ReadString(Root, "encounterId", EncounterId) || "ENCOUNTER_VALTAN" != EncounterId || nullptr == pObjects ||
		pObjects->Get_Array().size() > LostArk::Shared::MAX_COMBAT_OBJECTS_PER_SNAPSHOT)
	{
		strOutStatus = "Combat-object hit Debug document identity is invalid.";
		return false;
	}

	unordered_map<string, vector<COMBAT_OBJECT_HIT_AREA_DEBUG>> Staged;

	// 판단 7. pObjects->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& Object : pObjects->Get_Array())
	{
		string ArchetypeId;
		uint32_t iLifeMs = 0u;
		const DATA_JSON_VALUE* pHits = Field(Object, "hits", DATA_JSON_TYPE::ARRAY);

		// 판단 7-1. Staged.emplace도 ArchetypeId를 사용하므로 먼저 ReadString의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!Object.Is_Object() || !ReadString(Object, "combatObjectArchetypeId", ArchetypeId) ||
			!ReadU32(Object, "lifeMs", iLifeMs) || 0u == iLifeMs || nullptr == pHits || pHits->Get_Array().size() > 16u)
		{
			strOutStatus = "Combat-object hit Debug archetype row is invalid.";
			return false;
		}

		auto [Definition, bInserted] = Staged.emplace(ArchetypeId, vector<COMBAT_OBJECT_HIT_AREA_DEBUG>{});

		if (!bInserted)
		{
			strOutStatus = "Combat-object hit Debug archetype is duplicated: " + ArchetypeId;
			return false;
		}

		// 판단 7-2. pHits->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
		for (const DATA_JSON_VALUE& Hit : pHits->Get_Array())
		{
			COMBAT_OBJECT_HIT_AREA_DEBUG Area;
			string HitId;
			string Trigger;

			// 실패 조건 1. 전투 객체의 타격 행은 정해진 구조와 유효한 모양·크기를 가져야 한다.
			// 실패 조건 2. 반복 횟수에 맞게 간격을 검사해 한 번짜리와 반복 타격의 시간을 혼동하지 않는다.
			if (!Hit.Is_Object() || !ReadString(Hit, "hitId", HitId) ||
				!ReadString(Hit, "hitShape", Area.strHitShape) || !ReadString(Hit, "trigger", Trigger) ||
				!ReadFloat(Hit, "hitOuterRadius", Area.fOuterRadiusM) ||
				!ReadFloat(Hit, "hitInnerRadius", Area.fInnerRadiusM) ||
				!ReadFloat(Hit, "hitAngleDegrees", Area.fAngleDegrees) || !ReadFloat(Hit, "hitLength", Area.fLengthM) ||
				!ReadFloat(Hit, "hitHalfWidth", Area.fHalfWidthM) || !ReadU32(Hit, "atMs", Area.iAtMs) ||
				!ReadU32(Hit, "repeatCount", Area.iRepeatCount) ||
				!ReadU32(Hit, "repeatIntervalMs", Area.iRepeatIntervalMs) ||
				("CONTACT" != Trigger && "TIMED" != Trigger) || 0u == Area.iRepeatCount || Area.iRepeatCount > 64u ||
				(1u == Area.iRepeatCount ? 0u != Area.iRepeatIntervalMs : 0u == Area.iRepeatIntervalMs))
			{
				strOutStatus = "Combat-object hit Debug row is invalid: " + ArchetypeId;
				return false;
			}

			Area.bContact = "CONTACT" == Trigger;

			const bool_t bZeroRadii = 0.f == Area.fOuterRadiusM && 0.f == Area.fInnerRadiusM;
			const bool_t bZeroDirectional =
				0.f == Area.fAngleDegrees && 0.f == Area.fLengthM && 0.f == Area.fHalfWidthM;
			const bool_t bValidShape =
				("CIRCLE" == Area.strHitShape && Area.fOuterRadiusM > 0.f && 0.f == Area.fInnerRadiusM &&
				 bZeroDirectional) ||
				("RING" == Area.strHitShape && Area.fOuterRadiusM > Area.fInnerRadiusM && Area.fInnerRadiusM > 0.f &&
				 bZeroDirectional) ||
				("CONE" == Area.strHitShape && bZeroRadii && Area.fAngleDegrees > 0.f && Area.fAngleDegrees <= 180.f &&
				 Area.fLengthM > 0.f && 0.f == Area.fHalfWidthM) ||
				("BOX" == Area.strHitShape && bZeroRadii && 0.f == Area.fAngleDegrees && Area.fLengthM > 0.f &&
				 Area.fHalfWidthM > 0.f);
			const uint64_t iLastPulseMs = static_cast<uint64_t>(Area.iAtMs) +
										  static_cast<uint64_t>(Area.iRepeatCount - 1u) * Area.iRepeatIntervalMs;

			if (!bValidShape || iLastPulseMs >= iLifeMs)
			{
				strOutStatus = "Combat-object hit Debug shape or clock is invalid: " + ArchetypeId + "/" + HitId;
				return false;
			}

			Definition->second.push_back(std::move(Area));
		}
	}

	m_CombatObjectHitAreasByArchetype = std::move(Staged);
	strOutStatus = "Combat-object hit Debug geometry loaded.";

	return true;
}

// 현재 투영된 전투 오브젝트가 있을 때만 타격 영역 기하를 순회해 디버그 색으로 그린다.
void CClientReplication::Draw_CombatObjectHitAreaDebug()
{
	if (0u == m_CombatObjectProjectionRuntime.Get_Count() || 0u == m_iLastServerTick)
	{
		return;
	}

	if (!m_isCombatObjectHitAreaDebugLoadAttempted)
	{
		string Status;

		if (!Load_CombatObjectHitAreaDebug(Status))
		{
			OutputDebugStringA(("[Client][CombatObjectDebug] " + Status + "\n").c_str());
			return;
		}
	}

	if (m_CombatObjectHitAreasByArchetype.empty())
	{
		return;
	}

	constexpr uint32_t COMBAT_OBJECT_HIT_COLOR_RGBA = 40u | (255u << 8) | (90u << 16) | (255u << 24);
	constexpr f32_t METERS_TO_UNITS = 100.f;
	const auto ToUnits = [](const f32_t fMeters)
	{
		return static_cast<int32_t>(fMeters * METERS_TO_UNITS + 0.5f);
	};

	m_CombatObjectProjectionRuntime.Visit_Records(
		[&](const COMBAT_OBJECT_PROJECTION_RECORD& Record)
		{
			const auto Definition = m_CombatObjectHitAreasByArchetype.find(Record.strCombatObjectArchetypeId);

			if (m_CombatObjectHitAreasByArchetype.end() == Definition)
			{
				return;
			}

			float4x4_t Root{};

			XMStoreFloat4x4(
				&Root,
				XMMatrixRotationY(XMConvertToRadians(Record.Snapshot.fYawDegrees)) * XMMatrixTranslation(
																						 Record.Snapshot.fPositionX,
																						 Record.Snapshot.fPositionY,
																						 Record.Snapshot.fPositionZ));

			// 판단 1. Definition->second에는 개별 적용 대상이 들어 있다. Draw 호출은 그 목록에서 꺼낸 항목마다 수행한다.
			for (const COMBAT_OBJECT_HIT_AREA_DEBUG& Area : Definition->second)
			{
				if (!COMBAT_OBJECT_HIT_DEBUG_CLOCK::Is_Visible(
						Area.bContact,
						m_iLastServerTick,
						Record.iSpawnTick,
						Area.iAtMs,
						Area.iRepeatCount,
						Area.iRepeatIntervalMs))
				{
					continue;
				}

				HIT_AREA_SHAPE Shape{};

				if ("CIRCLE" == Area.strHitShape || "RING" == Area.strHitShape)
				{
					Shape.iAreaType = 1;
					Shape.iAreaRange = ToUnits(Area.fOuterRadiusM);
					Shape.iAreaInner = ToUnits(Area.fInnerRadiusM);
				}
				else if ("CONE" == Area.strHitShape)
				{
					Shape.iAreaType = 3;
					Shape.iAreaRange = ToUnits(Area.fLengthM);
					Shape.iAreaAngle = static_cast<int32_t>(Area.fAngleDegrees + 0.5f);
				}
				else if ("BOX" == Area.strHitShape)
				{
					Shape.iAreaType = 2;
					Shape.iAreaRange = ToUnits(Area.fLengthM);
					Shape.iAreaAngle = ToUnits(Area.fHalfWidthM * 2.f);
				}

				CHitAreaWire::Draw(Root, Shape, COMBAT_OBJECT_HIT_COLOR_RGBA);
			}
		});
}

NS_END
#endif

// 호출 위치 · CClientReplication::Commit_PlayerSpawn
bool Client::CClientReplication::Create_Character(
	const CHARACTER_CLASS_ID characterClass,
	const LostArk::Shared::PLAYER_MADNESS_FORM madnessForm,
	const string_view nickName,
	const uint8_t voiceType,
	const string& appearanceJson,
	const float3_t& position,
	const f32_t yawDegrees,
	const bool_t isLocallyControlled,
	shared_ptr<CCharacter>& outCharacter)
{
	outCharacter.reset();

	const CHARACTER_SPEC* spec = nullptr;

	if (LostArk::Shared::PLAYER_MADNESS_FORM::CLOWN == madnessForm)
	{
		// 판단 1. 광대 변신은 전용 골격 MN_RPCZ_00-1을 레벨에서 준비한다. 퀵슬롯은 원래 직업으로 해석하므로 플레이어 직업은 유지한다.
		if (FAILED(
				CLoading_BossKoukuSaydon::Ensure_ClownBodyPrototype(
					m_Desc.pDevice,
					m_Desc.pContext,
					m_Desc.iPrototypeLevelIndex)))
		{
			return false;
		}

		spec = CCharacterCatalog::Find_ClownSpec();
	}
	else
	{
		if (!CLoading_Character::Is_Ready(m_Desc.iPrototypeLevelIndex, characterClass))
		{
			return false;
		}

		spec = CCharacterCatalog::Find_Spec(characterClass);
	}

	if (nullptr == spec)
	{
		return false;
	}

	CCharacter::CHARACTER_DESC desc{};
	desc.iPrototypeLevelIndex = m_Desc.iPrototypeLevelIndex;
	desc.pSpec = spec;
	desc.eCharacterClass = characterClass;
	desc.pNavigationPrototypeTag = isLocallyControlled ? m_strLocalPlayerNavigationPrototypeTag.c_str() : nullptr;
	desc.fSpeedPerSec = 6.f;
	desc.fRotationPerSec = 180.f;
	desc.vPosition = position;
	desc.strNickName = nickName;
	desc.iVoiceType = voiceType;
	desc.isLocallyControlled = isLocallyControlled;

	shared_ptr<CGameObject> gameObject;

	if (FAILED(
			CGameInstance::Get().Add_GameObject_to_Layer(
				m_Desc.iPrototypeLevelIndex,
				TEXT("Prototype_GameObject_Character"),
				m_Desc.iLayerLevelIndex,
				m_Desc.strPlayerLayerTag,
				&desc,
				&gameObject)))
	{
		return false;
	}

	const shared_ptr<CCharacter> character = std::dynamic_pointer_cast<CCharacter>(gameObject);

	// 판단 2. character의 멤버 Get_Transform에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == character || nullptr == character->Get_Transform())
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(
			m_Desc.iLayerLevelIndex,
			m_Desc.strPlayerLayerTag,
			gameObject);
		return false;
	}

	character->Get_Transform()->Rotation(0.f, yawDegrees, 0.f);
	character->Set_CombatColliderDebugVisible(m_CombatDebugVisibility.bPlayerBodyCollider);
#ifdef _DEBUG
	character->Set_SkillHitAreaDebugVisible(m_CombatDebugVisibility.bPlayerSkillHitGeometry);
#endif
	// 판단 3. 월드에 들어온 캐릭터의 저장 외형을 적용한다. 캐릭터 선택 화면은 자체 편집기가 외형을 소유하며 광대 골격에는 원래 외형을 적용할 수 없다.
	if (!appearanceJson.empty() && LostArk::Shared::PLAYER_MADNESS_FORM::CLOWN != madnessForm &&
		m_Desc.iPrototypeLevelIndex != ETOUI(LEVEL::CHARACTER_SELECT))
	{
		if (!CCustomizingView::Apply_SavedLook(character, appearanceJson, m_Desc.pDevice, m_Desc.pContext, true))
		{
			m_strPendingPresentationFailure =
				"Server-replicated appearance could not be applied to " + string(nickName);
			CGameInstance::Get().Remove_GameObject_from_Layer(
				m_Desc.iLayerLevelIndex,
				m_Desc.strPlayerLayerTag,
				character);
			return false;
		}
	}

	outCharacter = character;

	return true;
}

NS_BEGIN(Client)

bool CClientReplication::Apply_Spawn(const LostArk::Shared::S2C_PLAYER_SPAWNED& spawned)
{
	// 서버 생성 통지를 레지스트리용 기록으로 바꾼다. 중복 신원과 모델 준비 상태를 확인한 뒤 캐릭터를 만들고 등록한다.

	const NET_PLAYER_RECORD stagedRecord = Make_Record(spawned);

	if (const NET_PLAYER_RECORD* existing = m_Registry.Find_Record(spawned.iNetEntityId))
	{
		// 이미 등록한 ID의 재통지는 최초 생성 기록과 같아야 한다. 같은 ID로 다른 신원이 들어오면 실패를 반환한다.
		return Is_Same_Record(*existing, stagedRecord);
	}

	const auto pending = m_PendingPlayerSpawns.find(spawned.iNetEntityId);

	// 판단 1. pending가 m_PendingPlayerSpawns의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (pending != m_PendingPlayerSpawns.end())
	{
		return Is_Same_Record(Make_Record(pending->second), stagedRecord);
	}

	if (!CLoading_Character::Is_Ready(m_Desc.iPrototypeLevelIndex, spawned.eCharacterClass))
	{
		if (m_PendingPlayerSpawns.size() >= LostArk::Shared::MAX_WORLD_SNAPSHOT_PLAYERS)
		{
			return false;
		}

		m_PendingPlayerSpawns.emplace(spawned.iNetEntityId, spawned);
		return true;
	}

	return Commit_PlayerSpawn(spawned);
}

bool CClientReplication::Commit_PlayerSpawn(const LostArk::Shared::S2C_PLAYER_SPAWNED& spawned)
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Network.PlayerPresentation.CommitSpawn");
	const NET_PLAYER_RECORD stagedRecord = Make_Record(spawned);
	const bool_t isLocallyControlled = spawned.iPlayerId == CNetworkManager::Get().Get_LocalPlayerId();

	shared_ptr<CCharacter> character;

	// spawn에는 변신 형태가 없다. 기본 몸체로 등록하고 첫 스냅샷에서 광대 상태가 확인되면 몸체를 교체한다.
	// 판단 1. Client::CClientReplication::Advance_PlayerAssetPreparation에서 이 반환값을 받으면 m_strPendingPresentationFailure 값을 갱신한다.
	// 판단 조건 1. 서버의 생성 메시지에서 받은 직업·위치·식별값으로 표현 객체를 만들지 못하면 해당 생성의 후속 등록을 수행할 수 없다.
	if (!Create_Character(
			spawned.eCharacterClass,
			LostArk::Shared::PLAYER_MADNESS_FORM::NORMAL,
			spawned.strNickName,
			spawned.iVoiceType,
			spawned.strAppearanceJson,
			float3_t(spawned.fPositionX, spawned.fPositionY, spawned.fPositionZ),
			spawned.fYawDegrees,
			isLocallyControlled,
			character))
	{
		return false;
	}

	WATERPANG_NPC_PLAYER_VIEW npcView;

	if (!spawned.strWaterpangNpcArchetypeId.empty() && !Create_WaterpangNpcPlayer(spawned, npcView))
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(m_Desc.iLayerLevelIndex, m_Desc.strPlayerLayerTag, character);
		return false;
	}

	OBJECT_HANDLE handle{};

	if (!m_Registry.Register(stagedRecord, character, handle))
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(m_Desc.iLayerLevelIndex, m_Desc.strPlayerLayerTag, character);

		if (const auto npc = npcView.npc.lock())
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				m_Desc.iLayerLevelIndex,
				m_Desc.strWorldEntityLayerTag,
				npc);
		}

		return false;
	}

	if (!spawned.strWaterpangNpcArchetypeId.empty())
	{
		m_WaterpangNpcPlayers.insert_or_assign(spawned.iNetEntityId, std::move(npcView));
		character->Apply_NetworkPresentationHidden(true);
	}

	if (isLocallyControlled)
	{
		m_LocalCharacterHandle = handle;
		CAnimationTargetService::Bind(character);
	}

	return true;
}

bool CClientReplication::Create_WaterpangNpcPlayer(
	const LostArk::Shared::S2C_PLAYER_SPAWNED& spawned, WATERPANG_NPC_PLAYER_VIEW& out)
{
	if (spawned.eControlKind != LostArk::Shared::PLAYER_CONTROL_KIND::WATERPANG_AI ||
		m_Desc.iLayerLevelIndex != ETOUI(LEVEL::MAHARAKA))
	{
		return false;
	}

	const auto* actor = CActorCatalog::Find_Npc(spawned.strWaterpangNpcArchetypeId);

	// 판단 1. actor의 멤버 shaderProfile에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!actor ||
		FAILED(
			CLoading_Npc::Ensure_Prototypes(
				m_Desc.pDevice,
				m_Desc.pContext,
				m_Desc.iPrototypeLevelIndex,
				spawned.strWaterpangNpcArchetypeId)) ||
		FAILED(
			CLoading_Npc::Ensure_WaterpangObjectPrototype(
				m_Desc.pDevice,
				m_Desc.pContext,
				m_Desc.iPrototypeLevelIndex)))
	{
		return false;
	}

	CActorObject::ACTOR_DESC desc{};
	desc.iPrototypeLevelIndex = m_Desc.iPrototypeLevelIndex;
	desc.strModelTag = CLoading_Npc::Get_ModelPrototypeTag(spawned.strWaterpangNpcArchetypeId);
	desc.strShaderTag = actor->shaderProfile == "esther" ? TEXT("Prototype_Component_Shader_VtxEstherNpc")
														 : TEXT("Prototype_Component_Shader_VtxAnimMeshBinary");
	desc.pIdleClip = actor->idleClip.c_str();
	desc.vPosition = {spawned.fPositionX, spawned.fPositionY, spawned.fPositionZ};
	desc.fYawDegree = spawned.fYawDegrees;
	desc.bSuppressRootMotion = true;
	desc.bInterpolateNetworkTransform = true;
	shared_ptr<CGameObject> object;

	if (FAILED(
			CGameInstance::Get().Add_GameObject_to_Layer(
				m_Desc.iPrototypeLevelIndex,
				CLoading_Npc::Get_WaterpangObjectPrototypeTag(),
				m_Desc.iLayerLevelIndex,
				m_Desc.strWorldEntityLayerTag,
				&desc,
				&object)))
	{
		return false;
	}

	const auto npc = std::dynamic_pointer_cast<CWaterpangActor>(object);

	if (!npc || !npc->Apply_NetworkState(desc.vPosition, desc.fYawDegree) || !npc->Get_Model() ||
		!npc->Prepare_WaterGun(m_Desc.iPrototypeLevelIndex))
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(
			m_Desc.iLayerLevelIndex,
			m_Desc.strWorldEntityLayerTag,
			object);
		return false;
	}

	const auto model = npc->Get_Model();
	const auto hasClip = [&](const char* name)
	{
		for (uint32_t i = 0; i < model->Get_NumAnimations(); ++i)
		{
			if (const auto* clip = model->Get_AnimationName(i); clip && string_view(clip) == name)
			{
				return true;
			}
		}

		return false;
	};
	WATERPANG_NPC_PLAYER_VIEW staged;
	staged.npc = npc;
	staged.idleClip = staged.currentClip = actor->idleClip;

	for (const auto* clip :
		 {"npc_run_battle_1", "npc_run_away_1", "npc_walk_normal_1", "run_battle_1", "walk_normal_1"})
	{
		if (hasClip(clip))
		{
			staged.runClip = clip;
			break;
		}
	}

	// 주민 모델에 실제로 있는 공격 클립을 선택한다. 물총 모양은 별도의 손 부착점을 따른다.
	for (const auto* clip : {"watergun_att_1", "npc_att_battle_1", "att_battle_1"})
	{
		if (hasClip(clip))
		{
			staged.attackClip = clip;
			break;
		}
	}

	if (staged.runClip.empty())
	{
		staged.runClip = staged.idleClip;
	}

	out = std::move(staged);

	return true;
}

// 호출 위치 · CClientReplication::Apply_PlayerSnapshot
// 워터팡 플레이어의 복제 상태와 마지막 물총 발사 틱을 확인해 NPC 대체 표현의 행동을 갱신한다.
bool CClientReplication::Update_WaterpangNpcPlayer(
	const LostArk::Shared::PLAYER_SNAPSHOT& player, const uint32_t serverTick)
{
	const auto found = m_WaterpangNpcPlayers.find(player.iNetEntityId);

	// 판단 1. m_WaterpangNpcPlayers의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 true를 반환한다.
	if (found == m_WaterpangNpcPlayers.end())
	{
		return true;
	}

	auto& view = found->second;
	const auto npc = view.npc.lock();

	// 판단 2. npc의 멤버 Set_PresentationVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!npc)
	{
		return false;
	}

	const bool visible =
		player.iCurrentHp != 0u && (player.CardMaze.flags & LostArk::Shared::CARD_MAZE_ENTRY_HIDDEN) == 0u;

	npc->Set_PresentationVisible(visible);
	npc->Set_WaterGunArmed(visible && player.isWaterpangArmed);

	if (!npc->Apply_NetworkState(
			{player.fPositionX, player.fPositionY, player.fPositionZ},
			player.fYawDegrees,
			serverTick))
	{
		return false;
	}

	const auto* gun = LostArk::Shared::Find_MaharakaWaterGunSkill(player.iWaterGunSkillId);
	const bool firing = gun && player.iWaterGunCastTick &&
						static_cast<int32_t>(serverTick - player.iWaterGunCastTick) >= 0 &&
						static_cast<int32_t>(serverTick - player.iWaterGunCastTick) <
							static_cast<int32_t>(LostArk::Shared::Get_MaharakaWaterGunTicks(gun->iActionMs));
	const string& clip = firing && !view.attackClip.empty()                                            ? view.attackClip
						 : player.eLocomotionState == LostArk::Shared::PLAYER_LOCOMOTION_STATE::MOVING ? view.runClip
																									   : view.idleClip;
	const bool restart = firing && !view.attackClip.empty() && view.castTick != player.iWaterGunCastTick;

	if (clip != view.currentClip || restart)
	{
		if (!npc->Play_NetworkAction(clip.c_str(), !firing || view.attackClip.empty(), 1.f, .08f))
		{
			return false;
		}

		view.currentClip = clip;
	}

	view.castTick = player.iWaterGunCastTick;

	return true;
}

// 호출 위치 · CClientReplication::Clear_WaterpangNpcPlayers
// 지정 엔티티의 워터팡 NPC 표현을 정리한 뒤 대응 표에서 제거한다.
void CClientReplication::Clear_WaterpangNpcPlayer(const LostArk::Shared::NET_ENTITY_ID id)
{
	const auto found = m_WaterpangNpcPlayers.find(id);

	if (found == m_WaterpangNpcPlayers.end())
	{
		return;
	}

	if (const auto npc = found->second.npc.lock())
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(m_Desc.iLayerLevelIndex, m_Desc.strWorldEntityLayerTag, npc);
	}

	m_WaterpangNpcPlayers.erase(found);
}

void CClientReplication::Clear_WaterpangNpcPlayers()
{
	// 판단 1. 워터팡 NPC 대체 표현이 남아 있는 동안 개별 정리 경로를 호출해 월드 소유 객체와 등록 항목을 함께 해제한다.
	while (!m_WaterpangNpcPlayers.empty())
	{
		Clear_WaterpangNpcPlayer(m_WaterpangNpcPlayers.begin()->first);
	}
}

bool CClientReplication::Apply_Despawn(const LostArk::Shared::S2C_PLAYER_DESPAWNED& despawned)
{
	Clear_BattleItemProtection(despawned.iNetEntityId);
	Clear_WaterpangNpcPlayer(despawned.iNetEntityId);
	Clear_WaterGunSpeed(despawned.iNetEntityId);
	CCombatHUDViewModel::Get().Remove_WorldHealthBar(despawned.iNetEntityId);
	m_PendingPlayerSpawns.erase(despawned.iNetEntityId);
	m_PendingPlayerPresentations.erase(despawned.iNetEntityId);
	m_FailedPlayerSpawnClasses.erase(despawned.iNetEntityId);
	m_PlayerHealth.Erase(despawned.iNetEntityId);
	// 퇴장한 관전 대상의 이전 HP/스킬을 다음 snapshot까지 화면에 재사용하지 않는다.
	std::erase_if(
		m_CameraPlayerSnapshots,
		[&despawned](const auto& player)
		{
			return player.iNetEntityId == despawned.iNetEntityId;
		});
	m_ChatBubblesByNetEntityId.erase(despawned.iNetEntityId);
	m_GuidePromptSequences.erase(despawned.iNetEntityId);
	m_AppliedAvatarByNetEntityId.erase(despawned.iNetEntityId);
	m_FailedAvatarPresentations.erase(despawned.iNetEntityId);
	m_PendingGuideBubbles.erase(despawned.iNetEntityId);

	if (m_GuideState && m_GuideState->iGuideNetEntityId == despawned.iNetEntityId)
	{
		m_GuideState.reset();
	}

	OBJECT_HANDLE handle{};

	// 판단 1. m_Registry.Resolve도 handle를 사용하므로 먼저 Find_Handle의 결과를 확인한다. 이 경우에는 true를 반환한다.
	if (!m_Registry.Find_Handle(despawned.iNetEntityId, handle))
	{
		// 이미 등록이 해제된 ID의 despawn은 처리 완료로 본다.
		return true;
	}

	const shared_ptr<CCharacter> character = m_Registry.Resolve(handle);

	// 판단 2. 레이어에서 캐릭터를 먼저 분리한다. 분리에 실패하면 레지스트리 핸들을 보존한다.
	if (nullptr != character &&
		FAILED(
			CGameInstance::Get()
				.Remove_GameObject_from_Layer(m_Desc.iLayerLevelIndex, m_Desc.strPlayerLayerTag, character)))
	{
		return false;
	}

	if (!m_Registry.Unregister(despawned.iNetEntityId))
	{
		return false;
	}

	if (m_LocalCharacterHandle.iSlotIndex == handle.iSlotIndex &&
		m_LocalCharacterHandle.iGeneration == handle.iGeneration)
	{
		if (nullptr != character)
		{
			CAnimationTargetService::Unbind(character);
		}

		m_LocalCharacterHandle = {};

		if (m_DeferredLocalCharacterClassReplacement.isPending &&
			m_DeferredLocalCharacterClassReplacement.Snapshot.iNetEntityId == despawned.iNetEntityId)
		{
			Clear_DeferredLocalCharacterClassReplacement();
		}
	}

	return true;
}

NS_END

bool Client::CClientReplication::Apply_WorldEntitySpawn(const LostArk::Shared::S2C_WORLD_ENTITY_SPAWNED& spawned)
{
	S2C_WORLD_ENTITY_SPAWNED ownerIdentity{};
	const S2C_WORLD_ENTITY_SPAWNED* owner = nullptr;

	if (INVALID_NET_ENTITY_ID != spawned.iOwnerBossNetEntityId)
	{
		const auto foundOwner = m_WorldEntities.find(spawned.iOwnerBossNetEntityId);

		// 판단 1. m_WorldEntities의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (foundOwner == m_WorldEntities.end())
		{
			m_strPendingPresentationFailure = "Dependent boss arrived before its owner.";
			return false;
		}

		const shared_ptr<CValtan> owningBoss = foundOwner->second.pValtan.lock();
		const bool_t liveKoukuOwner = Is_KoukuSaydonArenaBoss(
										  foundOwner->second.strArchetypeId,
										  foundOwner->second.strEncounterId,
										  foundOwner->second.iOwnerBossNetEntityId) &&
									  !foundOwner->second.pActor.expired() &&
									  spawned.strArchetypeId == foundOwner->second.strArchetypeId;

		if ((!liveKoukuOwner && (nullptr == owningBoss || CValtan::DEAD == owningBoss->Get_State())) ||
			foundOwner->second.bPresentationIsolated)
		{
			m_strPendingPresentationFailure = "Dependent boss has no admitted live owner presentation.";
			return false;
		}

		ownerIdentity.iNetEntityId = foundOwner->first;
		ownerIdentity.iOwnerBossNetEntityId = foundOwner->second.iOwnerBossNetEntityId;
		ownerIdentity.eKind = foundOwner->second.eKind;
		ownerIdentity.strEncounterId = foundOwner->second.strEncounterId;
		ownerIdentity.PinnedDefinitionRevision = foundOwner->second.PinnedDefinitionRevision;
		owner = &ownerIdentity;
	}

	if (!Is_Valid_WorldEntitySpawnOwner(spawned, owner) ||
		(("BOSS_VALTAN_GHOST" == spawned.strArchetypeId && INVALID_NET_ENTITY_ID == spawned.iOwnerBossNetEntityId) ||
		 (INVALID_NET_ENTITY_ID != spawned.iOwnerBossNetEntityId && "BOSS_VALTAN_GHOST" != spawned.strArchetypeId &&
		  !Is_KoukuSaydonDependentArchetype(spawned.strArchetypeId))))
	{
		m_strPendingPresentationFailure = "Invalid dependent boss ownership graph.";
		return false;
	}

	const auto existing = m_WorldEntities.find(spawned.iNetEntityId);

	if (existing != m_WorldEntities.end())
	{
		const bool_t hasLivePresentation =
			(WORLD_ENTITY_KIND::NPC == existing->second.eKind && !existing->second.pActor.expired()) ||
			(WORLD_ENTITY_KIND::MONSTER == existing->second.eKind && !existing->second.pActor.expired()) ||
			(WORLD_ENTITY_KIND::BOSS == existing->second.eKind &&
			 (!existing->second.pValtan.expired() || (Is_KoukuSaydonArenaBoss(
														  existing->second.strArchetypeId,
														  existing->second.strEncounterId,
														  existing->second.iOwnerBossNetEntityId) &&
													  !existing->second.pActor.expired())));

		return hasLivePresentation && existing->second.eKind == spawned.eKind &&
			   existing->second.strArchetypeId == spawned.strArchetypeId &&
			   existing->second.strEncounterId == spawned.strEncounterId &&
			   existing->second.strPlacementId == spawned.strPlacementId &&
			   existing->second.iOwnerBossNetEntityId == spawned.iOwnerBossNetEntityId &&
			   existing->second.fCollisionRadius == spawned.fCollisionRadius &&
			   existing->second.PinnedDefinitionRevision == spawned.PinnedDefinitionRevision;
	}

	if (WORLD_ENTITY_KIND::NPC == spawned.eKind)
	{
		const NPC_ACTOR_ENTRY* actor = CActorCatalog::Find_Npc(spawned.strArchetypeId);
		const wstring_t modelTag = CLoading_Npc::Get_ModelPrototypeTag(spawned.strArchetypeId);

		// 판단 2. actor의 멤버 shaderProfile에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == actor || modelTag.empty() ||
			FAILED(
				CLoading_Npc::Ensure_Prototypes(
					m_Desc.pDevice,
					m_Desc.pContext,
					m_Desc.iPrototypeLevelIndex,
					spawned.strArchetypeId)))
		{
			// NPC 생성 실패를 진단할 수 있도록 배치 ID, 원형과 실패한 준비 단계를 함께 기록한다.
			Write_EffectFailureDiagnostic(
				"npc.presentation.unavailable",
				"placement=" + spawned.strPlacementId + " archetype=" + spawned.strArchetypeId + " reason=" +
					(nullptr == actor ? "no catalog entry: " + CActorCatalog::Get_Status()
					 : modelTag.empty()
						 ? string("no model prototype tag")
						 : string("model prototype preparation failed (model admission, see npc.model.unit)")));
			OutputDebugStringA(("[NpcPresentation] placement " + spawned.strPlacementId + " archetype " +
								spawned.strArchetypeId + " is unavailable (" +
								(nullptr == actor   ? "no catalog entry: " + CActorCatalog::Get_Status()
								 : modelTag.empty() ? string("no model prototype tag")
													: string("model prototype preparation failed")) +
								").\n")
								   .c_str());
			return false;
		}

		CActorObject::ACTOR_DESC desc{};
		desc.iPrototypeLevelIndex = m_Desc.iPrototypeLevelIndex;
		desc.strModelTag = modelTag;
		desc.strShaderTag = actor->shaderProfile == "esther" ? TEXT("Prototype_Component_Shader_VtxEstherNpc")
															 : TEXT("Prototype_Component_Shader_VtxAnimMeshBinary");
		NPC_PLACEMENT_PRESENTATION_ENTRY placementPresentation;
		const bool_t hasPlacementPresentation = CLoading_NpcPlacement::Try_Get_Presentation(
			m_Desc.iPrototypeLevelIndex,
			spawned.strPlacementId,
			placementPresentation);
		const string& resolvedIdle = hasPlacementPresentation && !placementPresentation.strIdleClip.empty()
										 ? placementPresentation.strIdleClip
										 : actor->idleClip;

		desc.pIdleClip = resolvedIdle.c_str();
		// 배치 문서에 지정된 동작만 루트 모션을 억제한다. 배치 없는 에스더 소환은 동작 체인의 이동을 사용한다.
		desc.bSuppressRootMotion = hasPlacementPresentation;
		desc.bInterpolateNetworkTransform = hasPlacementPresentation;
		// 마을 NPC에 한해 자세 갱신 방식을 선택한다. 다른 배우와 로컬·무비 미리보기는 기존 자세·부착 갱신 순서를 유지한다.
		desc.bAllowOffscreenAnimationCulling = !spawned.strPlacementId.empty() && actor->shaderProfile != "esther";
		desc.vPosition = float3_t(spawned.fPositionX, spawned.fPositionY, spawned.fPositionZ);
		desc.fYawDegree = spawned.fYawDegrees;
		desc.fCollisionRadius = spawned.fCollisionRadius;

		if (actor->shaderProfile == "esther")
		{
			desc.fOutlineWidth = CEstherSummon::ESTHER_OUTLINE_WIDTH;
		}

		shared_ptr<CGameObject> gameObject;

		if (FAILED(
				CGameInstance::Get().Add_GameObject_to_Layer(
					m_Desc.iPrototypeLevelIndex,
					CLoading_Npc::Get_ObjectPrototypeTag(spawned.strArchetypeId),
					m_Desc.iLayerLevelIndex,
					m_Desc.strWorldEntityLayerTag,
					&desc,
					&gameObject)))
		{
			Write_EffectFailureDiagnostic(
				"npc.presentation.unavailable",
				"placement=" + spawned.strPlacementId + " archetype=" + spawned.strArchetypeId +
					" reason=object creation failed");
			return false;
		}

		// catalog 역할과 실제 Clone 타입을 함께 확인한다. 다른 원형이면 아래 공통 rollback을 사용한다.
		shared_ptr<CActorObject> npc;

		if (actor->shaderProfile == "esther")
		{
			npc = std::dynamic_pointer_cast<CEstherSummon>(gameObject);
		}
		else
		{
			npc = std::dynamic_pointer_cast<CNpc>(gameObject);
		}

		if (nullptr == npc || !npc->Apply_NetworkState(desc.vPosition, spawned.fYawDegrees))
		{
			Write_EffectFailureDiagnostic(
				"npc.presentation.unavailable",
				"placement=" + spawned.strPlacementId + " archetype=" + spawned.strArchetypeId +
					" reason=network state apply failed");
			CGameInstance::Get().Remove_GameObject_from_Layer(
				m_Desc.iLayerLevelIndex,
				m_Desc.strWorldEntityLayerTag,
				gameObject);
			return false;
		}

		WORLD_ENTITY_PRESENTATION presentation{};
		presentation.eKind = spawned.eKind;
		presentation.strPlacementId = spawned.strPlacementId;
		presentation.strArchetypeId = spawned.strArchetypeId;
		presentation.strEncounterId = spawned.strEncounterId;
		presentation.strCurrentClip = resolvedIdle;
		presentation.strResolvedIdleClip = resolvedIdle;
		presentation.NpcPresentation = std::move(placementPresentation);
		presentation.fCollisionRadius = spawned.fCollisionRadius;
		presentation.PinnedDefinitionRevision = spawned.PinnedDefinitionRevision;
#ifdef _DEBUG
		if (const auto summon = std::dynamic_pointer_cast<CEstherSummon>(npc))
		{
			summon->Set_SkillHitAreaDebugVisible(m_CombatDebugVisibility.bPlayerSkillHitGeometry);
		}
#endif
		presentation.pActor = npc;

		// 베른 항구 선원 중 실제로 몸체를 생성한 배치 ID를 기록한다.
		if (0 == spawned.strArchetypeId.rfind("NPC_SHIP_", 0))
		{
			Write_EffectFailureDiagnostic(
				"npc.ship.spawned",
				"placement=" + spawned.strPlacementId + " archetype=" + spawned.strArchetypeId +
					" pos=" + std::to_string(spawned.fPositionX) + "," + std::to_string(spawned.fPositionY) + "," +
					std::to_string(spawned.fPositionZ) + " idleClip=" + resolvedIdle);
		}

		// 행동 도중 생성되는 에스더 소환은 첫 화면부터 해당 동작을 보여 준다. 다음 스냅샷까지 기다리면 대기 자세가 먼저 보인다.
		const auto spawnActionClip = actor->actionClips.find(spawned.strActionId);

		if (spawnActionClip != actor->actionClips.end() &&
			npc->Set_Animation(spawnActionClip->second.front().c_str(), false))
		{
			presentation.strActiveActionId = spawned.strActionId;
			presentation.iActionClipIndex = 0u;
			presentation.strCurrentClip = spawnActionClip->second.front();

			if (const shared_ptr<Engine::CModel> model = npc->Get_Model())
			{
				model->Play_Animation(0.f);
			}

			CCombatHUDViewModel::Get().Apply_EstherCutinAction(spawned.strArchetypeId);
		}
		else if (hasPlacementPresentation)
		{
			const NPC_ACTION_PLAYBACK_REQUEST request = CNpcActionPresentationRuntime::Resolve_Playback(
				spawned.strActionId,
				presentation.strResolvedIdleClip,
				presentation.NpcPresentation,
				nullptr);

			CNpcActionPresentationRuntime::Apply_Playback(
				request,
				presentation.strResolvedIdleClip,
				[&npc](const NPC_ACTION_PLAYBACK_REQUEST& playback)
				{
					return npc->Play_NetworkAction(
						playback.strClipName.c_str(),
						playback.isLoop,
						playback.fPlaybackRate,
						playback.fBlendSeconds);
				},
				[&npc](const f32_t blendSeconds)
				{
					return npc->Play_DefaultIdle(blendSeconds);
				},
				presentation.strCurrentClip);
		}

		const auto [iter, inserted] = m_WorldEntities.emplace(spawned.iNetEntityId, std::move(presentation));
		(void)iter;

		if (!inserted)
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				m_Desc.iLayerLevelIndex,
				m_Desc.strWorldEntityLayerTag,
				npc);
		}

		return inserted;
	}

	if (WORLD_ENTITY_KIND::MONSTER == spawned.eKind)
	{
		const MONSTER_ACTOR_ENTRY* actor = CActorCatalog::Find_Monster(spawned.strArchetypeId);

		if (nullptr == actor || actor->runtimeStatus != "supported" ||
			FAILED(
				CLoading_Monster::Ensure_Prototypes(
					m_Desc.pDevice,
					m_Desc.pContext,
					m_Desc.iPrototypeLevelIndex,
					spawned.strArchetypeId)))
		{
			return false;
		}

		const wstring modelTag = CLoading_Monster::Get_ModelPrototypeTag(spawned.strArchetypeId);
		CActorObject::ACTOR_DESC desc{};
		desc.iPrototypeLevelIndex = m_Desc.iPrototypeLevelIndex;
		desc.strModelTag = modelTag;
		desc.strShaderTag = TEXT("Prototype_Component_Shader_VtxAnimMeshBinary");
		desc.pIdleClip = actor->presentationClips.idle.c_str();
		desc.bSuppressRootMotion = true;
		desc.bInterpolateNetworkTransform = true;
		desc.vPosition = float3_t(spawned.fPositionX, spawned.fPositionY, spawned.fPositionZ);
		desc.fYawDegree = spawned.fYawDegrees;
		desc.fCollisionRadius = spawned.fCollisionRadius;

		shared_ptr<CGameObject> gameObject;

		if (FAILED(
				CGameInstance::Get().Add_GameObject_to_Layer(
					m_Desc.iPrototypeLevelIndex,
					CLoading_Monster::Get_GameObjectPrototypeTag(),
					m_Desc.iLayerLevelIndex,
					m_Desc.strWorldEntityLayerTag,
					&desc,
					&gameObject)))
		{
			return false;
		}

		const shared_ptr<CMonster> monster = std::dynamic_pointer_cast<CMonster>(gameObject);

		if (nullptr == monster || !monster->Apply_NetworkState(desc.vPosition, spawned.fYawDegrees))
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				m_Desc.iLayerLevelIndex,
				m_Desc.strWorldEntityLayerTag,
				gameObject);
			return false;
		}

		WORLD_ENTITY_PRESENTATION presentation{};
		presentation.eKind = spawned.eKind;
		presentation.strPlacementId = spawned.strPlacementId;
		presentation.strArchetypeId = spawned.strArchetypeId;
		presentation.strEncounterId = spawned.strEncounterId;
		presentation.strCurrentClip = actor->presentationClips.idle;
		presentation.fCollisionRadius = spawned.fCollisionRadius;
		presentation.PinnedDefinitionRevision = spawned.PinnedDefinitionRevision;
		presentation.pActor = monster;

		const auto [iter, inserted] = m_WorldEntities.emplace(spawned.iNetEntityId, std::move(presentation));
		(void)iter;

		if (!inserted)
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				m_Desc.iLayerLevelIndex,
				m_Desc.strWorldEntityLayerTag,
				monster);
		}

		return inserted;
	}

	const BOSS_ACTOR_ENTRY* pBoss = CActorCatalog::Find_Boss(spawned.strArchetypeId);

	if (spawned.eKind == WORLD_ENTITY_KIND::BOSS && nullptr != pBoss &&
		Is_KoukuSaydonArenaBoss(spawned.strArchetypeId, spawned.strEncounterId, spawned.iOwnerBossNetEntityId))
	{
		const wstring modelTag = CLoading_BossKoukuSaydon::Get_ModelPrototypeTag(spawned.strArchetypeId);

		if (modelTag.empty() || FAILED(
									CLoading_BossKoukuSaydon::Ensure_Prototypes(
										m_Desc.pDevice,
										m_Desc.pContext,
										m_Desc.iPrototypeLevelIndex,
										spawned.strArchetypeId)))
		{
			m_strPendingPresentationFailure =
				"KoukuSaydon boss model admission failed: " + CLoading_BossKoukuSaydon::Get_Status();
			return false;
		}

		CActorObject::ACTOR_DESC desc{};
		desc.iPrototypeLevelIndex = m_Desc.iPrototypeLevelIndex;
		desc.strModelTag = modelTag;
		desc.strShaderTag = TEXT("Prototype_Component_Shader_VtxAnimMeshBinary");
		desc.pIdleClip = pBoss->presentationClips.idle.c_str();
		desc.bSuppressRootMotion = true;
		desc.bInterpolateNetworkTransform = true;
		desc.vPosition = float3_t(spawned.fPositionX, spawned.fPositionY, spawned.fPositionZ);
		desc.fYawDegree = spawned.fYawDegrees;
		desc.fCollisionRadius = spawned.fCollisionRadius;
		desc.strEffectV2BindingOwner = std::filesystem::path(pBoss->bodyModel).stem().string();

		// 몸체와 함께 승인한 무기 원형을 소켓 본의 기준 자세에 부착한다.
		const wstring weaponTag = CLoading_BossKoukuSaydon::Get_WeaponModelPrototypeTag(spawned.strArchetypeId);

		if (!weaponTag.empty())
		{
			desc.strWeaponModelTag = weaponTag;
			desc.pWeaponSocketBone = CLoading_BossKoukuSaydon::Get_WeaponSocketBone();
		}

		shared_ptr<CGameObject> gameObject;

		if (FAILED(
				CGameInstance::Get().Add_GameObject_to_Layer(
					m_Desc.iPrototypeLevelIndex,
					CLoading_BossKoukuSaydon::Get_GameObjectPrototypeTag(),
					m_Desc.iLayerLevelIndex,
					m_Desc.strWorldEntityLayerTag,
					&desc,
					&gameObject)))
		{
			return false;
		}

		const shared_ptr<CKoukuSaydon> boss = std::dynamic_pointer_cast<CKoukuSaydon>(gameObject);

		if (nullptr == boss || !boss->Apply_NetworkState(desc.vPosition, spawned.fYawDegrees))
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				m_Desc.iLayerLevelIndex,
				m_Desc.strWorldEntityLayerTag,
				gameObject);
			return false;
		}

		WORLD_ENTITY_PRESENTATION presentation{};
		presentation.eKind = spawned.eKind;
		presentation.strPlacementId = spawned.strPlacementId;
		presentation.strArchetypeId = spawned.strArchetypeId;
		presentation.strEncounterId = spawned.strEncounterId;
		presentation.strCurrentClip = pBoss->presentationClips.idle;
		presentation.strResolvedIdleClip = pBoss->presentationClips.idle;
		presentation.iOwnerBossNetEntityId = spawned.iOwnerBossNetEntityId;
		presentation.fCollisionRadius = spawned.fCollisionRadius;
		presentation.PinnedDefinitionRevision = spawned.PinnedDefinitionRevision;
		boss->Set_CombatColliderDebugVisible(m_CombatDebugVisibility.bBossBodyCollider);
		presentation.pActor = boss;

		const auto [insertedAt, inserted] = m_WorldEntities.emplace(spawned.iNetEntityId, std::move(presentation));
		(void)insertedAt;

		if (!inserted)
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				m_Desc.iLayerLevelIndex,
				m_Desc.strWorldEntityLayerTag,
				boss);
		}

		return inserted;
	}

	if (spawned.eKind != WORLD_ENTITY_KIND::BOSS || nullptr == pBoss ||
		pBoss->clientPresentationId != "boss.valtan.client.v1")
	{
		return false;
	}

	const bool_t isPooledGhost = "BOSS_VALTAN_GHOST" == spawned.strArchetypeId &&
								 LostArk::Shared::INVALID_NET_ENTITY_ID != spawned.iOwnerBossNetEntityId;
	const bool_t bHoldPortalRunnerBodyHiddenUntilPatternSnapshot =
		isPooledGhost && "valtan.ghost.portal-once.active" == spawned.strActionId;

	// 판단 3. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if ((isPooledGhost && !CLoading_BossValtan::Is_Ready(m_Desc.iPrototypeLevelIndex, spawned.strArchetypeId)) ||
		(!isPooledGhost && FAILED(
							   CLoading_BossValtan::Ensure_Prototypes(
								   m_Desc.pDevice,
								   m_Desc.pContext,
								   m_Desc.iPrototypeLevelIndex,
								   spawned.strArchetypeId))))
	{
		m_strPendingPresentationFailure = "Boss model admission failed: " + spawned.strArchetypeId;
		return false;
	}

	Client::VALTAN_PRESENTATION_GENERATION_RECEIPT PresentationReceipt;
	string ReceiptStatus;
	const bool_t hasExactReceipt = CNetworkManager::Get().Try_Get_ValtanPresentationGenerationReceipt(
		spawned.PinnedDefinitionRevision,
		PresentationReceipt,
		ReceiptStatus);

	if (isPooledGhost && !hasExactReceipt)
	{
		m_strPendingPresentationFailure = "Replicated ghost has no exact presentation pool receipt: " + ReceiptStatus;
		return false;
	}

	CValtan::VALTAN_DESC desc{};
	desc.iPrototypeLevelIndex = m_Desc.iPrototypeLevelIndex;
	desc.vPosition = float3_t(spawned.fPositionX, spawned.fPositionY, spawned.fPositionZ);
	desc.fScale = pBoss->presentationScale;
	desc.isServerAuthoritative = true;
	desc.strArchetypeId = spawned.strArchetypeId;
	desc.iOwnerBossNetEntityId = spawned.iOwnerBossNetEntityId;
	desc.fCollisionRadius = spawned.fCollisionRadius;
	shared_ptr<CGameObject> gameObject;
	shared_ptr<CValtan> valtan;

	if (isPooledGhost)
	{
		valtan = Checkout_ValtanGhostPresentation(
			spawned.iOwnerBossNetEntityId,
			spawned.fCollisionRadius,
			spawned.PinnedDefinitionRevision,
			PresentationReceipt,
			desc.vPosition,
			spawned.fYawDegrees,
			bHoldPortalRunnerBodyHiddenUntilPatternSnapshot);
		gameObject = valtan;

		// 판단 4. valtan의 멤버 Apply_NetworkState에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == valtan)
		{
			m_strPendingPresentationFailure =
				"Replicated Valtan ghost has no dormant pool slot for its exact presentation generation.";
			return false;
		}
	}
	else if (
		FAILED(
			CGameInstance::Get().Add_GameObject_to_Layer(
				m_Desc.iPrototypeLevelIndex,
				TEXT("Prototype_GameObject_Valtan"),
				m_Desc.iLayerLevelIndex,
				m_Desc.strWorldEntityLayerTag,
				&desc,
				&gameObject)))
	{
		return false;
	}

	if (!isPooledGhost)
	{
		valtan = std::dynamic_pointer_cast<CValtan>(gameObject);
	}

	if (nullptr == valtan || !valtan->Apply_NetworkState(
								 desc.vPosition,
								 spawned.fYawDegrees,
								 WORLD_ENTITY_ACTION::IDLE,
								 {},
								 {},
								 0u,
								 0u,
								 0u,
								 0u,
								 {},
								 {}))
	{
		if (isPooledGhost)
		{
			(void)Checkin_ValtanGhostPresentation(valtan);
		}
		else
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				m_Desc.iLayerLevelIndex,
				m_Desc.strWorldEntityLayerTag,
				gameObject);
		}

		return false;
	}

	WORLD_ENTITY_PRESENTATION presentation{};
	presentation.eKind = spawned.eKind;
	presentation.strPlacementId = spawned.strPlacementId;
	presentation.strArchetypeId = spawned.strArchetypeId;
	presentation.strEncounterId = spawned.strEncounterId;
	presentation.fCollisionRadius = spawned.fCollisionRadius;
	presentation.PinnedDefinitionRevision = spawned.PinnedDefinitionRevision;
	presentation.pValtan = valtan;
	presentation.iOwnerBossNetEntityId = spawned.iOwnerBossNetEntityId;
	presentation.bUsesValtanGhostPool = isPooledGhost;

	const bool_t isPrimaryValtan = "BOSS_VALTAN" == spawned.strArchetypeId &&
								   LostArk::Shared::INVALID_NET_ENTITY_ID == spawned.iOwnerBossNetEntityId;
	string JoinedReloadStatus;
	string CombatObjectSoundReloadStatus;
	const bool_t entryReceiptRecoveryPending =
		!hasExactReceipt &&
		CNetworkManager::Get().Get_GameplayRevisionState().hasPendingEntryPresentationBaselineRecovery;

	const bool_t joinedReloaded = isPooledGhost || (hasExactReceipt && valtan->Reload_PatternPresentationAuthoring(
																		   spawned.PinnedDefinitionRevision,
																		   PresentationReceipt,
																		   JoinedReloadStatus));

	if (isPooledGhost)
	{
		JoinedReloadStatus = "Checked out an exact-revision dormant Valtan ghost presentation.";
	}

	const bool_t combatObjectSoundReloaded = joinedReloaded;
	CombatObjectSoundReloadStatus =
		joinedReloaded ? JoinedReloadStatus : (hasExactReceipt ? JoinedReloadStatus : ReceiptStatus);

	if (joinedReloaded)
	{
		presentation.AdmittedPresentationRevision = spawned.PinnedDefinitionRevision;
	}
	else
	{
		if (!entryReceiptRecoveryPending)
		{
			presentation.RejectedPresentationRevision = spawned.PinnedDefinitionRevision;
		}

		presentation.bPresentationIsolated = true;
	}
#ifdef _DEBUG
	valtan->Set_CombatDebugVisibility(
		m_CombatDebugVisibility.bBossBodyCollider,
		m_CombatDebugVisibility.bBossPatternHitPulse,
		m_CombatDebugVisibility.bBossStageGeometry,
		m_CombatDebugVisibility.bCounterProxy);
#endif
	if (!isPrimaryValtan && !joinedReloaded)
	{
		m_strPendingPresentationFailure = "Replicated Valtan presentation rejected its exact generation receipt: " +
										  (hasExactReceipt ? JoinedReloadStatus : ReceiptStatus);

		if (isPooledGhost)
		{
			(void)Checkin_ValtanGhostPresentation(valtan);
		}
		else
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				m_Desc.iLayerLevelIndex,
				m_Desc.strWorldEntityLayerTag,
				valtan);
		}

		return false;
	}

	const auto [iter, inserted] = m_WorldEntities.emplace(spawned.iNetEntityId, std::move(presentation));
	(void)iter;

	if (!inserted)
	{
		if (isPooledGhost)
		{
			(void)Checkin_ValtanGhostPresentation(valtan);
		}
		else
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				m_Desc.iLayerLevelIndex,
				m_Desc.strWorldEntityLayerTag,
				valtan);
		}
	}
	else if (isPrimaryValtan)
	{
		if (joinedReloaded)
		{
			m_PrimaryValtanJoinedPresentationFreshness.Admit(spawned.PinnedDefinitionRevision, JoinedReloadStatus);
		}
		else
		{
			const string Diagnostic =
				(entryReceiptRecoveryPending
					 ? "Primary replicated Valtan spawn is waiting to recover the saved joined presentation cache: "
					 : "Primary replicated Valtan spawn could not admit the joined presentation cache: ") +
				(hasExactReceipt ? JoinedReloadStatus : ReceiptStatus);

			if (!entryReceiptRecoveryPending)
			{
				m_PrimaryValtanJoinedPresentationFreshness.Reject(Diagnostic);
			}

			m_strPendingPresentationFailure = Diagnostic;
		}

		if (combatObjectSoundReloaded)
		{
			m_PrimaryValtanCombatObjectSoundFreshness.Admit(
				spawned.PinnedDefinitionRevision,
				CombatObjectSoundReloadStatus);
		}
		else
		{
			const string Diagnostic =
				(entryReceiptRecoveryPending
					 ? "Primary replicated Valtan spawn is waiting to recover the saved combat-object Sound cache: "
					 : "Primary replicated Valtan spawn could not admit the combat-object Sound cache: ") +
				CombatObjectSoundReloadStatus;

			if (!entryReceiptRecoveryPending)
			{
				m_PrimaryValtanCombatObjectSoundFreshness.Reject(Diagnostic);
			}

			if (!m_strPendingPresentationFailure.empty())
			{
				m_strPendingPresentationFailure += " ";
			}

			m_strPendingPresentationFailure += Diagnostic;
		}

		if (joinedReloaded)
		{
			string PoolStatus;

			if (!Prepare_ValtanGhostPresentationPool(
					spawned.iNetEntityId,
					spawned.fCollisionRadius,
					spawned.PinnedDefinitionRevision,
					PresentationReceipt,
					valtan,
					PoolStatus))
			{
				if (!m_strPendingPresentationFailure.empty())
				{
					m_strPendingPresentationFailure += " ";
				}

				m_strPendingPresentationFailure += "Ghost presentation pool preparation failed: " + PoolStatus;
			}
		}
	}

	return inserted;
}

NS_BEGIN(Client)

// 호출 위치 · CClientReplication::Apply_WorldEntityDespawn
void CClientReplication::Remove_DependentBossPresentations(
	const LostArk::Shared::NET_ENTITY_ID ownerBossNetEntityId)
{
	vector<LostArk::Shared::NET_ENTITY_ID> children;

	for (const auto& [entityId, presentation] : m_WorldEntities)
	{
		if (presentation.iOwnerBossNetEntityId == ownerBossNetEntityId)
		{
			children.push_back(entityId);
		}
	}

	// 판단 1. 생성 계약은 소유 관계 한 단계만 허용한다. 순회 중인 맵에서 엔트리를 지우기 전에 종속 객체 ID를 먼저 모은다.
	for (const LostArk::Shared::NET_ENTITY_ID child : children)
	{
		LostArk::Shared::S2C_WORLD_ENTITY_DESPAWNED despawned{};
		despawned.iNetEntityId = child;
		Apply_WorldEntityDespawn(despawned);
	}
}

bool CClientReplication::Apply_WorldEntityDespawn(const LostArk::Shared::S2C_WORLD_ENTITY_DESPAWNED& despawned)
{
	using LostArk::Shared::WORLD_ENTITY_DESPAWN_REASON;

	if (LostArk::Shared::INVALID_NET_ENTITY_ID == despawned.iNetEntityId ||
		(despawned.eReason != WORLD_ENTITY_DESPAWN_REASON::REMOVED &&
		 despawned.eReason != WORLD_ENTITY_DESPAWN_REASON::DEAD))
	{
		return false;
	}

	CCombatHUDViewModel::Get().Remove_WorldHealthBar(despawned.iNetEntityId);

	const auto iter = m_WorldEntities.find(despawned.iNetEntityId);

	if (m_WorldEntities.end() == iter)
	{
		return true;
	}

	// 판단 1. 보스 사망 틱에는 서버가 본체를 뺀 뒤 스냅샷을 만들 수 있다. DEAD despawn에서 원본 보스의 사망을 먼저 기록해 마지막 스냅샷 유무와 무관하게 레이드를 마친다.
	if (WORLD_ENTITY_DESPAWN_REASON::DEAD == despawned.eReason &&
		LostArk::Shared::WORLD_ENTITY_KIND::BOSS == iter->second.eKind &&
		LostArk::Shared::INVALID_NET_ENTITY_ID == iter->second.iOwnerBossNetEntityId)
	{
		CCombatHUDViewModel::Get().Set_BossDeadRaw(true);
	}

	Remove_DependentBossPresentations(despawned.iNetEntityId);

	const bool_t bPrimaryValtanDespawn = LostArk::Shared::WORLD_ENTITY_KIND::BOSS == iter->second.eKind &&
										 "BOSS_VALTAN" == iter->second.strArchetypeId &&
										 LostArk::Shared::INVALID_NET_ENTITY_ID == iter->second.iOwnerBossNetEntityId;

	if (bPrimaryValtanDespawn)
	{
		Clear_ValtanGhostPresentationPool();
	}

	COMBAT_OBJECT_PRESENTATION_SINK combatObjectSink{*this};
	const size_t removedCombatObjects =
		m_CombatObjectProjectionRuntime.Remove_Source(despawned.iNetEntityId, combatObjectSink);

	if (0u != removedCombatObjects)
	{
		m_strPendingPresentationFailure = "Combat-object owner despawned before reliable object cleanup.";
	}

	if (const shared_ptr<CActorObject> npc = iter->second.pActor.lock())
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(m_Desc.iLayerLevelIndex, m_Desc.strWorldEntityLayerTag, npc);
	}

	if (LostArk::Shared::WORLD_ENTITY_KIND::BOSS == iter->second.eKind &&
		LostArk::Shared::INVALID_NET_ENTITY_ID == iter->second.iOwnerBossNetEntityId &&
		Is_KoukuSaydonArenaBoss(
			iter->second.strArchetypeId,
			iter->second.strEncounterId,
			iter->second.iOwnerBossNetEntityId))
	{
		// 삭제된 보스는 다음 스냅샷의 Apply_Boss에 들어오지 않으므로 여기서 해당 보스의 게이지를 내린다.
		CCombatHUDViewModel::Get().Clear_BossIfArchetype(iter->second.strArchetypeId);
	}

	// 판단 2. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
	if (const shared_ptr<CValtan> valtan = iter->second.pValtan.lock())
	{
		if (iter->second.bUsesValtanGhostPool)
		{
			if (!Checkin_ValtanGhostPresentation(valtan))
			{
				m_strPendingPresentationFailure =
					"Replicated Valtan ghost could not return to its dormant presentation slot.";
				return false;
			}
		}
		else if (
			!iter->second.bPresentationIsolated && WORLD_ENTITY_DESPAWN_REASON::DEAD == despawned.eReason &&
			valtan->Begin_NetworkDeathPresentation())
		{
			// 마지막 DEAD 스냅샷을 받기 전에도 신뢰성 있는 despawn으로 사망 재생을 시작한다. 레지스트리 제거 후의 재통지는 재생을 다시 시작하지 않는다.
			m_DeathPresentations.emplace_back(valtan);
		}
		else
		{
			CEffectPresentationService::Stop_BossOwner(valtan);
			CGameInstance::Get().Remove_GameObject_from_Layer(
				m_Desc.iLayerLevelIndex,
				m_Desc.strWorldEntityLayerTag,
				valtan);
		}
	}

	if (m_ValtanPresentationState.isValid && m_ValtanPresentationState.iNetEntityId == despawned.iNetEntityId)
	{
		m_ValtanPresentationState = {};
		CCombatHUDViewModel::Get().Clear_Boss();
	}

	if (m_Desc.onWorldEntityDespawned && LostArk::Shared::INVALID_NET_ENTITY_ID == iter->second.iOwnerBossNetEntityId)
	{
		m_Desc.onWorldEntityDespawned(iter->second.strPlacementId, iter->second.strArchetypeId);
	}

	m_WorldEntities.erase(iter);

	// 재로딩 거절은 despawn 뒤에도 유효하다. 새 월드로 초기화되거나 주 보스 생성이 게시 자료 갱신에 성공할 때까지 Complete Play 차단을 유지한다.
	return true;
}

bool CClientReplication::Apply_CombatObjectSpawn(const LostArk::Shared::S2C_COMBAT_OBJECT_SPAWNED& spawned)
{
	if (Is_BattleItemProjectile(spawned.strCombatObjectArchetypeId) ||
		Is_MaharakaWaterGunProjectile(spawned.strCombatObjectArchetypeId))
	{
		if (Is_MaharakaWaterGunProjectile(spawned.strCombatObjectArchetypeId) &&
			m_Desc.iLayerLevelIndex != ETOUI(LEVEL::MAHARAKA))
		{
			return false;
		}

		if (spawned.strClientVisualId != spawned.strCombatObjectArchetypeId ||
			(!m_Registry.Find_Record(spawned.iSourceNetEntityId) &&
			 !m_PendingPlayerSpawns.contains(spawned.iSourceNetEntityId)))
		{
			return false;
		}

		COMBAT_OBJECT_PRESENTATION_SINK sink{*this};

		return m_CombatObjectProjectionRuntime.Apply_Spawn(spawned, sink, m_strPendingPresentationFailure);
	}

	const auto source = m_WorldEntities.find(spawned.iSourceNetEntityId);

	// 판단 1. m_WorldEntities의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (source == m_WorldEntities.end() || WORLD_ENTITY_KIND::BOSS != source->second.eKind ||
		(source->second.pValtan.expired() &&
		 !(source->second.strArchetypeId.starts_with("BOSS_KOUKUSAYDON_") && !source->second.pActor.expired())))
	{
		return false;
	}

	const bool targetedKouku =
		source->second.strArchetypeId.starts_with("BOSS_KOUKUSAYDON_") &&
		CKoukuSaydonPresentationPlayer::Is_TargetedCombatObjectArchetype(spawned.strCombatObjectArchetypeId);

	// 판단 2. 전투 객체 표시에는 게시된 visual ID를 사용한다. 소유자나 리소스를 준비 중인 경우를 위해 논리 기록은 재시도 경로에 남긴다.
	if (!source->second.bPresentationIsolated && !targetedKouku &&
		nullptr == CActorCatalog::Find_BossCombatObjectVisual(
					   source->second.strArchetypeId,
					   spawned.strCombatObjectArchetypeId,
					   spawned.strClientVisualId))
	{
		return false;
	}

	if (!source->second.strArchetypeId.starts_with("BOSS_KOUKUSAYDON_") &&
		source->second.PinnedDefinitionRevision != spawned.PinnedDefinitionRevision)
	{
		m_strPendingPresentationFailure = "Combat-object spawn revision does not match its boss occurrence.";
		return false;
	}

	COMBAT_OBJECT_PRESENTATION_SINK sink{*this};
	string status;

	if (!m_CombatObjectProjectionRuntime.Apply_Spawn(spawned, sink, status))
	{
		m_strPendingPresentationFailure = std::move(status);
		return false;
	}

	const COMBAT_OBJECT_PROJECTION_RECORD* record = m_CombatObjectProjectionRuntime.Find(spawned.iCombatObjectId);

	if (nullptr != record && !record->PresentationHandle.Is_Valid())
	{
		m_strPendingPresentationFailure = std::move(status);
	}

	return true;
}

bool CClientReplication::Apply_CombatObjectPresentationEvent(
	const LostArk::Shared::S2C_COMBAT_OBJECT_PRESENTATION_EVENT& event)
{
	if (LostArk::Shared::Is_MaharakaWaterGunProjectile(event.strCombatObjectArchetypeId))
	{
		return Apply_WaterGunImpact(event);
	}

	if (Is_BattleItemProjectile(event.strCombatObjectArchetypeId))
	{
		return Apply_BattleItemImpact(event);
	}

	const auto source = m_WorldEntities.find(event.iSourceNetEntityId);

	// 판단 1. m_WorldEntities의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (source == m_WorldEntities.end() || LostArk::Shared::WORLD_ENTITY_KIND::BOSS != source->second.eKind)
	{
		m_strPendingPresentationFailure = "Combat-object presentation event has no live boss owner.";
		return false;
	}

	if (source->second.bPresentationIsolated)
	{
		return true;
	}

	if (!source->second.strArchetypeId.starts_with("BOSS_KOUKUSAYDON_") &&
		source->second.PinnedDefinitionRevision != event.PinnedDefinitionRevision)
	{
		m_strPendingPresentationFailure =
			"Combat-object presentation event revision does not match its boss occurrence.";
		return false;
	}

	if (source->second.strArchetypeId.starts_with("BOSS_KOUKUSAYDON_"))
	{
		const auto* record = m_CombatObjectProjectionRuntime.Find(event.iCombatObjectId);

		if (event.strCombatObjectArchetypeId == "combatobject.kouku.pursuit")
		{
			// 판단 2. record의 멤버 iSourceNetEntityId에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (source->second.pActor.expired() || !record || !m_pTargetedCombatPresentationPlayer ||
				record->iSourceNetEntityId != event.iSourceNetEntityId ||
				record->strCombatObjectArchetypeId != event.strCombatObjectArchetypeId ||
				record->Snapshot.PinnedDefinitionRevision != event.PinnedDefinitionRevision)
			{
				m_strPendingPresentationFailure = "Pursuit contact has no matching replicated occurrence.";
				return false;
			}

			if (event.strHitId == "combatpresentation.kouku.pursuit.started")
			{
				// 판단 3. event.fPositionX가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
				if (event.eKind != LostArk::Shared::COMBAT_OBJECT_PRESENTATION_EVENT_KIND::HIT_PULSE ||
					event.iRepeatIndex != 0u || !event.iEventSequence || !event.iServerTick ||
					!std::isfinite(event.fPositionX) || !std::isfinite(event.fPositionY) ||
					!std::isfinite(event.fPositionZ) || !std::isfinite(event.fYawDegrees))
				{
					m_strPendingPresentationFailure = "Pursuit lifecycle marker has an invalid kind, clock or pose.";
					return false;
				}

				// 카드 표시는 이미 승인된 표현 객체가 소유한다. 이 표식에서는 접촉 이펙트를 추가하지 않는다.
				return true;
			}

			return m_pTargetedCombatPresentationPlayer->Play_TargetedCombatContact(
				event,
				m_strPendingPresentationFailure);
		}

		// 실패 조건 1. 수신한 수명주기 표식은 여전히 살아 있는 원본 표현과 대응해야 한다.
		// 실패 조건 2. 쿠크 재생기가 그 표식을 현재 이벤트로 받을 수 있는지 확인하고 실패 원인을 기록한다.
		if (source->second.pActor.expired() || !record || record->iSourceNetEntityId != event.iSourceNetEntityId ||
			record->Snapshot.PinnedDefinitionRevision != event.PinnedDefinitionRevision ||
			event.strCombatObjectArchetypeId != record->strCombatObjectArchetypeId ||
			event.eKind != LostArk::Shared::COMBAT_OBJECT_PRESENTATION_EVENT_KIND::HIT_PULSE ||
			event.iRepeatIndex != 0u ||
			!(CKoukuSaydonPresentationPlayer::Is_TargetedCombatObjectArchetype(record->strCombatObjectArchetypeId)
				  ? event.strHitId == "combatpresentation.kouku.showtime.started"
				  : (record->strCombatObjectArchetypeId == "combatobject.kouku.albion.bluecircle" &&
					 record->strClientVisualId == "combatvisual.kouku.albion.bluecircle" &&
					 event.strHitId == "combatpresentation.kouku.albion.started")))
		{
			m_strPendingPresentationFailure = "Kouku combat-object lifecycle marker has no matching live occurrence.";
			return false;
		}

		// 이 그룹이 전조와 충돌 시각을 이미 재생하므로 같은 표식으로 중복 재생하지 않는다.
		return true;
	}

	const shared_ptr<CValtan> boss = source->second.pValtan.lock();

	// 판단 4. boss의 멤버 Apply_CombatObjectPresentationEvent에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == boss)
	{
		m_strPendingPresentationFailure = "Combat-object presentation event boss projection expired.";
		return false;
	}

	const auto* record = m_CombatObjectProjectionRuntime.Find(event.iCombatObjectId);
	const BOSS_COMBAT_OBJECT_VISUAL_ENTRY* visual = nullptr;

	if (record)
	{
		if (record->iSourceNetEntityId != event.iSourceNetEntityId ||
			record->strCombatObjectArchetypeId != event.strCombatObjectArchetypeId ||
			record->Snapshot.PinnedDefinitionRevision != event.PinnedDefinitionRevision)
		{
			m_strPendingPresentationFailure = "Combat-object event does not match its live occurrence.";
			return false;
		}

		visual = CActorCatalog::Find_BossCombatObjectVisual(
			source->second.strArchetypeId,
			record->strCombatObjectArchetypeId,
			record->strClientVisualId);
	}

	string status;
	bool_t visualCommitted = false;
	const bool_t applied = boss->Apply_CombatObjectPresentationEvent(event, status, &visualCommitted);

	if (visualCommitted && visual &&
		((visual->stopActiveOnHit && event.strHitId != visual->armedPresentationEventId) ||
		 (visual->stopActiveOnArmed && event.strHitId == visual->armedPresentationEventId)))
	{
		COMBAT_OBJECT_PRESENTATION_SINK sink{*this};

		m_CombatObjectProjectionRuntime.Complete_Presentation(event.iCombatObjectId, sink);
	}

	if (!applied)
	{
		m_strPendingPresentationFailure = std::move(status);
	}

	return applied;
}

bool CClientReplication::Apply_CombatObjectDespawn(
	const LostArk::Shared::S2C_COMBAT_OBJECT_DESPAWNED& despawned)
{
	COMBAT_OBJECT_PRESENTATION_SINK sink{*this};

	// 판단 1. 돌기둥의 피격 표시보다 despawn이 먼저 오거나 폭발 예약이 취소돼도 해당 기둥의 이펙트를 정리한다.
	if (const auto* record = m_CombatObjectProjectionRuntime.Find(despawned.iCombatObjectId))
	{
		const auto owner = m_WorldEntities.find(record->iSourceNetEntityId);

		// 판단 1-1. owner가 m_WorldEntities의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (owner != m_WorldEntities.end())
		{
			const auto* visual = CActorCatalog::Find_BossCombatObjectVisual(
				owner->second.strArchetypeId,
				record->strCombatObjectArchetypeId,
				record->strClientVisualId);

			if (visual && visual->stopActiveOnHit)
			{
				m_CombatObjectProjectionRuntime.Complete_Presentation(despawned.iCombatObjectId, sink);
			}
		}
	}

	string status;
	const bool_t applied = m_CombatObjectProjectionRuntime.Apply_Despawn(despawned, sink, status);

	if (!applied)
	{
		m_strPendingPresentationFailure = std::move(status);
	}

	return applied;
}

// 출력 핸들을 무효화한 뒤 마하라카 수상 전투 등 오브젝트 종류에 맞는 표현을 생성한다. 실제 생성된 표현만 유효한 핸들로 넘긴다.
bool CClientReplication::Spawn_CombatObjectPresentation(
	const LostArk::Shared::S2C_COMBAT_OBJECT_SPAWNED& spawned,
	COMBAT_OBJECT_PRESENTATION_HANDLE& outHandle,
	string& outStatus)
{
	outHandle.Reset();

	if (LostArk::Shared::Is_MaharakaWaterGunProjectile(spawned.strCombatObjectArchetypeId))
	{
		return Spawn_WaterGunProjectile(spawned, outHandle, outStatus);
	}

	if (Is_BattleItemProjectile(spawned.strCombatObjectArchetypeId))
	{
		return Spawn_BattleItemProjectile(spawned, outHandle, outStatus);
	}

	const auto source = m_WorldEntities.find(spawned.iSourceNetEntityId);

	// 판단 1. m_WorldEntities의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (source == m_WorldEntities.end() || source->second.eKind != LostArk::Shared::WORLD_ENTITY_KIND::BOSS)
	{
		outStatus = "Combat-object visual has no live boss owner.";
		return false;
	}

	if (source->second.bPresentationIsolated)
	{
		outStatus = "Combat-object visual is isolated with its rejected boss presentation revision.";
		return true;
	}

	if (!source->second.strArchetypeId.starts_with("BOSS_KOUKUSAYDON_") &&
		source->second.PinnedDefinitionRevision != spawned.PinnedDefinitionRevision)
	{
		outStatus = "Combat-object visual revision does not match its boss occurrence.";
		return false;
	}

	const bool koukuOwner =
		source->second.strArchetypeId.starts_with("BOSS_KOUKUSAYDON_") && !source->second.pActor.expired();

	if (koukuOwner &&
		CKoukuSaydonPresentationPlayer::Is_TargetedCombatObjectArchetype(spawned.strCombatObjectArchetypeId))
	{
		// 판단 2. m_pTargetedCombatPresentationPlayer의 멤버 Start_TargetedCombatVisual에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!m_pTargetedCombatPresentationPlayer)
		{
			outStatus = "Targeted Kouku presentation owner is not ready.";
			return false;
		}

		if (!m_pTargetedCombatPresentationPlayer->Start_TargetedCombatVisual(spawned, outStatus))
		{
			return false;
		}

		outHandle.eKind = COMBAT_OBJECT_PRESENTATION_KIND::KOUKU_TARGETED_GROUP;
		outHandle.iValue = spawned.iCombatObjectId;
		return true;
	}

	const shared_ptr<CValtan> boss = source->second.pValtan.lock();
	const BOSS_COMBAT_OBJECT_VISUAL_ENTRY* visual = CActorCatalog::Find_BossCombatObjectVisual(
		source->second.strArchetypeId,
		spawned.strCombatObjectArchetypeId,
		spawned.strClientVisualId);

	// 판단 3. visual의 멤버 Make_WorldRoot에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if ((!boss && !koukuOwner) || nullptr == visual)
	{
		outStatus = "Combat-object visual join is missing.";
		return false;
	}

	float actionAgeSeconds = 0.f;

	if (!CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
			spawned.iServerTick,
			spawned.iSpawnTick,
			30.f,
			actionAgeSeconds))
	{
		outStatus = "Combat-object spawn tick is not seekable.";
		return false;
	}

	EFFECT_WORLD_ROOT_SPAWN_DESC desc;
	float4x4_t rootWorld = visual->Make_WorldRoot(
		float3_t(spawned.fPositionX, spawned.fPositionY, spawned.fPositionZ),
		spawned.fYawDegrees);

	XMStoreFloat4x4(
		&rootWorld,
		XMMatrixScaling(spawned.fUniformScale, spawned.fUniformScale, spawned.fUniformScale) *
			XMLoadFloat4x4(&rootWorld));

	if (BOSS_COMBAT_OBJECT_ACTIVE_EFFECT_KIND::EFFECT_V2_GROUP == visual->activeEffectKind)
	{
		CEffectV2Catalog& catalog = CEffectV2Catalog::Get();

		shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> snapshot = catalog.Get_Snapshot();

		if (nullptr == snapshot || !snapshot->Is_Ready())
		{
			if (!catalog.Reload_BossValtan(outStatus))
			{
				return false;
			}

			snapshot = catalog.Get_Snapshot();
		}

		const EFFECT_V2_GROUP* group =
			nullptr == snapshot ? nullptr : snapshot->Find_Group(visual->effectV2Group.groupId);

		if (nullptr == group)
		{
			outStatus = "Combat-object Effect V2 group is missing from the pinned catalog.";
			return false;
		}

		EFFECT_V2_GROUP_PLAYBACK_DESC playback;
		playback.PivotWorld = rootWorld;
		playback.fInitialAgeSeconds = actionAgeSeconds;
		playback.fPlaybackRate = visual->effectV2Group.playbackRate;
		playback.bProductOwned = true;

		const uint32_t groupHandle =
			CEffectV2Runtime::Play_Group(*group, std::move(snapshot), playback, m_Desc.pDevice, m_Desc.pContext);

		if (0u == groupHandle)
		{
			outStatus = CEffectV2Runtime::Last_Error();
			return false;
		}

		outHandle.eKind = COMBAT_OBJECT_PRESENTATION_KIND::EFFECT_V2_GROUP;
		outHandle.iValue = groupHandle;
		outStatus = "Spawned combat-object Effect V2 group.";
		return true;
	}

	if (koukuOwner)
	{
		EFFECT_LEVEL_PLACEMENT_SPAWN_DESC placement;
		placement.iLevelIndex = m_Desc.iLayerLevelIndex;
		placement.strPlacementId = "combatobject.instance." + std::to_string(spawned.iCombatObjectId);
		placement.strEffectAssetId = visual->effectAssetId;
		placement.RootWorld = rootWorld;
		placement.iSpawnTick = spawned.iSpawnTick;
		placement.fInitialSampleTimeSeconds = actionAgeSeconds;
		EFFECT_WORLD_ROOT_HANDLE handle;

		if (!CEffectPresentationService::Spawn_LevelPlacement(placement, handle, outStatus))
		{
			return false;
		}

		outHandle.eKind = COMBAT_OBJECT_PRESENTATION_KIND::EFFECT_V1_LEVEL_ROOT;
		outHandle.iValue = handle.iValue;
		return true;
	}

	desc.strEffectAssetId = visual->effectAssetId;
	desc.pBossBudgetAndLifetimeOwner = boss;
	desc.RootWorld = rootWorld;
	desc.strOccurrenceId = "combatobject.instance." + std::to_string(spawned.iCombatObjectId);
	desc.iSpawnTick = spawned.iSpawnTick;
	desc.fInitialSampleTimeSeconds = actionAgeSeconds;
	EFFECT_WORLD_ROOT_HANDLE handle;

	if (!CEffectPresentationService::Spawn_WorldRoot(desc, handle, outStatus))
	{
		return false;
	}

	outHandle.eKind = COMBAT_OBJECT_PRESENTATION_KIND::EFFECT_V1_WORLD_ROOT;
	outHandle.iValue = handle.iValue;

	return true;
}

// 직접 호출 · CClientReplication::COMBAT_OBJECT_PRESENTATION_SINK::Update(ClientReplication.h)
bool CClientReplication::Update_CombatObjectPresentation(
	const COMBAT_OBJECT_PRESENTATION_HANDLE handle,
	const LostArk::Shared::COMBAT_OBJECT_SNAPSHOT& snapshot,
	const uint32_t serverTick)
{
	const COMBAT_OBJECT_PROJECTION_RECORD* record = m_CombatObjectProjectionRuntime.Find(snapshot.iCombatObjectId);

	if (record && (Is_BattleItemProjectile(record->strCombatObjectArchetypeId) ||
				   LostArk::Shared::Is_MaharakaWaterGunProjectile(record->strCombatObjectArchetypeId)))
	{
		if (record->iSourceNetEntityId != snapshot.iSourceNetEntityId ||
			record->Snapshot.PinnedDefinitionRevision != snapshot.PinnedDefinitionRevision ||
			record->PresentationHandle != handle ||
			handle.eKind != COMBAT_OBJECT_PRESENTATION_KIND::EFFECT_V1_LEVEL_ROOT)
		{
			return false;
		}

		float4x4_t root;

		XMStoreFloat4x4(
			&root,
			XMMatrixRotationY(XMConvertToRadians(snapshot.fYawDegrees)) *
				XMMatrixTranslation(snapshot.fPositionX, snapshot.fPositionY, snapshot.fPositionZ));
		return CEffectPresentationService::Update_WorldRoot({handle.iValue}, root);
	}

	const auto source = m_WorldEntities.find(snapshot.iSourceNetEntityId);

	// 판단 1. record의 멤버 Snapshot에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == record || source == m_WorldEntities.end() ||
		record->iSourceNetEntityId != snapshot.iSourceNetEntityId || record->PresentationHandle != handle)
	{
		return false;
	}

	if (source->second.bPresentationIsolated)
	{
		return true;
	}

	if (record->Snapshot.PinnedDefinitionRevision != snapshot.PinnedDefinitionRevision ||
		(!source->second.strArchetypeId.starts_with("BOSS_KOUKUSAYDON_") &&
		 source->second.PinnedDefinitionRevision != snapshot.PinnedDefinitionRevision))
	{
		return false;
	}

	if (COMBAT_OBJECT_PRESENTATION_KIND::KOUKU_TARGETED_GROUP == handle.eKind)
	{
		if (!m_pTargetedCombatPresentationPlayer || handle.iValue != snapshot.iCombatObjectId ||
			!source->second.strArchetypeId.starts_with("BOSS_KOUKUSAYDON_") ||
			!CKoukuSaydonPresentationPlayer::Is_TargetedCombatObjectArchetype(record->strCombatObjectArchetypeId))
		{
			return false;
		}

		string status;
		const bool updated =
			m_pTargetedCombatPresentationPlayer->Update_TargetedCombatVisual(snapshot, serverTick, status);

		if (!updated)
		{
			m_strPendingPresentationFailure = std::move(status);
		}

		return updated;
	}

	const BOSS_COMBAT_OBJECT_VISUAL_ENTRY* visual = CActorCatalog::Find_BossCombatObjectVisual(
		source->second.strArchetypeId,
		record->strCombatObjectArchetypeId,
		record->strClientVisualId);

	// 판단 2. visual의 멤버 Make_WorldRoot에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == visual)
	{
		return false;
	}

	float4x4_t rootWorld = visual->Make_WorldRoot(
		float3_t(snapshot.fPositionX, snapshot.fPositionY, snapshot.fPositionZ),
		snapshot.fYawDegrees);

	XMStoreFloat4x4(
		&rootWorld,
		XMMatrixScaling(record->fUniformScale, record->fUniformScale, record->fUniformScale) *
			XMLoadFloat4x4(&rootWorld));

	// 판단 3. COMBAT_OBJECT_PRESENTATION_KIND::EFFECT_V2_GROUP 상태에 들어온 경우의 동작은 Set_GroupPivot 호출로 처리한다.
	if (COMBAT_OBJECT_PRESENTATION_KIND::EFFECT_V2_GROUP == handle.eKind)
	{
		if (BOSS_COMBAT_OBJECT_ACTIVE_EFFECT_KIND::EFFECT_V2_GROUP != visual->activeEffectKind)
		{
			return false;
		}

		string failure;

		if (CEffectV2Runtime::Consume_GroupFailure(static_cast<uint32_t>(handle.iValue), failure))
		{
			m_strPendingPresentationFailure = std::move(failure);
			return false;
		}

		// 판단 3-1. 논리 전투 객체가 남아 있어도 일회성 그룹은 자연 종료할 수 있다. 이후 스냅샷마다 완료된 효과를 다시 만들지 않는다.
		if (CEffectV2Runtime::Group_Seconds(static_cast<uint32_t>(handle.iValue)) < 0.f)
		{
			return true;
		}

		CEffectV2Runtime::Set_GroupPivot(static_cast<uint32_t>(handle.iValue), rootWorld);
		return true;
	}

	if ((COMBAT_OBJECT_PRESENTATION_KIND::EFFECT_V1_WORLD_ROOT != handle.eKind &&
		 COMBAT_OBJECT_PRESENTATION_KIND::EFFECT_V1_LEVEL_ROOT != handle.eKind) ||
		BOSS_COMBAT_OBJECT_ACTIVE_EFFECT_KIND::EFFECT_V1 != visual->activeEffectKind)
	{
		return false;
	}

	EFFECT_WORLD_ROOT_HANDLE effectHandle;
	effectHandle.iValue = handle.iValue;

	return CEffectPresentationService::Update_WorldRoot(effectHandle, rootWorld);
}

// 호출 위치 · CClientReplication::Release_CombatObjectPresentation
// 전투 오브젝트 표현 핸들의 종류에 맞는 중지 경로를 선택해 쿠크 대상 표현이나 월드 고정 이펙트를 정지한다.
void CClientReplication::Stop_CombatObjectPresentation(const COMBAT_OBJECT_PRESENTATION_HANDLE handle)
{
	if (COMBAT_OBJECT_PRESENTATION_KIND::KOUKU_TARGETED_GROUP == handle.eKind)
	{
		if (m_pTargetedCombatPresentationPlayer)
		{
			m_pTargetedCombatPresentationPlayer->Stop_TargetedCombatVisual(
				static_cast<LostArk::Shared::COMBAT_OBJECT_ID>(handle.iValue));
		}

		return;
	}

	// 판단 1. COMBAT_OBJECT_PRESENTATION_KIND::EFFECT_V2_GROUP 상태에 들어온 경우의 동작은 Stop_Group 호출로 처리한다.
	if (COMBAT_OBJECT_PRESENTATION_KIND::EFFECT_V2_GROUP == handle.eKind)
	{
		CEffectV2Runtime::Stop_Group(static_cast<uint32_t>(handle.iValue));
		return;
	}

	EFFECT_WORLD_ROOT_HANDLE effectHandle;
	effectHandle.iValue = handle.iValue;
	CEffectPresentationService::Stop_WorldRoot(effectHandle);
}

// 직접 호출 · CClientReplication::COMBAT_OBJECT_PRESENTATION_SINK::Release(ClientReplication.h)
void CClientReplication::Release_CombatObjectPresentation(const COMBAT_OBJECT_PRESENTATION_HANDLE handle)
{
	// 판단 1. 레벨이 소유한 그룹은 보스 약한 참조 대신 서버 수명을 따른다. despawn 시 남은 재생과 시작 대기를 함께 끝낸다.
	if (COMBAT_OBJECT_PRESENTATION_KIND::EFFECT_V1_LEVEL_ROOT == handle.eKind ||
		COMBAT_OBJECT_PRESENTATION_KIND::KOUKU_TARGETED_GROUP == handle.eKind)
	{
		Stop_CombatObjectPresentation(handle);
		return;
	}

	// 서버 despawn으로 루트 자세를 반환한다. V2 그룹은 여기서 멈추고, NATURAL로 만든 V1의 잔여 효과는 재생 완료·보스 소멸·레벨 전환 시 표현 서비스가 회수한다.
	// 판단 2. COMBAT_OBJECT_PRESENTATION_KIND::EFFECT_V2_GROUP 상태에 들어온 경우의 동작은 Stop_Group 호출로 처리한다.
	if (COMBAT_OBJECT_PRESENTATION_KIND::EFFECT_V2_GROUP == handle.eKind)
	{
		CEffectV2Runtime::Stop_Group(static_cast<uint32_t>(handle.iValue));
	}
}

bool CClientReplication::Apply_WorldSnapshot(const LostArk::Shared::S2C_WORLD_SNAPSHOT& snapshot)
{
	if (0 == snapshot.iServerTick)
	{
		return false;
	}

	if (!CActionPresentationTimeline::Is_ForwardTick(snapshot.iServerTick, m_iLastServerTick))
	{
		return true;
	}

	if (!m_PlayerHealth.Apply_Snapshot(snapshot))
	{
		return false;
	}

	m_WorldPickupSnapshots = snapshot.WorldPickups;

	bool allSucceeded = true;

	// 원격 동작의 큐를 평가하기 전에 로컬 플레이어의 마리오 청취 범위를 확정한다. 같은 입장 스냅샷에서 배열 순서에 따라 외부 스킬음이 새어 나오는 것을 막는다.
	const auto localFirst = m_Desc.iLayerLevelIndex == ETOUI(LEVEL::KOUKUSAYDON_ARENA)
								? CNetworkManager::Get().Get_LocalEntityId()
								: INVALID_NET_ENTITY_ID;

	for (const PLAYER_SNAPSHOT& player : snapshot.Players)
	{
		if (player.iNetEntityId == localFirst)
		{
			allSucceeded = Apply_PlayerSnapshot(player, snapshot.iServerTick, snapshot.Entities) && allSucceeded;
		}
	}

	for (const PLAYER_SNAPSHOT& player : snapshot.Players)
	{
		if (player.iNetEntityId != localFirst)
		{
			allSucceeded = Apply_PlayerSnapshot(player, snapshot.iServerTick, snapshot.Entities) && allSucceeded;
		}
	}

	// 같은 tick의 관전 HUD와 쿠크 표현은 서버가 보낸 전체 상태를 읽는다. 관전이 없는 월드는 복사하지 않는다.
	if (m_Desc.iLayerLevelIndex == ETOUI(LEVEL::KOUKUSAYDON_ARENA) ||
		m_Desc.iLayerLevelIndex == ETOUI(LEVEL::VALTAN_ARENA))
	{
		m_CameraPlayerSnapshots = snapshot.Players;
	}

	vector<NET_ENTITY_ID> deadBossOwners;

	for (const WORLD_ENTITY_SNAPSHOT& entity : snapshot.Entities)
	{
		const auto iter = m_WorldEntities.find(entity.iNetEntityId);

		// 판단 1. m_WorldEntities의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 allSucceeded에 false 값을 저장한다.
		if (iter == m_WorldEntities.end())
		{
			allSucceeded = false;
			continue;
		}

		if (m_Desc.iLayerLevelIndex == ETOUI(LEVEL::KOUKUSAYDON_ARENA))
		{
			iter->second.KoukuSnapshot = entity;
		}

		const bool_t expectsBossCombatState = WORLD_ENTITY_KIND::BOSS == iter->second.eKind;

		if (expectsBossCombatState != entity.hasBossCombatState)
		{
			allSucceeded = false;
			continue;
		}

		const float3_t position(entity.fPositionX, entity.fPositionY, entity.fPositionZ);

		if (WORLD_ENTITY_KIND::BOSS != iter->second.eKind)
		{
			iter->second.PinnedDefinitionRevision = entity.PinnedDefinitionRevision;
		}

		if (WORLD_ENTITY_KIND::NPC == iter->second.eKind)
		{
			const shared_ptr<CActorObject> npc = iter->second.pActor.lock();

			// 판단 2. npc의 멤버 Set_Animation에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == npc || !npc->Apply_NetworkState(position, entity.fYawDegrees, snapshot.iServerTick))
			{
				allSucceeded = false;
				continue;
			}

			const NPC_ACTOR_ENTRY* actor = CActorCatalog::Find_Npc(iter->second.strArchetypeId);

			// 판단 3. actor의 멤버 actionClips에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
			if (nullptr == actor)
			{
				allSucceeded = false;
				continue;
			}

			const auto actionClip = actor->actionClips.find(entity.strActionId);

			if (actionClip != actor->actionClips.end())
			{
				string soundStatus;

				(void)CEstherActionSoundCueDocument::Play_Due(
					ESTHER_ACTION_SOUND_OWNER_KIND::NPC_ACTION,
					iter->second.strArchetypeId,
					entity.strActionId,
					snapshot.iServerTick,
					entity.iActionStartTick,
					iter->second.EstherActionSoundState,
					soundStatus);

				const vector<string>& chain = actionClip->second;

				if (iter->second.strActiveActionId != entity.strActionId)
				{
					if (!npc->Set_Animation(chain.front().c_str(), false))
					{
						allSucceeded = false;
						continue;
					}

					iter->second.strActiveActionId = entity.strActionId;
					iter->second.iActionClipIndex = 0u;
					iter->second.strCurrentClip = chain.front();
					CCombatHUDViewModel::Get().Apply_EstherCutinAction(iter->second.strArchetypeId);
				}
				// 판단 4. 1u를 chain의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
				else if (iter->second.iActionClipIndex + 1u < chain.size())
				{
					const shared_ptr<Engine::CModel> model = npc->Get_Model();
					f32_t position = 0.f;
					f32_t duration = 0.f;

					if (nullptr != model &&
						model->Get_AnimationProgress(model->Get_CurrentAnimIndex(), position, duration) &&
						duration > 0.f && position >= duration)
					{
						const string& next = chain[iter->second.iActionClipIndex + 1u];

						if (!npc->Set_Animation(next.c_str(), false))
						{
							allSucceeded = false;
						}
						else
						{
							++iter->second.iActionClipIndex;
							iter->second.strCurrentClip = next;
						}
					}
				}

				continue;
			}

			iter->second.strActiveActionId.clear();
			iter->second.iActionClipIndex = 0u;

			if (!CNpcActionPresentationRuntime::Is_NewActionEdge(
					iter->second.NpcActionEdge,
					entity.strActionId,
					entity.iActionStartTick))
			{
				continue;
			}

			const NPC_ACTION_PLAYBACK_REQUEST request = CNpcActionPresentationRuntime::Resolve_Playback(
				entity.strActionId,
				iter->second.strResolvedIdleClip,
				iter->second.NpcPresentation,
				nullptr);

			CNpcActionPresentationRuntime::Apply_Playback(
				request,
				iter->second.strResolvedIdleClip,
				[&npc](const NPC_ACTION_PLAYBACK_REQUEST& playback)
				{
					return npc->Play_NetworkAction(
						playback.strClipName.c_str(),
						playback.isLoop,
						playback.fPlaybackRate,
						playback.fBlendSeconds);
				},
				[&npc](const f32_t blendSeconds)
				{
					return npc->Play_DefaultIdle(blendSeconds);
				},
				iter->second.strCurrentClip);
			CNpcActionPresentationRuntime::Commit_ActionEdge(
				iter->second.NpcActionEdge,
				entity.strActionId,
				entity.iActionStartTick);
		}
		else if (WORLD_ENTITY_KIND::MONSTER == iter->second.eKind)
		{
			const shared_ptr<CMonster> monster = std::dynamic_pointer_cast<CMonster>(iter->second.pActor.lock());
			const MONSTER_ACTOR_ENTRY* actor = CActorCatalog::Find_Monster(iter->second.strArchetypeId);

			if (nullptr == monster || nullptr == actor ||
				!monster->Apply_NetworkState(position, entity.fYawDegrees, snapshot.iServerTick))
			{
				allSucceeded = false;
				continue;
			}

			const MONSTER_PRESENTATION_ACTION_FRAME frame = CMonsterPresentationContract::Project(
				entity.eAction,
				entity.iActionStartTick,
				iter->second.MonsterActionState);

			if (!frame.shouldRestartClip)
			{
				continue;
			}

			const string* clip = &actor->presentationClips.idle;
			f32_t playbackRate = 1.f;
			const string* endEffect = nullptr;

			switch (frame.eKind)
			{
			case MONSTER_PRESENTATION_ACTION_KIND::CHASE:
				clip = &actor->presentationClips.chase;
				break;
			case MONSTER_PRESENTATION_ACTION_KIND::ATTACK:
				if (!actor->attackPresentations.empty())
				{
					const size_t attackIndex = CMonsterPresentationContract::Select_AttackPresentation(
						entity.iNetEntityId,
						frame.iOccurrenceStartTick,
						actor->attackPresentations.size());

					clip = &actor->attackPresentations[attackIndex].clip;
					endEffect = &actor->attackPresentations[attackIndex].endEffectAssetId;
					playbackRate = actor->attackPresentations[attackIndex].playbackRate;
				}
				break;
			case MONSTER_PRESENTATION_ACTION_KIND::DEAD:
				clip = &actor->presentationClips.dead;
				break;
			default:
				break;
			}

			if (monster->Play_NetworkAction(clip->c_str(), frame.isLoop, playbackRate, 0.12f))
			{
				iter->second.strCurrentClip = *clip;

				if (endEffect && !endEffect->empty())
				{
					(void)monster->Schedule_ClipEndEffect(
						*endEffect,
						m_Desc.iLayerLevelIndex,
						"monster:" + std::to_string(entity.iNetEntityId) + ":" +
							std::to_string(frame.iOccurrenceStartTick) + ":clip-end");
				}
			}
			else
			{
				// 선택 동작 클립 실패는 해당 배우의 재생에만 기록한다. 서버 객체와 나머지 스냅샷은 계속 적용한다.
				monster->Play_DefaultIdle(0.12f);
				iter->second.strCurrentClip = actor->presentationClips.idle;
			}
		}
		else if (WORLD_ENTITY_KIND::BOSS == iter->second.eKind)
		{
			if (INVALID_NET_ENTITY_ID == iter->second.iOwnerBossNetEntityId &&
				WORLD_ENTITY_ACTION::DEAD == entity.eAction)
			{
				CCombatHUDViewModel::Get().Set_BossDeadRaw(true);
			}

			if (Is_KoukuSaydonArenaBoss(
					iter->second.strArchetypeId,
					iter->second.strEncounterId,
					iter->second.iOwnerBossNetEntityId))
			{
				const shared_ptr<CKoukuSaydon> boss =
					std::dynamic_pointer_cast<CKoukuSaydon>(iter->second.pActor.lock());

				const bool_t newPatternEdge =
					!entity.strPatternId.empty() && entity.iPatternSequence != iter->second.iPatternSequence;

				// 판단 5. 이번 순회의 리비전 기준은 entity이다. iter->second.PinnedDefinitionRevision 값이 다르면 이 항목을 건너뛴다.
				if (nullptr == boss || iter->second.PinnedDefinitionRevision != entity.PinnedDefinitionRevision ||
					!boss->Apply_NetworkState(position, entity.fYawDegrees, snapshot.iServerTick, newPatternEdge))
				{
					allSucceeded = false;
					continue;
				}

				// 지속형 Logic이 본체에 자식 동작을 지정할 수 있다. 표시용 동작은 자식 시각을, 일반 패턴 필드는 부모의 게임플레이 시각을 따른다.
				const bool childPresentation = !entity.strPresentationPatternId.empty();
				const auto& presentationActionId =
					childPresentation ? entity.strPresentationActionId : entity.strActionId;
				const auto presentationActionStartTick =
					childPresentation ? entity.iPresentationActionStartTick : entity.iActionStartTick;
				const auto presentationPatternStartTick =
					childPresentation ? entity.iPresentationPatternStartTick : entity.iPatternStartTick;
				const auto presentationStageIndex =
					childPresentation ? entity.iPresentationPatternStageIndex : entity.iPatternStageIndex;
				const bool_t newActionEdge = iter->second.strActiveActionId != presentationActionId ||
											 iter->second.iKoukuActionStartTick != presentationActionStartTick ||
											 iter->second.iPatternSequence != entity.iPatternSequence ||
											 iter->second.iPatternStageIndex != presentationStageIndex;

				if (newActionEdge)
				{
					KOUKU_SAYDON_ACTION_PRESENTATION action;
					const bool_t hasAction = CLoading_BossKoukuSaydon::Try_Resolve_Action(
						iter->second.strArchetypeId,
						presentationActionId,
						action,
						m_KoukuBundleState.iRunEpoch ? m_KoukuBundleState.iPinnedSourceRevision : 0u);
					const bool_t played = hasAction ? boss->Play_NetworkAction(
														  action.strClip.c_str(),
														  action.bLoopToWindow,
														  action.fPlayRate,
														  action.bUnblendedBoneContact ? 0.f : 0.05f,
														  action.fAnimationRootVerticalScale)
													: boss->Play_DefaultIdle(0.08f);
					const bool_t missingProductAction =
						!hasAction && !entity.strPatternId.empty() && !presentationActionId.empty();

					if (!played || missingProductAction)
					{
						// 기본 자세로 몸체를 유지해도 게시된 동작이 누락된 사실은 재생 실패로 남긴다.
						m_strPendingPresentationFailure =
							hasAction ? "KoukuSaydon Product animation clip could not start: " + action.strClip
									  : "KoukuSaydon Server action has no admitted Product animation binding: " +
											presentationActionId;
						OutputDebugStringA(
							("[KoukuSaydonAnimation] " + m_strPendingPresentationFailure + "\n").c_str());
						allSucceeded = false;
					}

					if (played && hasAction)
					{
						// 늦게 입장하거나 지연된 스냅샷을 받아도 서버의 동작 시작 틱부터 흐른 시각으로 맞춰 모든 Bundle 멤버의 시작 기준을 공유한다.
						float ageSeconds = 0.f;
						const auto model = boss->Get_Model();

						if (model && CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
										 snapshot.iServerTick,
										 presentationActionStartTick,
										 30.f,
										 ageSeconds))
						{
							const float startOffsetSeconds = action.iStartOffsetMs * .001f;
							const float animationAge = (std::max)(0.f, ageSeconds - startOffsetSeconds);

							if (!boss->Set_NetworkAnimationWindow(
									ageSeconds,
									action.bHoldAtWindowEnd ? action.iPlayMs * .001f : 0.f,
									startOffsetSeconds,
									action.iSourceStartMs,
									action.iSourceEndMs))
							{
								allSucceeded = false;
								m_strPendingPresentationFailure =
									"KoukuSaydon animation window could not be sampled: " + action.strActionId;
							}
							else
							{
								if (action.iBlendInMs)
								{
									if (!boss->Apply_NetworkAnimationTransition(
											action.strBlendFromClip.c_str(),
											action.fBlendFromSourceMs,
											float(action.iBlendInMs),
											animationAge,
											action.fPlayRate))
									{
										allSucceeded = false;
										m_strPendingPresentationFailure =
											"KoukuSaydon animation transition could not be sampled: " +
											action.strActionId;
									}
								}

								if (!action.AnimationBlendWindows.empty())
								{
									float patternAgeSeconds = 0.f;

									if (!CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
											snapshot.iServerTick,
											presentationPatternStartTick,
											30.f,
											patternAgeSeconds) ||
										!boss->Set_NetworkAnimationBlendWindows(
											action.AnimationBlendWindows,
											action.strOccurrenceId,
											patternAgeSeconds))
									{
										allSucceeded = false;
										m_strPendingPresentationFailure =
											"KoukuSaydon Logic animation blend could not be sampled: " +
											action.strActionId;
									}
								}
							}
						}
					}

					if (played)
					{
						iter->second.strCurrentClip = hasAction ? action.strClip : iter->second.strResolvedIdleClip;
					}

					iter->second.strActiveActionId = presentationActionId;
					iter->second.iKoukuActionStartTick = presentationActionStartTick;
					iter->second.iPatternSequence = entity.iPatternSequence;
					iter->second.iPatternStageIndex = presentationStageIndex;
				}

				if (INVALID_NET_ENTITY_ID == iter->second.iOwnerBossNetEntityId)
				{
					CCombatHUDViewModel::Get().Apply_Boss(snapshot.iServerTick, iter->second.strArchetypeId, entity);
				}

				continue;
			}

			VALTAN_PRESENTATION_STATE latest{};
			latest.isValid = true;
			latest.iNetEntityId = entity.iNetEntityId;
			latest.iServerTick = snapshot.iServerTick;
			latest.eAction = entity.eAction;
			latest.strArchetypeId = iter->second.strArchetypeId;
			latest.strPatternId = entity.strPatternId;
			latest.strActionId = entity.strActionId;
			latest.iPatternSequence = entity.iPatternSequence;
			latest.iPatternStageIndex = entity.iPatternStageIndex;
			latest.iPatternTargetNetEntityId = entity.iPatternTargetNetEntityId;
			latest.PortalRushRoute = entity.PortalRushRoute;
			latest.iActionStartTick = entity.iActionStartTick;
			latest.BossCombat = entity.BossCombat;
			latest.vPosition = position;
			latest.fYawDegrees = entity.fYawDegrees;

			const shared_ptr<CValtan> valtan = iter->second.pValtan.lock();
			const bool_t bIsPrimary = INVALID_NET_ENTITY_ID == iter->second.iOwnerBossNetEntityId;

			if (nullptr == valtan)
			{
				allSucceeded = false;
				continue;
			}

			string RevisionStatus;

			if (!Ensure_ValtanPresentationRevision(
					iter->second,
					valtan,
					entity.PinnedDefinitionRevision,
					bIsPrimary,
					RevisionStatus))
			{
				// 판단 6. 애니메이션·이펙트·소리·전투 객체의 표현 실패가 있어도 게임플레이 수치와 HUD는 승인된 스냅샷을 따른다.
				if (bIsPrimary)
				{
					if (WORLD_ENTITY_ACTION::DEAD == entity.eAction)
					{
						deadBossOwners.push_back(entity.iNetEntityId);
					}

					m_ValtanPresentationState = std::move(latest);
					CCombatHUDViewModel::Get().Apply_Boss(snapshot.iServerTick, iter->second.strArchetypeId, entity);
				}

				continue;
			}

			const CValtan::PATTERN_TARGET_SNAPSHOT_POSE PatternTargetPose = Resolve_ValtanPatternTargetSnapshotPose(
				span<const PLAYER_SNAPSHOT>(snapshot.Players.data(), snapshot.Players.size()),
				entity.iPatternTargetNetEntityId);

			// 실패 조건 1. 발탄 위치·행동 상태와 방어구 파손 표시를 같은 스냅샷에서 차례로 반영한다.
			// 실패 조건 2. 어느 단계든 실패하면 스냅샷 전체가 성공했다는 결과를 내보내지 않는다.
			if (!valtan->Apply_NetworkState(
					position,
					entity.fYawDegrees,
					entity.eAction,
					entity.strPatternId,
					entity.strActionId,
					snapshot.iServerTick,
					entity.iActionStartTick,
					entity.iPatternSequence,
					entity.iPatternStageIndex,
					PatternTargetPose,
					entity.PortalRushRoute,
					entity.PatternLanding) ||
				!valtan->Apply_BossCombatState(entity.BossCombat) ||
				!valtan->Apply_BrokenArmorMask(entity.iBrokenArmorMask))
			{
				allSucceeded = false;
			}
			else if (bIsPrimary)
			{
				if (WORLD_ENTITY_ACTION::DEAD == entity.eAction)
				{
					deadBossOwners.push_back(entity.iNetEntityId);
				}

				m_ValtanPresentationState = std::move(latest);
				CCombatHUDViewModel::Get().Apply_Boss(snapshot.iServerTick, iter->second.strArchetypeId, entity);
			}
		}
		else
		{
			allSucceeded = false;
		}
	}

	for (const BOSS_COMBAT_EVENT& event : snapshot.BossCombatEvents)
	{
		const auto boss = m_WorldEntities.find(event.iBossNetEntityId);

		// 판단 7. m_WorldEntities의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (boss == m_WorldEntities.end() || WORLD_ENTITY_KIND::BOSS != boss->second.eKind)
		{
			allSucceeded = false;
			continue;
		}

		if (boss->second.bPresentationIsolated)
		{
			continue;
		}

		const shared_ptr<CValtan> valtan = boss->second.pValtan.lock();

		if (nullptr == valtan || !valtan->Apply_BossCombatEvent(event))
		{
			allSucceeded = false;
		}
	}

	{
		COMBAT_OBJECT_PRESENTATION_SINK sink{*this, snapshot.iServerTick};
		string status;

		if (!m_CombatObjectProjectionRuntime.Apply_Snapshot(snapshot.iServerTick, snapshot.CombatObjects, sink, status))
		{
			m_strPendingPresentationFailure = std::move(status);
			allSucceeded = false;
		}
		else if (status.find("failed") != string::npos)
		{
			m_strPendingPresentationFailure = std::move(status);
		}
	}

	for (const NET_ENTITY_ID owner : deadBossOwners)
	{
		Remove_DependentBossPresentations(owner);
	}

	for (const DAMAGE_EVENT& damageEvent : snapshot.DamageEvents)
	{
		if (!damageEvent.isOutgoing || damageEvent.iAmount == 0u ||
			(damageEvent.eHitFlag != DAMAGE_HIT_FLAG::NORMAL && damageEvent.eHitFlag != DAMAGE_HIT_FLAG::CRITICAL &&
			 damageEvent.eHitFlag != DAMAGE_HIT_FLAG::ABSORB) ||
			damageEvent.eCardMazeSuit != MECHANIC_CARD_SYMBOL::NONE)
		{
			continue;
		}

		const auto hitEntity = m_WorldEntities.find(damageEvent.iTargetNetEntityId);

		if (hitEntity == m_WorldEntities.end())
		{
			// 판단 8. 소유자가 있는 월드 연출 몸체는 일반 월드 entity로 중복 생성하지 않는다. 레벨이 PLAY/STOP을 소비한 뒤 같은 프레임의 피격을 연결한다.
			if (m_Desc.iLayerLevelIndex == ETOUI(LEVEL::KOUKUSAYDON_ARENA))
			{
				m_PendingWorldCombatHits.insert(damageEvent.iTargetNetEntityId);
			}

			continue;
		}

		if (hitEntity->second.bPresentationIsolated ||
			!Is_PlayerDamageableWorldArchetype(hitEntity->second.strArchetypeId))
		{
			continue;
		}

		if (WORLD_ENTITY_KIND::MONSTER == hitEntity->second.eKind)
		{
			// 판단 9. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
			if (const shared_ptr<CMonster> monster =
					std::dynamic_pointer_cast<CMonster>(hitEntity->second.pActor.lock()))
			{
				monster->Trigger_HitFlash();

				const MONSTER_ACTOR_ENTRY* actor = CActorCatalog::Find_Monster(hitEntity->second.strArchetypeId);
				const MONSTER_PRESENTATION_ACTION_KIND actionKind = hitEntity->second.MonsterActionState.eLastKind;

				if (nullptr != actor && (MONSTER_PRESENTATION_ACTION_KIND::IDLE == actionKind ||
										 MONSTER_PRESENTATION_ACTION_KIND::CHASE == actionKind))
				{
					const string& returnClip = MONSTER_PRESENTATION_ACTION_KIND::CHASE == actionKind
												   ? actor->presentationClips.chase
												   : actor->presentationClips.idle;

					(void)monster->Play_TransientNetworkAction(
						actor->presentationClips.hit.c_str(),
						1.f,
						actor->hitDurationSeconds,
						returnClip.c_str(),
						true);
				}
			}
		}
		else if (WORLD_ENTITY_KIND::BOSS == hitEntity->second.eKind)
		{
			if (const shared_ptr<CKoukuSaydon> boss =
					std::dynamic_pointer_cast<CKoukuSaydon>(hitEntity->second.pActor.lock()))
			{
				boss->Trigger_HitFlash();
			}
			else if (const shared_ptr<CValtan> boss = hitEntity->second.pValtan.lock())
			{
				boss->Trigger_HitFlash();
			}
		}
	}

	CCombatHUDViewModel::Get().Apply_DamageEvents(
		snapshot.iServerTick,
		snapshot.DamageEvents,
		CNetworkManager::Get().Get_LocalPlayerId(),
		m_Desc.iLayerLevelIndex == ETOUI(LEVEL::COLOSSEUM) && Get_ColosseumMatchState().iMatchId != 0u);
	CCombatHUDViewModel::Get().Apply_EstherGauge(snapshot.iEstherGauge, snapshot.iEstherGaugeMaximum);
	CCombatHUDViewModel::Get().Apply_BingoBoard(snapshot.Bingo);

	// 승인된 스냅샷의 배우 표현을 처리한 뒤 체력바 표시 목록 전체를 교체한다. UI는 복제 객체의 수명을 소유하지 않는다.
	vector<HUD_WORLD_HEALTH_BAR_STATE> healthBars;
	healthBars.reserve(snapshot.Players.size() + snapshot.Entities.size());

	const auto localEntityId = CNetworkManager::Get().Get_LocalEntityId();

	const bool colosseum =
		m_Desc.iLayerLevelIndex == ETOUI(LEVEL::COLOSSEUM) && Get_ColosseumMatchState().iMatchId != 0u;
	const auto localTeam = std::find_if(
		Get_ColosseumMatchState().Players.begin(),
		Get_ColosseumMatchState().Players.end(),
		[localEntityId](const auto& row)
		{
			return row.iNetEntityId == localEntityId;
		});

	// 판단 10. healthBars에 넣을 값은 snapshot.Players의 각 항목에서 가져온다.
	for (const auto& player : snapshot.Players)
	{
		if (player.iNetEntityId == localEntityId || !player.iCurrentHp || !player.iMaximumHp)
		{
			continue;
		}

		const auto combatant = std::find_if(
			Get_ColosseumMatchState().Players.begin(),
			Get_ColosseumMatchState().Players.end(),
			[&](const auto& row)
			{
				return row.iNetEntityId == player.iNetEntityId;
			});

		// 판단 10-1. .Players의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (colosseum && (combatant == Get_ColosseumMatchState().Players.end() || !combatant->bParticipant))
		{
			continue;
		}

		OBJECT_HANDLE handle{};

		// 판단 10-2. m_Registry.Resolve도 handle를 사용하므로 먼저 Find_Handle의 결과를 확인한다. 이 항목은 건너뛴다.
		if (!m_Registry.Find_Handle(player.iNetEntityId, handle))
		{
			continue;
		}

		const auto character = m_Registry.Resolve(handle);

		if (!character)
		{
			continue;
		}

		HUD_WORLD_HEALTH_BAR_STATE state;
		state.iNetEntityId = player.iNetEntityId;
		state.isPlayer = true;
		state.isEnemyPlayer =
			colosseum && localTeam != Get_ColosseumMatchState().Players.end() && combatant->iTeam != localTeam->iTeam;
		state.iCurrentHp = player.iCurrentHp;
		state.iMaximumHp = player.iMaximumHp;
		state.iShield = player.iShield;
		state.pPresentation = character;
		healthBars.push_back(std::move(state));
	}

	for (const auto& entity : snapshot.Entities)
	{
		if (!entity.iCurrentHp || !entity.iMaximumHp)
		{
			continue;
		}

		const auto found = m_WorldEntities.find(entity.iNetEntityId);

		if (found == m_WorldEntities.end() || found->second.bPresentationIsolated)
		{
			continue;
		}

		const auto& presentation = found->second;

		if (presentation.eKind != WORLD_ENTITY_KIND::MONSTER && presentation.eKind != WORLD_ENTITY_KIND::BOSS)
		{
			continue;
		}

		HUD_WORLD_HEALTH_BAR_STATE state;
		state.iNetEntityId = entity.iNetEntityId;
		state.strArchetypeId = presentation.strArchetypeId;
		state.iCurrentHp = entity.iCurrentHp;
		state.iMaximumHp = entity.iMaximumHp;
		state.iShield = entity.hasBossCombatState ? entity.BossCombat.iCurrentShield : 0u;

		if (const auto npc = presentation.pActor.lock())
		{
			state.pPresentation = npc;
		}
		else if (const auto boss = presentation.pValtan.lock())
		{
			state.pPresentation = boss;
		}

		if (!state.pPresentation.expired())
		{
			healthBars.push_back(std::move(state));
		}
	}

	CCombatHUDViewModel::Get().Apply_WorldHealthBars(std::move(healthBars));

	m_iLastServerTick = snapshot.iServerTick;

	return allSucceeded;
}

CClientReplication::CHARACTER_REPLACE_RESULT CClientReplication::Replace_CharacterClass(
	const LostArk::Shared::PLAYER_SNAPSHOT& snapshot)
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Network.PlayerPresentation.Replace");
	const NET_PLAYER_RECORD* currentRecord = m_Registry.Find_Record(snapshot.iNetEntityId);

	if (nullptr == currentRecord)
	{
		return CHARACTER_REPLACE_RESULT::FATAL_FAILURE;
	}

	const NET_PLAYER_RECORD oldRecord = *currentRecord;
	OBJECT_HANDLE oldHandle{};

	// 판단 1. m_Registry.Resolve도 oldHandle를 사용하므로 먼저 Find_Handle의 결과를 확인한다. 이 경우에는
	// CHARACTER_REPLACE_RESULT::FATAL_FAILURE를 반환한다.
	if (!m_Registry.Find_Handle(snapshot.iNetEntityId, oldHandle))
	{
		return CHARACTER_REPLACE_RESULT::FATAL_FAILURE;
	}

	const shared_ptr<CCharacter> oldCharacter = m_Registry.Resolve(oldHandle);

	if (nullptr == oldCharacter)
	{
		return CHARACTER_REPLACE_RESULT::FATAL_FAILURE;
	}

	const bool_t isLocallyControlled = snapshot.iNetEntityId == CNetworkManager::Get().Get_LocalEntityId();

	shared_ptr<CCharacter> stagedCharacter;

	// 판단 조건 1. 클래스 교체에 필요한 자원을 갖춘 새 캐릭터를 먼저 만든다. 이 호출이 실패하면 기존 캐릭터를 교체하지 않고 실패 상태를 전달한다.
	if (!Create_Character(
			snapshot.eCharacterClass,
			snapshot.eMadnessForm,
			oldRecord.strNickName,
			oldRecord.iVoiceType,
			oldRecord.eCharacterClass == snapshot.eCharacterClass ? oldRecord.strAppearanceJson : string{},
			float3_t(snapshot.fPositionX, snapshot.fPositionY, snapshot.fPositionZ),
			snapshot.fYawDegrees,
			isLocallyControlled,
			stagedCharacter))
	{
		m_strPendingPresentationFailure = "Class change asset admission failed; the previous character remains active.";
		return CHARACTER_REPLACE_RESULT::RECOVERED_FAILURE;
	}

	NET_PLAYER_RECORD newRecord = oldRecord;
	newRecord.eCharacterClass = snapshot.eCharacterClass;

	if (oldRecord.eCharacterClass != snapshot.eCharacterClass)
	{
		newRecord.strAppearanceJson.clear();
	}

	newRecord.eMadnessForm = snapshot.eMadnessForm;
	newRecord.fPositionX = snapshot.fPositionX;
	newRecord.fPositionY = snapshot.fPositionY;
	newRecord.fPositionZ = snapshot.fPositionZ;
	newRecord.fYawDegrees = snapshot.fYawDegrees;
	OBJECT_HANDLE newHandle{};

	if (!m_Registry.Replace(snapshot.iNetEntityId, newRecord, stagedCharacter, newHandle))
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(
			m_Desc.iLayerLevelIndex,
			m_Desc.strPlayerLayerTag,
			stagedCharacter);
		m_strPendingPresentationFailure = "Class change registry commit failed; the previous character was kept.";
		return CHARACTER_REPLACE_RESULT::RECOVERED_FAILURE;
	}

	if (FAILED(
			CGameInstance::Get()
				.Remove_GameObject_from_Layer(m_Desc.iLayerLevelIndex, m_Desc.strPlayerLayerTag, oldCharacter)))
	{
		OBJECT_HANDLE restoredHandle{};
		const bool removedStaged = SUCCEEDED(
			CGameInstance::Get()
				.Remove_GameObject_from_Layer(m_Desc.iLayerLevelIndex, m_Desc.strPlayerLayerTag, stagedCharacter));

		const bool restored = m_Registry.Replace(snapshot.iNetEntityId, oldRecord, oldCharacter, restoredHandle);

		if (!removedStaged || !restored)
		{
			return CHARACTER_REPLACE_RESULT::FATAL_FAILURE;
		}

		if (isLocallyControlled)
		{
			m_LocalCharacterHandle = restoredHandle;
		}

		m_strPendingPresentationFailure = "Class change layer commit failed; the previous character was restored.";
		return CHARACTER_REPLACE_RESULT::RECOVERED_FAILURE;
	}

	// 교체한 몸체는 새 CCharacter다. 다음 스냅샷에서 장착 외형을 다시 반영하도록 기록을 지운다.
	m_AppliedAvatarByNetEntityId.erase(snapshot.iNetEntityId);
	m_FailedAvatarPresentations.erase(snapshot.iNetEntityId);

	if (isLocallyControlled)
	{
		m_LocalCharacterHandle = newHandle;
		CAnimationTargetService::Bind(stagedCharacter);
	}

	return CHARACTER_REPLACE_RESULT::REPLACED;
}

// 호출 위치 · CClientReplication::Apply_PlayerSnapshot
void CClientReplication::Stage_LocalCharacterClassReplacement(
	const LostArk::Shared::PLAYER_SNAPSHOT& Snapshot, const uint32_t iServerTick)
{
	// 판단 1. 로컬 직업 변경을 즉시 적용할 수 없는 동안 해당 플레이어의 서버 스냅샷과 틱을 하나의 보류 항목에 저장한다.
	DEFERRED_LOCAL_CHARACTER_CLASS_REPLACEMENT& Pending = m_DeferredLocalCharacterClassReplacement;

	if (!Pending.isPending || Pending.Snapshot.iNetEntityId != Snapshot.iNetEntityId ||
		Pending.Snapshot.eCharacterClass != Snapshot.eCharacterClass ||
		Pending.Snapshot.eMadnessForm != Snapshot.eMadnessForm)
	{
		Pending.iGeneration = m_iNextDeferredLocalCharacterClassReplacementGeneration++;

		if (0u == m_iNextDeferredLocalCharacterClassReplacementGeneration)
		{
			m_iNextDeferredLocalCharacterClassReplacementGeneration = 1u;
		}
	}

	Pending.isPending = true;
	Pending.iServerTick = iServerTick;
	Pending.Snapshot = Snapshot;
}

// 보류해 둔 로컬 직업 교체 전체를 초기화해 이후 틱에 이미 취소한 요청이 반영되지 않도록 한다.
void CClientReplication::Clear_DeferredLocalCharacterClassReplacement()
{
	m_DeferredLocalCharacterClassReplacement = {};
}

// 진행 중인 사망 표현을 갱신하고 종료되었거나 더 이상 사용할 수 없는 표현을 목록에서 제거한다.
void CClientReplication::Update_DeathPresentations()
{
	// 판단 1. m_DeathPresentations에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 iter에 이어 받는다.
	for (auto iter = m_DeathPresentations.begin(); iter != m_DeathPresentations.end();)
	{
		const shared_ptr<CValtan> valtan = iter->lock();

		if (nullptr != valtan && !valtan->Is_NetworkDeathPresentationComplete())
		{
			++iter;
			continue;
		}

		if (nullptr != valtan)
		{
			CEffectPresentationService::Stop_BossOwner(valtan);
			CGameInstance::Get().Remove_GameObject_from_Layer(
				m_Desc.iLayerLevelIndex,
				m_Desc.strWorldEntityLayerTag,
				valtan);
		}

		iter = m_DeathPresentations.erase(iter);
	}
}

NS_END

void Client::CClientReplication::Reset_World()
{
	m_iOwnedWorldInboundGeneration = 0u;

	Clear_WaterpangNpcPlayers();
	Clear_BattleItemProtection();
	Clear_WaterGunSpeed();

	m_WorldCombatTargets.clear();
	m_PendingWorldCombatHits.clear();

	if (const auto character = Get_LocalCharacter())
	{
		CAnimationTargetService::Unbind(character);
	}

	if (m_pPlayerAssetPreparation)
	{
		m_pPlayerAssetPreparation->Cancel_AsyncPreparation();
	}

	m_PreparingPlayerClass.reset();
	m_PendingPlayerSpawns.clear();
	m_PendingPlayerPresentations.clear();
	m_FailedPlayerSpawnClasses.clear();
	m_FailedPlayerAssetClasses.clear();
	m_PendingWorldSequencePlays.clear();
	m_KoukuBundleState = {};
	m_KoukuRaidState = {};
	Expect_KoukuRaidReply(0u);

	COMBAT_OBJECT_PRESENTATION_SINK combatObjectSink{*this};

	m_CombatObjectProjectionRuntime.Reset(combatObjectSink);
	m_pTargetedCombatPresentationPlayer = nullptr;

	const vector<shared_ptr<CCharacter>> characters = m_Registry.Get_LiveObjects();

	for (const auto& character : characters)
	{
		if (nullptr == character)
		{
			continue;
		}

		// 레이어의 소유 참조를 해제한다. 이 지역 shared_ptr 등 남은 참조도 해제된 뒤 캐릭터가 소멸한다.
		CGameInstance::Get().Remove_GameObject_from_Layer(m_Desc.iLayerLevelIndex, m_Desc.strPlayerLayerTag, character);
	}

	for (const auto& [entityId, presentation] : m_WorldEntities)
	{
		(void)entityId;

		if (const shared_ptr<CValtan> valtan = presentation.pValtan.lock())
		{
			CEffectPresentationService::Stop_BossOwner(valtan);

			if (!presentation.bUsesValtanGhostPool)
			{
				CGameInstance::Get().Remove_GameObject_from_Layer(
					m_Desc.iLayerLevelIndex,
					m_Desc.strWorldEntityLayerTag,
					valtan);
			}
		}

		if (const shared_ptr<CActorObject> npc = presentation.pActor.lock())
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				m_Desc.iLayerLevelIndex,
				m_Desc.strWorldEntityLayerTag,
				npc);
		}
	}

	m_WorldEntities.clear();
	Clear_ValtanGhostPresentationPool();
	m_PrimaryValtanJoinedPresentationFreshness.Reject(
		"Replicated world reset; the next primary Valtan spawn must reload authoring sources for its exact revision.");
	m_PrimaryValtanCombatObjectSoundFreshness.Reject(
		"Replicated world reset; the next primary Valtan spawn must reload authoring sources for its exact revision.");

	for (const weak_ptr<CValtan>& deathPresentation : m_DeathPresentations)
	{
		if (const shared_ptr<CValtan> valtan = deathPresentation.lock())
		{
			CEffectPresentationService::Stop_BossOwner(valtan);
			CGameInstance::Get().Remove_GameObject_from_Layer(
				m_Desc.iLayerLevelIndex,
				m_Desc.strWorldEntityLayerTag,
				valtan);
		}
	}

	m_DeathPresentations.clear();
	m_Registry.Reset();
	m_LocalCharacterHandle = {};
	Clear_DeferredLocalCharacterClassReplacement();
	m_iNextDeferredLocalCharacterClassReplacementGeneration = 1u;
	m_iLastServerTick = 0;
	m_CameraPlayerSnapshots.clear();
#ifdef _DEBUG
	m_isCombatObjectHitAreaDebugLoadAttempted = false;
	m_CombatObjectHitAreasByArchetype.clear();
#endif
	m_ValtanPresentationState = {};
	m_WorldPickupSnapshots.clear();
	m_WorldDestructionProjectionRuntime.Reset();
	m_WorldDestructionLiveEvents.clear();
	m_EncounterPropState = {};
	m_InventoryState = {};
	m_PlayerHealth.Reset();
	Reset_SpectateTarget();
	m_PartyRoster = {};
	m_hasPendingPartyInvite = false;
	m_PendingPartyInvite = {};
	m_hasPendingPartyTransferResult = false;
	m_PendingPartyTransferResult = {};
	m_hasPendingRaidEntryPrompt = false;
	m_PendingRaidEntryPrompt = {};
	m_hasPendingRaidEntryVote = false;
	m_PendingRaidEntryVote = {};
	m_ChatBubblesByNetEntityId.clear();
	m_GuideState.reset();
	m_GuidePromptSequences.clear();
	m_PendingGuideBubbles.clear();
	m_HonorTitleByNetEntityId.clear();
	m_AppliedAvatarByNetEntityId.clear();
	m_FailedAvatarPresentations.clear();

	// 판단 1. m_pEquipmentPresentation의 참조를 얻은 경우에만 멤버 On_LevelChanged에 접근한다.
	if (nullptr != m_pEquipmentPresentation)
	{
		m_pEquipmentPresentation->On_LevelChanged();
	}

	++m_iWorldDestructionPresentationGeneration;

	if (0u == m_iWorldDestructionPresentationGeneration)
	{
		++m_iWorldDestructionPresentationGeneration;
	}

	m_hasFatalWorldDestructionFailure = false;
	m_strPendingPresentationFailure.clear();

	CCombatHUDViewModel::Get().Reset_RuntimeState();
}

NS_BEGIN(Client)

// 호출 위치 · CClientReplication::Apply_WorldSnapshot
bool CClientReplication::Apply_PlayerSnapshot(
	const LostArk::Shared::PLAYER_SNAPSHOT& player,
	const uint32_t serverTick,
	const vector<LostArk::Shared::WORLD_ENTITY_SNAPSHOT>& entities)
{
	bool allSucceeded = true;

	m_HonorTitleByNetEntityId[player.iNetEntityId] = player.iHonorTitleId;

	if (m_PendingPlayerSpawns.contains(player.iNetEntityId))
	{
		Stage_PlayerPresentation(player, serverTick, entities);
		return true;
	}

	const NET_PLAYER_RECORD* record = m_Registry.Find_Record(player.iNetEntityId);

	if (record && record->eControlKind != player.eControlKind)
	{
		return false;
	}

	const bool_t isLocallyControlled = player.iNetEntityId == CNetworkManager::Get().Get_LocalEntityId();

	if (nullptr != record &&
		(record->eCharacterClass != player.eCharacterClass || record->eMadnessForm != player.eMadnessForm))
	{
		OBJECT_HANDLE previousHandle{};

		if (m_Registry.Find_Handle(player.iNetEntityId, previousHandle))
		{
			if (const auto previousCharacter = m_Registry.Resolve(previousHandle))
			{
				previousCharacter->Cancel_PendingInteractionEffectAdmission();
			}
		}

		if (isLocallyControlled && m_Desc.bDeferLocalCharacterClassReplacement)
		{
			Stage_LocalCharacterClassReplacement(player, serverTick);
			return true;
		}

		if (player.eMadnessForm == PLAYER_MADNESS_FORM::NORMAL &&
			!CLoading_Character::Is_Ready(m_Desc.iPrototypeLevelIndex, player.eCharacterClass))
		{
			Stage_PlayerPresentation(player, serverTick, entities);
			return true;
		}

		const CHARACTER_REPLACE_RESULT replaceResult = Replace_CharacterClass(player);

		if (CHARACTER_REPLACE_RESULT::FATAL_FAILURE == replaceResult)
		{
			return false;
		}

		if (CHARACTER_REPLACE_RESULT::RECOVERED_FAILURE == replaceResult)
		{
			return true;
		}
	}
	else if (isLocallyControlled && m_DeferredLocalCharacterClassReplacement.isPending)
	{
		// 몸체를 교체하기 전 최신 스냅샷이 현재 직업으로 돌아오면 앞서 예약한 교체 세대를 폐기한다.
		Clear_DeferredLocalCharacterClassReplacement();
	}

	OBJECT_HANDLE handle{};

	// 판단 1. m_Registry.Resolve도 handle를 사용하므로 먼저 Find_Handle의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!m_Registry.Find_Handle(player.iNetEntityId, handle))
	{
		return false;
	}

	const shared_ptr<CCharacter> character = m_Registry.Resolve(handle);

	// 판단 2. character의 멤버 Apply_NetworkVehicle에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == character)
	{
		return false;
	}

	const float3_t position(player.fPositionX, player.fPositionY, player.fPositionZ);

	const bool_t isMoving = player.eLocomotionState == PLAYER_LOCOMOTION_STATE::MOVING;

	character->Apply_NetworkVehicle(player.iVehicleId);
	character->Apply_NetworkVehicleFlight(
		player.eVehicleFlightPhase,
		serverTick,
		player.iVehicleFlightPhaseStartTick,
		player.fVehicleFlightPhaseDurationSeconds);
	character->Apply_LocalMoveSnapshot(
		LocalMoveSnapshot(player, serverTick),
		player.eAction == LostArk::Shared::PLAYER_ACTION_STATE::SKILL ||
			player.eAction == LostArk::Shared::PLAYER_ACTION_STATE::VEHICLE_SKILL);

	// 실패 조건 1. 위치·행동 등 한 플레이어의 각 상태가 같은 스냅샷에서 모두 적용되어야 한다.
	// 실패 조건 2. 앞선 반영 단계가 실패하면 남은 표현 단계를 건너뛰고 전체 결과에 실패를 누적한다.
	if (!character->Apply_NetworkState(position, player.fYawDegrees, isMoving, serverTick) ||
		!character->Apply_MarioPresentation(player.iMarioStage >= 1u && player.iMarioStage <= 4u) ||
		!character->Apply_NetworkAction(
			player.eAction,
			player.iSkillId,
			serverTick,
			player.iActionStartTick,
			player.fYawDegrees,
			player.iComboStage,
			player.hasSkillTarget,
			float3_t(player.fSkillTargetX, player.fSkillTargetY, player.fSkillTargetZ),
			player.eKoukuHudMode,
			player.eAttachmentSlot,
			player.isKnockbackAirborne))
	{
		allSucceeded = false;
	}

	Apply_BattleItemProtection(player, serverTick, character);
	Apply_WaterGunSpeed(player, serverTick, character);
	character->Apply_NetworkStance(player.eStance);
	character->Apply_NetworkVehicle(player.iVehicleId);

	const bool npcAppearance = m_WaterpangNpcPlayers.contains(player.iNetEntityId);

	if (!npcAppearance)
	{
		(void)character->Apply_WaterGunPresentation(player.isWaterpangArmed);
		character->Apply_NetworkWaterGunCast(player.iWaterGunSkillId, player.iWaterGunCastTick, serverTick);
	}

	character->Apply_NetworkPresentationHidden(
		npcAppearance || (player.CardMaze.flags & LostArk::Shared::CARD_MAZE_ENTRY_HIDDEN) != 0u);

	if (npcAppearance)
	{
		allSucceeded = Update_WaterpangNpcPlayer(player, serverTick) && allSucceeded;
	}
	else
	{
		Apply_AvatarPresentation(player.iNetEntityId, *character, player);
	}

	if (isLocallyControlled && m_Desc.iLayerLevelIndex == ETOUI(LEVEL::MAHARAKA))
	{
		Trace_MaharakaLocalPlayer(*character, player, serverTick);
	}

	if (PLAYER_ACTION_STATE::GRABBED == player.eAction)
	{
		shared_ptr<const IPlayerHandGripSocketSource> owner;

		const auto ownerIter = m_WorldEntities.find(player.iAttachmentOwnerNetEntityId);

		if (m_WorldEntities.end() != ownerIter && WORLD_ENTITY_KIND::BOSS == ownerIter->second.eKind &&
			!ownerIter->second.bPresentationIsolated)
		{
			owner = ownerIter->second.pValtan.lock();

			if (!owner && Is_KoukuSaydonArenaBoss(
							  ownerIter->second.strArchetypeId,
							  ownerIter->second.strEncounterId,
							  ownerIter->second.iOwnerBossNetEntityId))
			{
				const auto npc = std::dynamic_pointer_cast<CKoukuSaydon>(ownerIter->second.pActor.lock());
				const auto state = std::find_if(
					entities.begin(),
					entities.end(),
					[&](const auto& value)
					{
						return value.iNetEntityId == player.iAttachmentOwnerNetEntityId;
					});

				if (npc)
				{
					npc->Clear_PlayerHandGripLocalOffset();

					if (state != entities.end() && state->iCurrentHp && state->eAction != WORLD_ENTITY_ACTION::DEAD &&
						state->PinnedDefinitionRevision == ownerIter->second.PinnedDefinitionRevision)
					{
						PLAYER_HAND_GRIP_LOCAL_OFFSET grip{};

						if (CLoading_BossKoukuSaydon::Try_Resolve_AttachmentGrip(
								ownerIter->second.strArchetypeId,
								state->strPatternId,
								player.eAttachmentSlot,
								grip,
								m_KoukuBundleState.iRunEpoch ? m_KoukuBundleState.iPinnedSourceRevision : 0u))
						{
							(void)npc->Set_PlayerHandGripLocalOffset(grip);
						}

						owner = npc;
					}
				}
			}
		}

		// 판단 3. 월드 객체 부착 슬롯의 위치는 서버가 정한다. 따라갈 보스 손 소켓이 없는 경우 이전 네트워크 부착을 해제한다.
		if (nullptr == owner || PLAYER_ATTACHMENT_SLOT::BOSS_LEFT_HAND != player.eAttachmentSlot)
		{
			character->Clear_NetworkAttachment();
		}
		else if (
			!character->Apply_NetworkAttachment(owner, player.eAttachmentSlot) &&
			m_strPendingPresentationFailure.empty())
		{
			m_strPendingPresentationFailure =
				"Grabbed player kept its Server fallback transform because the owner presentation has no admitted CAPTURE gripLocalOffset.";
		}
	}
	else
	{
		character->Clear_NetworkAttachment();
	}

	if (isLocallyControlled)
	{
		const NET_PLAYER_RECORD* localRecord = m_Registry.Find_Record(player.iNetEntityId);

		if (nullptr == localRecord)
		{
			allSucceeded = false;
		}
		else
		{
			CCombatHUDViewModel::Get().Apply_LocalPlayer(serverTick, localRecord->eCharacterClass, player);
		}
	}

	m_PendingPlayerPresentations.erase(player.iNetEntityId);

	return allSucceeded;
}

// 호출 위치 · CClientReplication::Apply_PlayerSnapshot
void CClientReplication::Apply_AvatarPresentation(
	const LostArk::Shared::NET_ENTITY_ID iNetEntityId,
	CCharacter& character,
	const LostArk::Shared::PLAYER_SNAPSHOT& player)
{
	const pair<string, string> worn{player.strAvatarHeadItemId, player.strAvatarOutfitItemId};
	const auto applied = m_AppliedAvatarByNetEntityId.find(iNetEntityId);

	if (m_AppliedAvatarByNetEntityId.end() != applied && applied->second == worn)
	{
		return;
	}

	// 판단 1. 착용 중인 장비도 이전에 적용한 외형도 없으면 이미 기본 모습이므로 장착 표현 준비를 생략한다.
	if (worn.first.empty() && worn.second.empty() && m_AppliedAvatarByNetEntityId.end() == applied)
	{
		m_AppliedAvatarByNetEntityId[iNetEntityId] = worn;
		m_FailedAvatarPresentations.erase(iNetEntityId);
		return;
	}

	if (nullptr == m_pEquipmentPresentation)
	{
		m_pEquipmentPresentation = std::make_unique<CEquipmentPresentationService>(m_Desc.pDevice, m_Desc.pContext);
	}

	if (!m_isEquipmentCatalogLoadAttempted)
	{
		m_isEquipmentCatalogLoadAttempted = true;
		string loadError;

		m_isEquipmentCatalogLoaded = m_EquipmentCatalog.Load(loadError);

		if (!m_isEquipmentCatalogLoaded)
		{
			OutputDebugStringA(("[ClientReplication][Avatar] catalog: " + loadError + "\n").c_str());
		}
	}

	// 같은 장착 조합의 실패를 매 스냅샷마다 반복하지 않도록 적용을 시도하기 전에 해당 조합을 기록한다.
	m_AppliedAvatarByNetEntityId[iNetEntityId] = worn;

	if (!m_isEquipmentCatalogLoaded)
	{
		m_FailedAvatarPresentations.insert(iNetEntityId);
		m_strPendingPresentationFailure =
			"Avatar equipment catalog failed to load for player " + std::to_string(iNetEntityId);
		return;
	}

	array<string, ETOI(EQUIPMENT_SLOT_ID::END)> selected{};
	bool resolutionFailed = false;
	const auto Resolve = [&](const string& strItemId, const EQUIPMENT_SLOT_ID eSlot)
	{
		if (strItemId.empty())
		{
			return;
		}

		const ITEM_DEFINITION* pItem = CItemCatalog::Find_ById(strItemId);

		if (nullptr == pItem || pItem->strVisualSetId.empty())
		{
			resolutionFailed = true;
			OutputDebugStringA(("[ClientReplication][Avatar] no visual set for item " + strItemId + "\n").c_str());
			return;
		}

		selected[ETOI(eSlot)] = pItem->strVisualSetId;
	};

	Resolve(worn.first, EQUIPMENT_SLOT_ID::HEAD);
	Resolve(worn.second, EQUIPMENT_SLOT_ID::UPPER);

	if (resolutionFailed)
	{
		m_FailedAvatarPresentations.insert(iNetEntityId);
		m_strPendingPresentationFailure = "Avatar visual set is missing for player " + std::to_string(iNetEntityId);
		return;
	}

	string error;
	const bool_t bNothing = std::all_of(
		selected.begin(),
		selected.end(),
		[](const string& strSet)
		{
			return strSet.empty();
		});
	const bool_t bApplied =
		bNothing ? m_pEquipmentPresentation->Reset_Preview(character, error)
				 : m_pEquipmentPresentation->Apply_Preview(character, m_EquipmentCatalog, selected, error);

	if (!bApplied)
	{
		m_FailedAvatarPresentations.insert(iNetEntityId);
		m_strPendingPresentationFailure =
			"Avatar presentation failed for player " + std::to_string(iNetEntityId) + ": " + error;
		OutputDebugStringA(("[ClientReplication][Avatar] " + error + "\n").c_str());
	}
	else
	{
		m_FailedAvatarPresentations.erase(iNetEntityId);
	}
}

// 호출 위치 · CClientReplication::Apply_PlayerSnapshot
void CClientReplication::Stage_PlayerPresentation(
	const LostArk::Shared::PLAYER_SNAPSHOT& player,
	const uint32_t serverTick,
	const vector<LostArk::Shared::WORLD_ENTITY_SNAPSHOT>& entities)
{
	// 판단 1. 플레이어의 최신 스냅샷과 서버 틱을 엔티티 ID에 연결하고 필요한 부착 소유자도 함께 보관해 표현 준비 이후에 적용한다.
	auto& pending = m_PendingPlayerPresentations[player.iNetEntityId];
	pending.Snapshot = player;
	pending.ServerTick = serverTick;
	pending.AttachmentOwners.clear();

	const auto owner = std::find_if(
		entities.begin(),
		entities.end(),
		[&](const auto& entity)
		{
			return entity.iNetEntityId == player.iAttachmentOwnerNetEntityId;
		});

	if (owner != entities.end())
	{
		pending.AttachmentOwners.push_back(*owner);
	}
}

NS_END
NS_BEGIN(Client)

// 레벨 전환 상태와 필요한 직업을 확인하고 캐릭터 자원 준비를 진행한다. 해당 자원을 사용할 수 있는지 성공 여부를 반환한다.
bool CClientReplication::Advance_PlayerAssetPreparation()
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Network.PlayerAssets.Advance");
	if (CLevelTransitionService::Is_Pending())
	{
		if (m_pPlayerAssetPreparation)
		{
			m_pPlayerAssetPreparation->Cancel_AsyncPreparation();
			HRESULT result;
			string status;
			(void)m_pPlayerAssetPreparation->Poll_AsyncPreparation(false, result, status);
		}

		return true;
	}

	const auto spawnClass = [&](const auto& spawn)
	{
		const auto latest = m_PendingPlayerPresentations.find(spawn.iNetEntityId);

		return latest == m_PendingPlayerPresentations.end() ? spawn.eCharacterClass
															: latest->second.Snapshot.eCharacterClass;
	};
	const auto wanted = [&](const CHARACTER_CLASS_ID characterClass)
	{
		for (const auto& [id, pending] : m_PendingPlayerPresentations)
		{
			if (pending.Snapshot.eCharacterClass == characterClass)
			{
				return true;
			}
		}

		for (const auto& [id, spawn] : m_PendingPlayerSpawns)
		{
			if (spawnClass(spawn) == characterClass)
			{
				return true;
			}
		}

		return false;
	};

	if (m_pPlayerAssetPreparation && m_pPlayerAssetPreparation->Is_Preparing())
	{
		const bool keep = m_PreparingPlayerClass && wanted(*m_PreparingPlayerClass);

		if (!keep)
		{
			m_pPlayerAssetPreparation->Cancel_AsyncPreparation();
		}

		HRESULT result = E_PENDING;
		string status;

		if (!m_pPlayerAssetPreparation->Poll_AsyncPreparation(keep, result, status))
		{
			return true;
		}

		if (keep && FAILED(result) && result != HRESULT_FROM_WIN32(ERROR_CANCELLED))
		{
			m_FailedPlayerAssetClasses.insert(static_cast<uint8_t>(*m_PreparingPlayerClass));
			m_strPendingPresentationFailure = status + " Existing player presentations were kept.";
		}

		m_PreparingPlayerClass.reset();
	}

	bool succeeded = true;

	// 판단 1. m_PendingPlayerSpawns에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 it에 이어 받는다.
	for (auto it = m_PendingPlayerSpawns.begin(); it != m_PendingPlayerSpawns.end();)
	{
		const auto characterClass = spawnClass(it->second);
		const auto failed = m_FailedPlayerSpawnClasses.find(it->first);

		// 판단 1-1. m_FailedPlayerSpawnClasses의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if ((failed != m_FailedPlayerSpawnClasses.end() && failed->second == characterClass) ||
			!CLoading_Character::Is_Ready(m_Desc.iPrototypeLevelIndex, characterClass))
		{
			++it;
			continue;
		}

		auto spawn = it->second;
		spawn.eCharacterClass = characterClass;

		const auto latest = m_PendingPlayerPresentations.find(spawn.iNetEntityId);

		// 판단 1-2. latest가 m_PendingPlayerPresentations의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (latest != m_PendingPlayerPresentations.end())
		{
			spawn.fPositionX = latest->second.Snapshot.fPositionX;
			spawn.fPositionY = latest->second.Snapshot.fPositionY;
			spawn.fPositionZ = latest->second.Snapshot.fPositionZ;
			spawn.fYawDegrees = latest->second.Snapshot.fYawDegrees;
		}

		if (!Commit_PlayerSpawn(spawn))
		{
			m_FailedPlayerSpawnClasses[it->first] = characterClass;
			m_strPendingPresentationFailure =
				"Player presentation commit failed; its latest Server state remains staged.";
			succeeded = false;
			++it;
			continue;
		}

		m_FailedPlayerSpawnClasses.erase(it->first);
		it = m_PendingPlayerSpawns.erase(it);
	}

	for (auto it = m_PendingPlayerPresentations.begin(); it != m_PendingPlayerPresentations.end();)
	{
		// 판단 2. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
		if (m_PendingPlayerSpawns.contains(it->first) ||
			!CLoading_Character::Is_Ready(m_Desc.iPrototypeLevelIndex, it->second.Snapshot.eCharacterClass))
		{
			++it;
			continue;
		}

		auto pending = std::move(it->second);
		it = m_PendingPlayerPresentations.erase(it);
		succeeded = Apply_PlayerSnapshot(pending.Snapshot, pending.ServerTick, pending.AttachmentOwners) && succeeded;
	}

	optional<CHARACTER_CLASS_ID> requested;
	const auto consider = [&](CHARACTER_CLASS_ID characterClass)
	{
		if (!requested && !m_FailedPlayerAssetClasses.contains(static_cast<uint8_t>(characterClass)) &&
			!CLoading_Character::Is_Ready(m_Desc.iPrototypeLevelIndex, characterClass))
		{
			requested = characterClass;
		}
	};
	const auto localId = CNetworkManager::Get().Get_LocalEntityId();

	if (const auto local = m_PendingPlayerPresentations.find(localId); local != m_PendingPlayerPresentations.end())
	{
		consider(local->second.Snapshot.eCharacterClass);
	}

	if (const auto local = m_PendingPlayerSpawns.find(localId); local != m_PendingPlayerSpawns.end())
	{
		consider(spawnClass(local->second));
	}

	for (const auto& [id, pending] : m_PendingPlayerPresentations)
	{
		consider(pending.Snapshot.eCharacterClass);
	}

	for (const auto& [id, spawn] : m_PendingPlayerSpawns)
	{
		consider(spawnClass(spawn));
	}

	if (requested)
	{
		if (!m_pPlayerAssetPreparation)
		{
			m_pPlayerAssetPreparation = std::make_unique<CLoading_Character>();
		}

		const HRESULT result = m_pPlayerAssetPreparation->Begin_AsyncPreparation(
			m_Desc.pDevice,
			m_Desc.pContext,
			m_Desc.iPrototypeLevelIndex,
			*requested);

		if (FAILED(result))
		{
			m_FailedPlayerAssetClasses.insert(static_cast<uint8_t>(*requested));
			m_strPendingPresentationFailure =
				"Player class asset preparation could not start; existing players were kept.";
		}
		else if (result == S_OK)
		{
			m_PreparingPlayerClass = requested;
		}
	}

	return succeeded;
}

// CClientReplication의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
CClientReplication::CClientReplication() = default;

Client::CClientReplication::~CClientReplication()
{
	// 판단 1. 레벨이 이미 레이어를 제거했을 수 있으므로 여기서는 이 복제기가 소유한 장면 연결만 해제한다.
	if (const auto character = Get_LocalCharacter())
	{
		CAnimationTargetService::Unbind(character);
	}
}

NS_END
