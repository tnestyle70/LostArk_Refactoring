#pragma once

// Server의 복제 이벤트를 Client 객체·전투 표현·조회 상태에 반영하는 인터페이스와 보관 상태를 선언한다.

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "ClientReplicationEvent.h"
#include "KoukuSaydonPresentationPlayer.h"
#include "CombatObjectProjectionRuntime.h"
#include "EstherActionSoundCueDocument.h"
#include "NetObjectRegistry.h"
#include "Loading_NpcPlacement.h"
#include "MonsterPresentationContract.h"
#include "WorldDestructionProjectionDocument.h"
#include "WorldDestructionProjectionRuntime.h"
#include "ReplicatedPlayerHealth.h"
#include "CombatDebugVisibility.h"
#include "Loading_BossValtanGeneration.h"
#include "EquipmentPresentationCatalog.h"
#include "EquipmentPresentationService.h"

// 서버가 보낸 순서대로 메인 스레드에서 객체의 생성·갱신·제거를 적용한다. 수신 스레드는 엔진 객체를 만지지 않는다.

NS_BEGIN(Engine)
class CTransform;
NS_END

NS_BEGIN(Client)
class CCharacter;
class CLoading_Character;
class CActorObject;
class CKoukuSaydon;
class CWaterpangActor;
class CValtan;
class CWorldSequenceObject;
class CDeployPropRuntime;
struct VALTAN_PATTERN_SOUND_SOURCE_RECEIPT;

/* 발탄 주 객체와 저작 도구가 같은 revision을 승인했는지 보관한다. 저장 후 실제 재생 객체의 갱신이 실패하면 다음 갱신 성공 또는 월드 초기화까지 Complete Play를 막는다. */
class CPrimaryValtanPresentationFreshnessGate final
{
public:
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldEntitySpawn (Revision에 spawned.PinnedDefinitionRevision 전달)
	void Admit(const LostArk::Shared::GameplayDataRevision& Revision, const string_view strStatus = {})
	{
		// 판단 1. Revision가 유효하지 않은 경우 이 단계에서 반환한다. Revision 값을 m_Revision에 기록한다.
		if (!Revision.Is_Valid())
		{
			Reject("Authoritative primary Valtan presentation admission supplied no immutable revision.");
			return;
		}
		m_isFresh = true;
		m_Revision = Revision;
		m_strStatus.assign(strStatus);
	}

	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Reset_World
	// false 값을 m_isFresh에 기록한다. strDiagnostic에 empty를 전달한다.
	void Reject(const string_view strDiagnostic)
	{
		m_isFresh = false;
		m_Revision = {};
		m_strStatus =
			strDiagnostic.empty() ? "Authoritative primary Valtan presentation reload failed." : string(strDiagnostic);
	}

	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Can_Play_PrimaryValtanPresentation
	// 서버가 지정한 유효 리비전과 최신 발탄 표현 캐시의 리비전이 일치해야 전체 재생을 허용한다.
	bool_t Can_Play(const LostArk::Shared::GameplayDataRevision& ExpectedRevision, string& strOutStatus) const
	{
		// 판단 1. 실패 시 누락·불일치·오래된 캐시의 이유를 출력한다.
		if (ExpectedRevision.Is_Valid() && m_isFresh && m_Revision == ExpectedRevision)
		{
			strOutStatus.clear();
			return true;
		}
		strOutStatus =
			!ExpectedRevision.Is_Valid()
				? "Complete Play is blocked because no valid Server-active presentation revision was supplied."
				: (m_isFresh
					   ? "Complete Play is blocked because the authoritative primary Valtan presentation cache belongs to a different immutable revision."
					   : "Complete Play is blocked because the authoritative primary Valtan presentation cache is stale. " +
							 m_strStatus);
		return false;
	}

private:
	bool_t m_isFresh = false;
	LostArk::Shared::GameplayDataRevision m_Revision{};
	string m_strStatus;
};

// Level presentation이 읽는 복제 player snapshot이다. NetEntityId가 identity이며
// nickname과 class는 Server spawn record에서만 오고 Character 수명은 소유하지 않는다.
// WorldPlayerChatBubbleView.cpp의 CWorldPlayerChatBubbleView::Render에서 지역 선언에 쓰고, PartyInteractionView.cpp의 CPartyInteractionView::Update에서 매개변수로 받는다.
struct REPLICATED_PLAYER_VIEW
{
	LostArk::Shared::PLAYER_ID iPlayerId = LostArk::Shared::INVALID_PLAYER_ID;
	LostArk::Shared::NET_ENTITY_ID iNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	CHARACTER_CLASS_ID eCharacterClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
	string strNickname;
	/* 서버가 복제한 장착 칭호다. INVALID면 비어 있고, 이름표가 CHonorTitleCatalog에서 표시 문구를 찾는다. */
	LostArk::Shared::HONOR_TITLE_ID iHonorTitleId = LostArk::Shared::INVALID_HONOR_TITLE_ID;
	bool_t isLocal = false;
	weak_ptr<CCharacter> pCharacter;
	LostArk::Shared::PLAYER_CONTROL_KIND eControlKind = LostArk::Shared::PLAYER_CONTROL_KIND::HUMAN;
};

// 로더 준비가 끝났을 때에도 같은 플레이어·세대의 직업 교체인지 확인할 조회 표본이다.
// Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ServerArena에서 지역 선언에 쓰고, ClientReplication.cpp의 CClientReplication::Try_Get_DeferredLocalCharacterClassReplacement에서 매개변수로 받는다.
struct DEFERRED_LOCAL_CHARACTER_CLASS_REPLACEMENT_VIEW final
{
	uint64_t iGeneration = 0u;
	LostArk::Shared::NET_ENTITY_ID iNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	CHARACTER_CLASS_ID eCharacterClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
	uint32_t iServerTick = 0u;
};

// 처리할 요청 없음, 새 외형 확정, 기존 외형으로 복구 가능, 월드 복구 필요를 호출자에게 구분해 돌려준다.
enum class DEFERRED_LOCAL_CHARACTER_CLASS_REPLACEMENT_RESULT : uint8_t
{
	NO_PENDING,
	COMMITTED,
	RECOVERED_FAILURE,
	FATAL_FAILURE
};

// 서버 틱·패턴 순번·단계 시작 시각을 함께 읽어 같은 공격의 다음 단계와 새 실행을 구별한다.
// ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot에서 지역 선언에 쓰고, MapEffectPlayer.cpp의 CMapEffectPlayer::Resolve_WorldSample에서 매개변수로 받는다.
struct VALTAN_PRESENTATION_STATE final
{
	bool_t isValid = false;
	LostArk::Shared::NET_ENTITY_ID iNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	uint32_t iServerTick = 0u;
	LostArk::Shared::WORLD_ENTITY_ACTION eAction = LostArk::Shared::WORLD_ENTITY_ACTION::END;
	string strArchetypeId;
	string strPatternId;
	string strActionId;
	uint32_t iPatternSequence = 0u;
	uint32_t iPatternStageIndex = 0u;
	LostArk::Shared::NET_ENTITY_ID iPatternTargetNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	LostArk::Shared::PORTAL_RUSH_ROUTE_SNAPSHOT PortalRushRoute;
	uint32_t iActionStartTick = 0u;
	LostArk::Shared::BOSS_COMBAT_SNAPSHOT BossCombat;
	float3_t vPosition = {};
	f32_t fYawDegrees = 0.f;
};

// 행동 ID가 같아도 시작 틱이 달라지면 새 재생이다. 마지막으로 소비한 두 값을 NPC마다 보관한다.
// CNpcActionPresentationRuntime::Is_NewActionEdge의 매개변수 형식으로 쓰인다.
struct NPC_ACTION_EDGE_STATE final
{
	string strLastActionId;
	uint32_t iLastActionStartTick = 0u;
	bool_t hasAppliedActionEdge = false;
};

// ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot에서 지역 선언에 쓰고, ClientReplication.h의 CNpcActionPresentationRuntime::Apply_Playback에서 매개변수로 받는다.
struct NPC_ACTION_PLAYBACK_REQUEST final
{
	string strClipName;
	bool_t isLoop = true;
	f32_t fPlaybackRate = 1.f;
	f32_t fBlendSeconds = 0.12f;
};

// CNpcActionPresentationRuntime::Apply_Playback에서 지역 선언에 쓰는 형식이다.
struct NPC_ACTION_PLAYBACK_RESULT final
{
	bool_t isPrimaryPlayed = false;
	bool_t isIdleFallbackAttempted = false;
	bool_t isIdleFallbackPlayed = false;
};

/* 일반 NPC의 행동 시작을 한 번만 재생한다. 모델 재생을 호출자가 제공하므로 선택 바인딩이 실패해도 해당 NPC만 대기 자세로 돌린다. 에스더의 연속 동작은 전용 복제 경로가 관리한다. */
class CNpcActionPresentationRuntime final
{
public:
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot (state에 iter->second.NpcActionEdge 전달)
	// state.strLastActionId, state.iLastActionStartTick 값을 조건식에서 대조해 허용 가능한 상태인지 검사한다.
	static bool_t Is_NewActionEdge(
		const NPC_ACTION_EDGE_STATE& state, const string_view actionId, const uint32_t iActionStartTick)
	{
		return !state.hasAppliedActionEdge || state.strLastActionId != actionId ||
			   state.iLastActionStartTick != iActionStartTick;
	}

	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot (actionId에 entity.strActionId 전달)
	static NPC_ACTION_PLAYBACK_REQUEST Resolve_Playback(
		const string_view actionId,
		const string& resolvedIdleClip,
		const NPC_PLACEMENT_PRESENTATION_ENTRY& placement,
		const map<string, vector<string>, std::less<>>* pLegacyActionClips)
	{
		NPC_ACTION_PLAYBACK_REQUEST request{};
		if (actionId.empty() || actionId == "npc.idle")
		{
			request.strClipName = resolvedIdleClip;
			return request;
		}
		if (actionId == "npc.move.walk")
		{
			request.strClipName = !placement.strWalkClip.empty() ? placement.strWalkClip : resolvedIdleClip;
			return request;
		}

		// 같은 행동이라도 배치별 속도·블렌드가 다를 수 있어 해당 배치의 저작 바인딩을 먼저 찾는다.
		const auto authored = placement.ActionBindings.find(actionId);
		// 판단 1. authored가 placement.ActionBindings의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (authored != placement.ActionBindings.end())
		{
			request.strClipName = authored->second.strClipName;
			request.isLoop = authored->second.isLoop;
			request.fPlaybackRate = authored->second.fPlaybackRate;
			request.fBlendSeconds = authored->second.fBlendSeconds;
			return request;
		}
		// 판단 2. 구형 배치에는 전용 바인딩이 없을 수 있다. 이때 제공된 이전 클립 목록의 첫 항목을 시도한다.
		if (nullptr != pLegacyActionClips)
		{
			const auto legacy = pLegacyActionClips->find(actionId);
			if (legacy != pLegacyActionClips->end() && !legacy->second.empty())
			{
				request.strClipName = legacy->second.front();
				request.isLoop = false;
			}
		}
		return request;
	}

	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot (resolvedIdleClip에 iter->second.strResolvedIdleClip 전달)
	// resolvedIdleClip 값을 인자 inOutCurrentClip에 기록한다. 반환할 result의 isIdleFallbackAttempted에 true를 기록한다.
	template <typename TRY_PLAY_ACTION, typename TRY_PLAY_IDLE>
	static NPC_ACTION_PLAYBACK_RESULT Apply_Playback(
		const NPC_ACTION_PLAYBACK_REQUEST& request,
		const string& resolvedIdleClip,
		TRY_PLAY_ACTION&& tryPlayAction,
		TRY_PLAY_IDLE&& tryPlayIdle,
		string& inOutCurrentClip)
	{
		NPC_ACTION_PLAYBACK_RESULT result{};
		result.isPrimaryPlayed = !request.strClipName.empty() && std::forward<TRY_PLAY_ACTION>(tryPlayAction)(request);
		if (result.isPrimaryPlayed)
		{
			inOutCurrentClip = request.strClipName;
			return result;
		}

		result.isIdleFallbackAttempted = true;
		result.isIdleFallbackPlayed = std::forward<TRY_PLAY_IDLE>(tryPlayIdle)(0.12f);
		inOutCurrentClip = resolvedIdleClip;
		return result;
	}

	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot (state에 iter->second.NpcActionEdge 전달)
	// state.iLastActionStartTick에 iActionStartTick 값을 기록한다.
	static void Commit_ActionEdge(
		NPC_ACTION_EDGE_STATE& state, const string_view actionId, const uint32_t iActionStartTick)
	{
		state.strLastActionId.assign(actionId);
		state.iLastActionStartTick = iActionStartTick;
		state.hasAppliedActionEdge = true;
	}
};

class CClientReplication final
{
public:
	// 레벨이 Initialize에 넘길 생성 정보다. 어떤 프로토타입을 조회하고 어느 레이어에 복제 객체를 넣을지 지정한다.
	// 같은 복제기를 베른과 아레나가 각자 준비한 맵·레이어와 함께 사용한다.
	// Level_Bern.cpp의 CLevel_Bern::Initialize에서 지역 선언에 쓰고, ClientReplication.cpp의 CClientReplication::Initialize에서 매개변수로 받는다.
	struct DESC
	{
		ComPtr<ID3D11Device> pDevice;
		ComPtr<ID3D11DeviceContext> pContext;
		uint32_t iPrototypeLevelIndex = 0;
		uint32_t iLayerLevelIndex = 0;
		/* LevelRegistry의 맵 ID로 로더가 등록한 내비게이션을 찾는다. 로컬 캐릭터의 지면 조준 미리보기가 이를 사용하며 실제 시전 허용 여부는 서버가 결정한다. */
		string strMapAreaId;
		wstring strPlayerLayerTag;
		wstring strWorldEntityLayerTag;
		CDeployPropRuntime* pDeployPropRuntime = nullptr;
		const CWorldDestructionProjectionDocument* pWorldDestructionProjection = nullptr;
		bool_t bDeferLocalCharacterClassReplacement = false;
		/* 서버의 지형 파괴 상태를 적용하기 전에 편집기에서 잠시 덮어쓴 벽 상태를 되돌린다. */
		function<bool_t(string&)> beforeWorldDestructionProjection;
		/* 신뢰성 있는 제거 패킷을 반영한 뒤 메인 스레드에서 호출한다. 레벨은 배치·원형 ID로 BGM 같은 후속 연출을 고른다. */
		function<void(string_view placementId, string_view archetypeId)> onWorldEntityDespawned;
	};

public:
	// 활성 레벨의 메인 스레드가 호출한다. 이 월드 세대의 수신 사건을 순서대로 적용하고,
	// 같은 세대에서는 실패 뒤에도 후속 사건과 잔여 연출을 처리한다. 개별 적용이나 모델 준비가 false였다면 false를 돌려준다.
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_Replication
	bool Update();
	// 레벨에서 포인터를 사용할 수 있을 때만 현재 커서에 가장 가까운 모델을 조회한다.
	// ClientReplication.cpp의 CClientReplication::Set_WorldCombatTargets에서 참조하는 자료형이다.
	struct WORLD_COMBAT_TARGET final
	{
		LostArk::Shared::NET_ENTITY_ID iBodyNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		shared_ptr<CWorldSequenceObject> object;
	};
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_EncounterSequences
	void Set_WorldCombatTargets(const vector<WORLD_COMBAT_TARGET>& targets);
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_Replication
	bool Has_PendingConnectionLoss() const;
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_Replication
	// 현재 m_hasFatalWorldDestructionFailure 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Has_FatalWorldDestructionFailure() const
	{
		return m_hasFatalWorldDestructionFailure;
	}
	// 호출 위치 · LevelTransitionService.cpp의 CLevelTransitionService::Request_LobbyAfterConnectionLoss
	void Acknowledge_ConnectionLoss();
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::~CLevel_ValtanArena
	void Reset();
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ServerArena
	bool Has_WorldEntity(string_view archetypeId) const;
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_Replication
	// m_strPendingPresentationFailure의 값을 출력 참조 outStatus로 옮긴다.
	bool Try_Consume_PresentationFailure(string& outStatus);
	/* 저작 변경은 현재 서버에 대응하는 주 발탄 객체에서 승인한다. 갱신이 거부되면 Boss Tool이 같은 세대로 Complete Play를 시작하지 못하게 기록한다. */
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Reload_PrimaryValtanPresentationAuthoring
	bool_t Reload_PrimaryValtanPresentationAuthoring(
		const LostArk::Shared::GameplayDataRevision& ExpectedRevision, string& strOutStatus);
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Reload_PrimaryValtanCombatObjectSoundCues
	bool_t Reload_PrimaryValtanCombatObjectSoundCues(
		const LostArk::Shared::GameplayDataRevision& ExpectedRevision, string& strOutStatus);
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Can_Play_PrimaryValtanPresentation
	bool_t Can_Play_PrimaryValtanPresentation(
		const LostArk::Shared::GameplayDataRevision& ExpectedRevision, string& strOutStatus) const;
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Get_PrimaryValtanPatternSoundSourceReceipt
	bool_t Get_PrimaryValtanPatternSoundSourceReceipt(
		VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& OutReceipt, string& strOutStatus) const;
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_WorldDestructionPresentation
	bool Try_Consume_WorldDestructionLiveEvent(LostArk::Shared::WORLD_DESTRUCTION_EVENT_WIRE& outEvent);
	/* F1이 변경한 디버그 표시 설정은 프로세스 공통이다. 연결이 끊겨도 각 레벨의 복제기는 revision을 확인해 반영한다. */
	// 대표 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Render (반환값을 bodyVisibility에 저장)
	static COMBAT_DEBUG_VISIBILITY_SNAPSHOT Get_GlobalCombatDebugVisibility();
	// 대표 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Render
	static void Set_GlobalCombatDebugVisibility(const COMBAT_DEBUG_VISIBILITY_SNAPSHOT& Visibility);

	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Reset_World
	// m_Registry.Resolve에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	shared_ptr<CCharacter> Get_LocalCharacter() const;
	// 카메라·표시 대상만 바꾼다. 플레이어 명령은 계속 로컬 캐릭터에 보낸다.
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_DeadScene
	bool_t Cycle_SpectateTarget();
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Bind_CameraToLocalCharacter
	bool_t Is_SpectateTargetDead() const;
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Reset_World
	void Reset_SpectateTarget();
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Get_CameraTarget
	// 관전 대상이 유효한 네트워크 엔티티 ID인지 확인해 현재 카메라가 관전 모드인지 판정한다.
	bool_t Is_Spectating() const
	{
		return m_iSpectateEntityId != LostArk::Shared::INVALID_NET_ENTITY_ID;
	}
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Get_CameraTarget (반환값을 character에 저장)
	shared_ptr<CCharacter> Get_CameraCharacter() const;
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Bind_CameraToLocalCharacter (반환값을 transform에 저장)
	shared_ptr<Engine::CTransform> Resolve_CameraTarget();
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Resolve_CameraTarget
	shared_ptr<Engine::CTransform> Get_CameraTarget() const;
	// 발탄·쿠크의 관전 HUD가 현재 카메라 대상을 읽는다. 반환 포인터는 다음 snapshot/despawn/reset까지만 유효하다.
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Get_KoukuWorldUISubjectId (반환값을 subject에 저장)
	const LostArk::Shared::PLAYER_SNAPSHOT* Get_CameraPlayerSnapshot() const;
	// 마리오의 월드 UI는 카메라 대상을 따른다. 참가자 명단과 서버 플레이어 상태는 전체를 유지한다.
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Render
	LostArk::Shared::NET_ENTITY_ID Get_KoukuWorldUISubjectId() const;
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Should_ShowMadnessGauge (entityId에 player.iNetEntityId 전달)
	bool_t Should_ShowKoukuPlayerWorldUI(LostArk::Shared::NET_ENTITY_ID entityId) const;
	// 호출 위치 · Level_KoukuSaydonArena.h의 CLevel_KoukuSaydonArena::Should_ShowDamageWorldUI
	bool_t Should_ShowKoukuDamageWorldUI(
		LostArk::Shared::NET_ENTITY_ID targetId, LostArk::Shared::PLAYER_ID sourcePlayerId) const;
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Has_DebugValtanBoss
	shared_ptr<CValtan> Find_PrimaryValtanPresentation() const;
	// Debug 도구가 특정 보스의 구체 표현 타입을 사용한다. 아직 복제되지 않은 보스는 null을 반환한다.
	// 호출 위치 · Level_KoukuSaydonArena.h의 CLevel_KoukuSaydonArena::Debug_FindArenaBoss
	shared_ptr<CKoukuSaydon> Find_ArenaBoss(string_view archetypeId) const;
	// 대표 호출 위치 · Level_Development.h의 CLevel_Development::Find_MapAuthoringNpc
	shared_ptr<CActorObject> Find_NpcPlacement(string_view placementId) const;
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ServerArena
	bool_t Try_Get_DeferredLocalCharacterClassReplacement(
		DEFERRED_LOCAL_CHARACTER_CLASS_REPLACEMENT_VIEW& OutView) const;
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Advance_DeferredClassPresentation (반환값을 CommitResult에 저장)
	DEFERRED_LOCAL_CHARACTER_CLASS_REPLACEMENT_RESULT
	Commit_DeferredLocalCharacterClassReplacement();
	// 호출 위치 · Level_KoukuSaydonArena.h의 CLevel_KoukuSaydonArena::Set_TargetedCombatPresentationPlayer
	// player 값을 m_pTargetedCombatPresentationPlayer에 보관한다.
	void Set_TargetedCombatPresentationPlayer(CKoukuSaydonPresentationPlayer* player)
	{
		m_pTargetedCombatPresentationPlayer = player;
	}
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_MadnessGauges
	// 출력 bosses의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
	void Collect_KoukuPresentationViews(
		vector<KOUKU_BOSS_PRESENTATION_VIEW>& bosses, vector<KOUKU_CARD_PRESENTATION_VIEW>& cards) const;
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_CardMazePresentation
	// 출력 targets의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
	void Collect_KoukuMazeTargets(vector<KOUKU_MAZE_TARGET_VIEW>& targets) const;
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Show_MvpResult
	void Collect_PlayerViews(vector<REPLICATED_PLAYER_VIEW>& outPlayers) const;
	/* 미니맵이 읽는 로컬 위치·방향, 생존 플레이어의 파티 여부, 보스 위치다. 위치 단위는 미터, yaw는 +Z에서 시계방향으로 잰 도다. */
	// MinimapView.cpp의 CMinimapView::Update에서 지역 선언에 쓰고, WorldMapWindowView.cpp의 CWorldMapWindowView::Update에서 매개변수로 받는다.
	struct MINIMAP_MARKER
	{
		f32_t fX = 0.f;
		f32_t fZ = 0.f;
		bool_t bParty = false;
	};
	/* 방의 방송 한 건에서 발신자와 본문을 함께 보관해 받은 순서대로 채팅창에 넘긴다. */
	// Level_Bern.h의 CLevel_Bern::Drain_ChatLines에서 참조하는 자료형이다.
	struct CHAT_LINE
	{
		string strNickname;
		string strText;
	};
	// PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_Minimap에서 지역 선언에 쓰고, MinimapView.cpp의 CMinimapView::Update에서 매개변수로 받는다.
	struct MINIMAP_MARKER_SNAPSHOT
	{
		bool_t hasLocal = false;
		f32_t fLocalX = 0.f;
		f32_t fLocalZ = 0.f;
		f32_t fLocalYawDegrees = 0.f;
		vector<MINIMAP_MARKER> Players;
		vector<MINIMAP_MARKER> Bosses;
		/* 월드맵이 WorldMapNpcSymbols.json의 배치 ID와 현재 살아 있는 NPC를 연결할 때 사용한다. */
		// ClientReplication.cpp의 CClientReplication::Collect_MinimapMarkers에서 지역 선언에 쓰는 형식이다.
		struct NPC_MARKER
		{
			f32_t fX = 0.f;
			f32_t fZ = 0.f;
			string strPlacementId;
		};
		vector<NPC_MARKER> Npcs;
	};
	// 대표 호출 위치 · Level_Bern.h의 CLevel_Bern::Collect_MinimapMarkers
	void Collect_MinimapMarkers(MINIMAP_MARKER_SNAPSHOT& outSnapshot) const;
	// 소유 객체의 m_ValtanPresentationState에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CLevel_ValtanArena::Update_CinematicCamera(Level_ValtanArena.cpp)
	const VALTAN_PRESENTATION_STATE& Get_ValtanPresentationState() const
	{
		return m_ValtanPresentationState;
	}
	// 소유 객체의 m_WorldPickupSnapshots에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CLevel_ValtanArena::Update_CinematicCamera(Level_ValtanArena.cpp)
	const vector<LostArk::Shared::WORLD_PICKUP_SNAPSHOT>& Get_WorldPickups() const
	{
		return m_WorldPickupSnapshots;
	}
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_WorldDestructionPresentation (반환값을 generation에 저장)
	// 이 객체에 저장된 m_iWorldDestructionPresentationGeneration 값을 반환한다.
	uint64_t Get_WorldDestructionPresentationGeneration() const
	{
		return m_iWorldDestructionPresentationGeneration;
	}
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Get_ArenaActiveState
	// m_WorldDestructionProjectionRuntime.Is_Synchronized에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Is_WorldDestructionSynchronized() const
	{
		return m_WorldDestructionProjectionRuntime.Is_Synchronized();
	}
	// m_WorldDestructionProjectionRuntime.Get_EncounterEpoch에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	uint32_t Get_WorldDestructionEncounterEpoch() const
	{
		return m_WorldDestructionProjectionRuntime.Get_EncounterEpoch();
	}
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_WorldDestructionPresentation
	// m_WorldDestructionProjectionRuntime.Get_ServerTick에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	uint32_t Get_WorldDestructionServerTick() const
	{
		return m_WorldDestructionProjectionRuntime.Get_ServerTick();
	}
	// m_WorldDestructionProjectionRuntime의 Get_GroupStates에서 얻은 값을 const 참조로 노출한다. 결과의 수명은 원래 소유 객체를 따른다.
	// 직접 호출 · CLevel_ValtanArena::Get_ArenaActiveState(Level_ValtanArena.cpp)
	const vector<LostArk::Shared::WORLD_DESTRUCTION_STATE_WIRE>& Get_WorldDestructionGroupStates() const
	{
		return m_WorldDestructionProjectionRuntime.Get_GroupStates();
	}
	/* 서버가 마지막으로 보낸 충돌·내비게이션 카운터다. 디버그 창은 클라이언트 벽 모양으로 통행 여부를 추측하지 않고 이 값을 읽는다. */
	// 직접 호출 · CLevel_ValtanArena::Get_ArenaActiveState(Level_ValtanArena.cpp)
	const LostArk::Shared::WORLD_DESTRUCTION_RUNTIME_DIAGNOSTICS& Get_WorldDestructionDiagnostics() const
	{
		return m_WorldDestructionDiagnostics;
	}
	/* 반복해서 쓰는 기둥 네 슬롯의 최신 상태다. 수신할 때마다 네 슬롯 전체를 교체한다. */
	// 직접 호출 · CLevel_ValtanArena::Apply_EncounterPropPresentation(Level_ValtanArena.cpp)
	const LostArk::Shared::S2C_ENCOUNTER_PROP_SYNC& Get_EncounterPropState() const
	{
		return m_EncounterPropState;
	}
	/* 서버가 현재 인벤토리 전체를 돌려주는 디버그 조회다. 이전 목록과 합치면 사라진 항목이 되살아나므로 통째로 교체한다. */
	const LostArk::Shared::S2C_INVENTORY_SNAPSHOT& Get_InventoryState() const
	{
		return m_InventoryState;
	}
	/* 마지막으로 받은 파티 초대를 한 번만 전달한다. 소비하기 전 새 초대가 도착하면 새 초대가 자리를 차지한다. */
	// 호출 위치 · PartyInteractionView.cpp의 CPartyInteractionView::Update
	bool Try_Consume_PartyInviteReceived(LostArk::Shared::S2C_PARTY_INVITE_RECEIVED& outInvite);
	/* 서버의 현재 파티 명단으로 전체를 교체한다. Members가 비면 파티에 속하지 않은 상태다. */
	// 직접 호출 · CLevel_Bern::Render(Level_Bern.cpp)
	const LostArk::Shared::S2C_PARTY_ROSTER& Get_PartyRoster() const
	{
		return m_PartyRoster;
	}
	// 소유 객체의 m_PlayerHealth에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CColosseumMatchView::IMPLEMENTATION::Update_Combat(ColosseumMatchView.cpp)
	const CReplicatedPlayerHealth& Get_PlayerHealth() const
	{
		return m_PlayerHealth;
	}
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Initialize 내부 람다
	LostArk::Shared::NET_ENTITY_ID Find_ItemTargetPlayerFromRay(
		const float3_t& origin, const float3_t& direction) const;
	/* 서버가 승인한 월드 시퀀스 시작을 수신 순서로 꺼내 같은 연출을 두 번 시작하지 않게 한다. */
	// 직접 호출 · CLevel_KoukuSaydonArena::Consume_OwnedWorldCue(Level_KoukuSaydonArena.cpp)
	const LostArk::Shared::S2C_KOUKUSAYDON_BUNDLE_STATE& Get_KoukuBundleState() const
	{
		return m_KoukuBundleState;
	}
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_EntryAssembly (반환값을 tick에 저장)
	// 이 객체에 저장된 m_iLastServerTick 값을 반환한다.
	uint32_t Get_LastServerTick() const
	{
		return m_iLastServerTick;
	}
	const LostArk::Shared::S2C_COLOSSEUM_MATCH_STATE& Get_ColosseumMatchState() const;
	// 대표 호출 위치 · Level_Development.cpp의 CLevel_Development::Render
	double Get_ColosseumServerTick() const;
	// 대표 호출 위치 · ColosseumLoadingView.h의 CColosseumLoadingView::Submit_Portraits
	bool Are_ColosseumCharactersReady() const;
	// 소유 객체의 m_strPendingPresentationFailure에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CLevel_Development::Render_ColosseumIntroControls(Level_Development.cpp)
	const string& Get_PlayerPresentationFailure() const
	{
		return m_strPendingPresentationFailure;
	}
	// 소유 객체의 m_KoukuRaidState에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CClientReplication::Collect_KoukuPresentationViews(ClientReplication.cpp)
	const LostArk::Shared::S2C_KOUKUSAYDON_RAID_STATE& Get_KoukuRaidState() const
	{
		return m_KoukuRaidState;
	}
	// 소유 객체의 m_KoukuRaidReply에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 위치 · CLevel_KoukuSaydonArena::Get_KoukuRaidReply(Level_KoukuSaydonArena.h).
	const LostArk::Shared::S2C_KOUKUSAYDON_RAID_STATE& Get_KoukuRaidReply() const
	{
		return m_KoukuRaidReply;
	}
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Reset_World
	void Expect_KoukuRaidReply(uint32_t requestSequence);
	// 대표 호출 위치 · Level_Development.cpp의 CLevel_Development::Update_WaterpangPresentation
	// 보류 중인 월드 시퀀스 재생 목록을 호출자에게 이동해 전달하고 원본 목록을 비워 중복 재생을 방지한다.
	vector<LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY> Consume_WorldSequencePlays()
	{
		auto pending = std::move(m_PendingWorldSequencePlays);
		m_PendingWorldSequencePlays.clear();
		return pending;
	}
	/* 현재 위치에서 서버가 제시한 상호작용 상자다. 서버가 제안을 거두거나 새 값으로 바꿀 때까지 조회할 수 있다. */
	const string& Get_InteractPromptTriggerId() const
	{
		return m_strInteractPromptTriggerId;
	}
	// 호출 위치 · PartyInteractionView.cpp의 CPartyInteractionView::Update_TransferNotice
	bool Try_Consume_PartyTransferResult(LostArk::Shared::S2C_PARTY_TRANSFER_RESULT& outResult);
	// 파티 레이드 입장 투표. 프롬프트 수신 시 Bern이 수락/거절 창을 열고, vote는
	// 진행/종료 통지다. 각 한 번만 소비된다(read-only view).
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Poll_RaidEntryVote
	bool Try_Consume_RaidEntryPrompt(LostArk::Shared::S2C_RAID_ENTRY_PROMPT& outPrompt);
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Poll_RaidEntryVote
	bool Try_Consume_RaidEntryVote(LostArk::Shared::S2C_RAID_ENTRY_VOTE& outVote);
	/* 도착 시각부터 CHAT_BUBBLE_DURATION 안에 있는 말풍선만 반환한다. 만료된 경우 false를 돌려주고 출력 문구를 유지한다. */
	// 호출 위치 · WorldPlayerChatBubbleView.cpp의 CWorldPlayerChatBubbleView::Render (netEntityId에 player.iNetEntityId 전달)
	bool Try_Get_ActiveChatBubble(LostArk::Shared::NET_ENTITY_ID netEntityId, string& outText) const;
	/* 지난 소비 이후의 방송을 도착 순으로 옮긴다. 보낸 사람도 서버 방송을 받으므로 자기 문구가 두 번 표시되지 않는다. */
	// 대표 호출 위치 · Level_Bern.h의 CLevel_Bern::Drain_ChatLines
	// m_PendingChatLines의 값을 출력 참조 outLines로 옮긴다.
	void Drain_ChatLines(vector<CHAT_LINE>& outLines);
	// 대표 호출 위치 · PartyInteractionView.cpp의 CPartyInteractionView::Update (반환값을 state에 저장)
	// 마지막으로 받은 가이드 상태를 빌려준다. 아직 수신한 상태가 없으면 nullptr다.
	const LostArk::Shared::S2C_GUIDE_STATE* Get_GuideState() const
	{
		return m_GuideState ? &*m_GuideState : nullptr;
	}

private:
	// Update의 반복마다 현재 레벨이 다음 사건을 꺼낼 수 있는지 확인한다.
	bool Owns_WorldInbound() const;
	// 사건은 호출 중에만 차용한다. 실패는 한 건의 결과이며 이후 사건 소비 여부는 Update가 결정한다.
	bool Apply_ReplicationEvent(const CLIENT_REPLICATION_EVENT& event);
	// 복원 거절 시 현재 슬롯을 보존하고 연결을 닫는다.
	void Apply_RestoreCharacterResult(const LostArk::Shared::S2C_RESTORE_CHARACTER_RESULT& result);
	// 개인 요청의 첫 회신, 최신 레이드 상태, 현재 실행의 표현 자료는 각각 다른 기준으로 갱신한다.
	void Apply_KoukuRaidState(const LostArk::Shared::S2C_KOUKUSAYDON_RAID_STATE& state);
	void Apply_KoukuBundleState(const LostArk::Shared::S2C_KOUKUSAYDON_BUNDLE_STATE& state);

	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Update
	void Sync_GlobalCombatDebugVisibility();
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Sync_GlobalCombatDebugVisibility
	void Apply_CombatDebugVisibility(const COMBAT_DEBUG_VISIBILITY_SNAPSHOT& Visibility);
#ifdef _DEBUG
	// ClientReplication.cpp의 CClientReplication::Load_CombatObjectHitAreaDebug에서 지역 선언에 쓰는 형식이다.
	struct COMBAT_OBJECT_HIT_AREA_DEBUG final
	{
		string strHitShape;
		bool_t bContact = false;
		f32_t fOuterRadiusM = 0.f;
		f32_t fInnerRadiusM = 0.f;
		f32_t fAngleDegrees = 0.f;
		f32_t fLengthM = 0.f;
		f32_t fHalfWidthM = 0.f;
		uint32_t iAtMs = 0u;
		uint32_t iRepeatCount = 0u;
		uint32_t iRepeatIntervalMs = 0u;
	};
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Draw_CombatObjectHitAreaDebug
	bool_t Load_CombatObjectHitAreaDebug(string& strOutStatus);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Update
	void Draw_CombatObjectHitAreaDebug();
#endif
	/* 서버의 형태로 몸체를 고른다. NORMAL은 직업 모델, CLOWN은 같은 직업을 유지한 쿠크 광대 모델이며 스킬 조회에는 원래 직업을 쓴다. */
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Commit_PlayerSpawn (characterClass에 spawned.eCharacterClass 전달)
	bool Create_Character(
		CHARACTER_CLASS_ID characterClass,
		LostArk::Shared::PLAYER_MADNESS_FORM madnessForm,
		string_view nickName,
		uint8_t voiceType,
		const string& appearanceJson,
		const float3_t& position,
		f32_t yawDegrees,
		bool_t isLocallyControlled,
		shared_ptr<CCharacter>& outCharacter);
	/* 장착 스냅샷의 머리·의상 조합을 외형 서비스에 전달한다. 실패해도 현재 몸체를 보존하고, 같은 조합을 매 틱 재시도하지 않는다. */
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_PlayerSnapshot
	void Apply_AvatarPresentation(
		LostArk::Shared::NET_ENTITY_ID iNetEntityId,
		CCharacter& character,
		const LostArk::Shared::PLAYER_SNAPSHOT& player);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot (serverTick에 snapshot.iServerTick 전달)
	bool Apply_PlayerSnapshot(
		const LostArk::Shared::PLAYER_SNAPSHOT& player,
		uint32_t serverTick,
		const vector<LostArk::Shared::WORLD_ENTITY_SNAPSHOT>& entities);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_PlayerSnapshot
	void Stage_PlayerPresentation(
		const LostArk::Shared::PLAYER_SNAPSHOT& player,
		uint32_t serverTick,
		const vector<LostArk::Shared::WORLD_ENTITY_SNAPSHOT>& entities);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Update
	bool Advance_PlayerAssetPreparation();
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_Spawn
	bool Commit_PlayerSpawn(const LostArk::Shared::S2C_PLAYER_SPAWNED& spawned);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_ReplicationEvent (spawned에 event.PlayerSpawned 전달)
	bool Apply_Spawn(const LostArk::Shared::S2C_PLAYER_SPAWNED& spawned);

	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_ReplicationEvent (despawned에 event.PlayerDespawned 전달)
	bool Apply_Despawn(const LostArk::Shared::S2C_PLAYER_DESPAWNED& despawned);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_ReplicationEvent (spawned에 event.WorldEntitySpawned 전달)
	bool Apply_WorldEntitySpawn(const LostArk::Shared::S2C_WORLD_ENTITY_SPAWNED& spawned);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_ReplicationEvent (despawned에 event.WorldEntityDespawned 전달)
	bool Apply_WorldEntityDespawn(const LostArk::Shared::S2C_WORLD_ENTITY_DESPAWNED& despawned);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Find_PrimaryValtanPresentation (iOwnerBossNetEntityId에 LostArk::Shared::INVALID_NET_ENTITY_ID 전달)
	bool_t Resolve_PrimaryValtan(
		string_view strArchetypeId,
		LostArk::Shared::NET_ENTITY_ID iOwnerBossNetEntityId,
		shared_ptr<CValtan>& pOutValtan,
		string& strOutStatus) const;
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldEntityDespawn (ownerBossNetEntityId에 despawned.iNetEntityId 전달)
	void Remove_DependentBossPresentations(LostArk::Shared::NET_ENTITY_ID ownerBossNetEntityId);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldEntitySpawn (ownerBossNetEntityId에 spawned.iNetEntityId 전달)
	bool_t Prepare_ValtanGhostPresentationPool(
		LostArk::Shared::NET_ENTITY_ID ownerBossNetEntityId,
		f32_t collisionRadius,
		const LostArk::Shared::GameplayDataRevision& revision,
		const VALTAN_PRESENTATION_GENERATION_RECEIPT& receipt,
		const shared_ptr<CValtan>& primaryValtan,
		string& strOutStatus);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldEntitySpawn (ownerBossNetEntityId에 spawned.iOwnerBossNetEntityId 전달)
	shared_ptr<CValtan> Checkout_ValtanGhostPresentation(
		LostArk::Shared::NET_ENTITY_ID ownerBossNetEntityId,
		f32_t collisionRadius,
		const LostArk::Shared::GameplayDataRevision& revision,
		const VALTAN_PRESENTATION_GENERATION_RECEIPT& receipt,
		const float3_t& position,
		f32_t yawDegrees,
		bool_t bHoldBodyHiddenUntilPatternSnapshot);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldEntitySpawn
	bool_t Checkin_ValtanGhostPresentation(const shared_ptr<CValtan>& valtan);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Checkin_ValtanGhostPresentation
	bool_t Retry_DeferredValtanGhostPresentationPoolRefresh(string& strOutStatus);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Reset_World
	void Clear_ValtanGhostPresentationPool();

	static string Find_BattleItemEffectId(string_view archetype);

	// 대표 호출 위치 · ClientReplication_WaterGun.cpp의 CClientReplication::Spawn_WaterGunProjectile (archetype에 spawned.strCombatObjectArchetypeId 전달)
	static const char* Find_WaterGunSlot(string_view archetype);

	// 대표 호출 위치 · ClientReplication_WaterGun.cpp의 CClientReplication::Apply_WaterGunImpact (archetype에 event.strCombatObjectArchetypeId 전달)
	static string Build_WaterGunEffectId(string_view archetype, const char* phase);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_CombatObjectSpawn (archetype에 spawned.strCombatObjectArchetypeId 전달)
	static bool Is_BattleItemProjectile(string_view archetype);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_CombatObjectPresentationEvent
	bool Apply_BattleItemImpact(const LostArk::Shared::S2C_COMBAT_OBJECT_PRESENTATION_EVENT& event);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Spawn_CombatObjectPresentation
	bool Spawn_BattleItemProjectile(
		const LostArk::Shared::S2C_COMBAT_OBJECT_SPAWNED& spawned,
		COMBAT_OBJECT_PRESENTATION_HANDLE& handle,
		string& status);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_PlayerSnapshot
	void Apply_BattleItemProtection(
		const LostArk::Shared::PLAYER_SNAPSHOT& player, uint32_t serverTick, const shared_ptr<CCharacter>& character);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_Despawn (entity에 despawned.iNetEntityId 전달)
	void Clear_BattleItemProtection(LostArk::Shared::NET_ENTITY_ID entity = LostArk::Shared::INVALID_NET_ENTITY_ID);
	// Apply_BattleItemProtection이 보호 효과를 표시한 캐릭터, 종료 서버 틱과 발생 ID를 기록한다. 약한 참조이므로 복제 캐릭터의 수명을 연장하지 않는다.
	struct BATTLE_ITEM_PROTECTION_PRESENTATION final
	{
		weak_ptr<CCharacter> owner;
		uint32_t endTick = 0u;
		string occurrence;
	};
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Spawn_CombatObjectPresentation
	bool Spawn_WaterGunProjectile(
		const LostArk::Shared::S2C_COMBAT_OBJECT_SPAWNED& spawned,
		COMBAT_OBJECT_PRESENTATION_HANDLE& handle,
		string& status);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_CombatObjectPresentationEvent
	bool Apply_WaterGunImpact(const LostArk::Shared::S2C_COMBAT_OBJECT_PRESENTATION_EVENT& event);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_PlayerSnapshot
	void Apply_WaterGunSpeed(
		const LostArk::Shared::PLAYER_SNAPSHOT& player, uint32_t serverTick, const shared_ptr<CCharacter>& character);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_Despawn (entity에 despawned.iNetEntityId 전달)
	void Clear_WaterGunSpeed(LostArk::Shared::NET_ENTITY_ID entity = LostArk::Shared::INVALID_NET_ENTITY_ID);
	map<pair<LostArk::Shared::NET_ENTITY_ID, uint32_t>, BATTLE_ITEM_PROTECTION_PRESENTATION> m_BattleItemProtection;
	// ClientReplication_WaterGun.cpp의 CClientReplication::Apply_WaterGunSpeed에서 지역 선언에 쓰는 형식이다.
	struct WATERGUN_SPEED_PRESENTATION final
	{
		weak_ptr<CCharacter> owner;
		weak_ptr<CWaterpangActor> npc;
		uint32_t endTick = 0u;
		string occurrence;
		uint64_t worldRootHandle = 0u;
	};
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Update
	void Update_WaterGunSpeedAnchors();
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_ReplicationEvent (spawned에 event.CombatObjectSpawned 전달)
	bool Apply_CombatObjectSpawn(const LostArk::Shared::S2C_COMBAT_OBJECT_SPAWNED& spawned);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_ReplicationEvent (event에 event.CombatObjectPresentation 전달)
	bool Apply_CombatObjectPresentationEvent(const LostArk::Shared::S2C_COMBAT_OBJECT_PRESENTATION_EVENT& event);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_ReplicationEvent (despawned에 event.CombatObjectDespawned 전달)
	bool Apply_CombatObjectDespawn(const LostArk::Shared::S2C_COMBAT_OBJECT_DESPAWNED& despawned);
	// 스냅샷의 NetEntityId로 이 레벨의 객체를 찾아 해당 서버 틱의 상태를 적용한다.
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_ReplicationEvent (snapshot에 event.WorldSnapshot 전달)
	bool Apply_WorldSnapshot(const LostArk::Shared::S2C_WORLD_SNAPSHOT& snapshot);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_ReplicationEvent (fullSync에 event.WorldDestructionFullSync 전달)
	bool Apply_WorldDestructionFullSync(const LostArk::Shared::S2C_WORLD_DESTRUCTION_FULL_SYNC& fullSync);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_ReplicationEvent (delta에 event.WorldDestructionDelta 전달)
	bool Apply_WorldDestructionDelta(const LostArk::Shared::S2C_WORLD_DESTRUCTION_DELTA& delta);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_ReplicationEvent (sync에 event.EncounterPropSync 전달)
	bool Apply_EncounterPropSync(const LostArk::Shared::S2C_ENCOUNTER_PROP_SYNC& sync);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_ReplicationEvent (snapshot에 event.InventorySnapshot 전달)
	bool Apply_InventorySnapshot(const LostArk::Shared::S2C_INVENTORY_SNAPSHOT& snapshot);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_ReplicationEvent (received에 event.PartyInviteReceived 전달)
	void Apply_PartyInviteReceived(const LostArk::Shared::S2C_PARTY_INVITE_RECEIVED& received);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_ReplicationEvent (roster에 event.PartyRoster 전달)
	// roster 값을 m_PartyRoster에 보관한다.
	void Apply_PartyRoster(const LostArk::Shared::S2C_PARTY_ROSTER& roster);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Update
	void Advance_GuideBubbles();
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_ReplicationEvent (prompt에 event.GuidePrompt 전달)
	void Apply_GuidePrompt(const LostArk::Shared::S2C_GUIDE_PROMPT& prompt);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_ReplicationEvent (state에 event.GuideState 전달)
	void Apply_GuideState(const LostArk::Shared::S2C_GUIDE_STATE& state);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_ReplicationEvent (received에 event.ChatReceived 전달)
	void Apply_ChatReceived(const LostArk::Shared::S2C_CHAT& received);
	map<LostArk::Shared::NET_ENTITY_ID, WATERGUN_SPEED_PRESENTATION> m_WaterGunSpeed;
	// 교체 실패 후 원래 캐릭터로 계속할 수 있는지, 레벨이 복구를 시작해야 하는지 구별한다.
	enum class CHARACTER_REPLACE_RESULT
	{
		REPLACED,
		RECOVERED_FAILURE,
		FATAL_FAILURE
	};
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_PlayerSnapshot (반환값을 replaceResult에 저장)
	CHARACTER_REPLACE_RESULT Replace_CharacterClass(const LostArk::Shared::PLAYER_SNAPSHOT& snapshot);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_PlayerSnapshot
	void Stage_LocalCharacterClassReplacement(const LostArk::Shared::PLAYER_SNAPSHOT& Snapshot, uint32_t iServerTick);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Initialize
	void Clear_DeferredLocalCharacterClassReplacement();

	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Update
	void Update_DeathPresentations();
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Reset
	void Reset_World();
	// 호출 위치 · CClientReplication::COMBAT_OBJECT_PRESENTATION_SINK::Spawn
	bool Spawn_CombatObjectPresentation(
		const LostArk::Shared::S2C_COMBAT_OBJECT_SPAWNED& spawned,
		COMBAT_OBJECT_PRESENTATION_HANDLE& outHandle,
		string& outStatus);
	// 호출 위치 · CClientReplication::COMBAT_OBJECT_PRESENTATION_SINK::Update
	// handle의 eKind·iValue 값을 입력으로 사용한다.
	bool Update_CombatObjectPresentation(
		COMBAT_OBJECT_PRESENTATION_HANDLE handle,
		const LostArk::Shared::COMBAT_OBJECT_SNAPSHOT& snapshot,
		uint32_t serverTick);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Release_CombatObjectPresentation
	// handle의 eKind·iValue 값을 입력으로 사용한다.
	void Stop_CombatObjectPresentation(COMBAT_OBJECT_PRESENTATION_HANDLE handle);
	// 호출 위치 · CClientReplication::COMBAT_OBJECT_PRESENTATION_SINK::Release
	// handle의 eKind·iValue 값을 입력으로 사용한다.
	void Release_CombatObjectPresentation(COMBAT_OBJECT_PRESENTATION_HANDLE handle);
	// ClientReplication.cpp의 CClientReplication::Reset_World에서 지역 선언에 쓰는 형식이다.
	struct COMBAT_OBJECT_PRESENTATION_SINK final
	{
		// message, outHandle, outStatus를 Owner의 Spawn_CombatObjectPresentation에 넘겨 그 결과를 반환한다.
		bool Spawn(
			const LostArk::Shared::S2C_COMBAT_OBJECT_SPAWNED& message,
			COMBAT_OBJECT_PRESENTATION_HANDLE& outHandle,
			string& outStatus)
		{
			return Owner.Spawn_CombatObjectPresentation(message, outHandle, outStatus);
		}
		// 전투 객체 표현 핸들과 복제 스냅샷을 소유 CClientReplication의 갱신 경로로 전달하고 결과를 반환한다.
		bool Update(COMBAT_OBJECT_PRESENTATION_HANDLE handle, const LostArk::Shared::COMBAT_OBJECT_SNAPSHOT& snapshot)
		{
			return Owner.Update_CombatObjectPresentation(handle, snapshot, serverTick);
		}
		// 전투 객체 표현 핸들에 대응하는 재생 중지를 소유 CClientReplication에 전달한다.
		void Stop(COMBAT_OBJECT_PRESENTATION_HANDLE handle)
		{
			Owner.Stop_CombatObjectPresentation(handle);
		}
		// 전투 객체 표현 핸들의 자원을 해제하도록 소유 CClientReplication에 전달한다.
		void Release(COMBAT_OBJECT_PRESENTATION_HANDLE handle)
		{
			Owner.Release_CombatObjectPresentation(handle);
		}
		CClientReplication& Owner;
		uint32_t serverTick = 0u;
	};

private:
	// 현재 레벨이 선택한 프로토타입·레이어와 맵 설정을 다음 패킷에도 사용한다.
	DESC m_Desc;
	wstring m_strLocalPlayerNavigationPrototypeTag;
	// 엔티티 ID를 슬롯과 세대가 들어 있는 핸들로 해석한다.
	// 객체가 사라져 빈 슬롯이 재사용돼도 이전 핸들로 새 캐릭터가 선택되지 않는다.
	CNetObjectRegistry m_Registry;
	// ClientReplication.cpp의 CClientReplication::Commit_PlayerSpawn에서 지역 선언에 쓰고, CClientReplication::Create_WaterpangNpcPlayer에서 매개변수로 받는다.
	struct WATERPANG_NPC_PLAYER_VIEW final
	{
		weak_ptr<CWaterpangActor> npc;
		string idleClip, runClip, attackClip, currentClip;
		uint32_t castTick = 0u;
	};
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Commit_PlayerSpawn
	// staged의 값을 출력 참조 out로 옮긴다.
	bool Create_WaterpangNpcPlayer(const LostArk::Shared::S2C_PLAYER_SPAWNED& spawned, WATERPANG_NPC_PLAYER_VIEW& out);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_PlayerSnapshot
	bool Update_WaterpangNpcPlayer(const LostArk::Shared::PLAYER_SNAPSHOT& player, uint32_t serverTick);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_Despawn (id에 despawned.iNetEntityId 전달)
	void Clear_WaterpangNpcPlayer(LostArk::Shared::NET_ENTITY_ID id);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Reset_World
	void Clear_WaterpangNpcPlayers();
	unordered_map<LostArk::Shared::NET_ENTITY_ID, WATERPANG_NPC_PLAYER_VIEW> m_WaterpangNpcPlayers;
	// 바로 표현할 수 없는 플레이어의 스냅샷, 해당 서버 틱과 부착 대상 정보를 엔티티 ID별로 보류한다.
	struct PENDING_PLAYER_PRESENTATION final
	{
		LostArk::Shared::PLAYER_SNAPSHOT Snapshot{};
		uint32_t ServerTick = 0u;
		// 부착을 나중에 적용할 때 필요한 손 소유자만 보관해 패킷 전체를 붙잡지 않는다.
		vector<LostArk::Shared::WORLD_ENTITY_SNAPSHOT> AttachmentOwners;
	};
	map<LostArk::Shared::NET_ENTITY_ID, LostArk::Shared::S2C_PLAYER_SPAWNED> m_PendingPlayerSpawns;
	map<LostArk::Shared::NET_ENTITY_ID, PENDING_PLAYER_PRESENTATION> m_PendingPlayerPresentations;
	map<LostArk::Shared::NET_ENTITY_ID, CHARACTER_CLASS_ID> m_FailedPlayerSpawnClasses;
	unique_ptr<CLoading_Character> m_pPlayerAssetPreparation;
	optional<CHARACTER_CLASS_ID> m_PreparingPlayerClass;
	unordered_set<uint8_t> m_FailedPlayerAssetClasses;
	// 레지스트리에서 로컬 캐릭터를 찾는 세대 포함 핸들이다. 슬롯을 재사용하면 옛 핸들은 무효다.
	OBJECT_HANDLE m_LocalCharacterHandle;
	LostArk::Shared::NET_ENTITY_ID m_iSpectateEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	shared_ptr<Engine::CTransform> m_pSpectateDeathTarget;
	bool_t m_bSpectateTargetWasAlive = false;
	bool m_isInitialized = false;
	uint64_t m_iOwnedWorldInboundGeneration = 0u;
	bool m_wasConnected = false;
	bool m_hasPendingConnectionLoss = false;
	bool m_hasFatalWorldDestructionFailure = false;
	// 마지막으로 적용한 서버 표본의 틱이다. 다음 표본의 순서를 검사하는 기준으로 쓴다.
	uint32_t m_iLastServerTick = 0;
	// 관전 가능한 두 아레나의 최신 전체 플레이어 상태다. 입력 identity와 별도로 owner thread에서만 소비한다.
	vector<LostArk::Shared::PLAYER_SNAPSHOT> m_CameraPlayerSnapshots;
	// ClientReplication.cpp의 CClientReplication::Stage_LocalCharacterClassReplacement에서 지역 선언에 쓰는 형식이다.
	struct DEFERRED_LOCAL_CHARACTER_CLASS_REPLACEMENT final
	{
		bool_t isPending = false;
		uint64_t iGeneration = 0u;
		uint32_t iServerTick = 0u;
		LostArk::Shared::PLAYER_SNAPSHOT Snapshot{};
	} m_DeferredLocalCharacterClassReplacement;
	uint64_t m_iNextDeferredLocalCharacterClassReplacementGeneration = 1u;
	string m_strPendingPresentationFailure;
	VALTAN_PRESENTATION_STATE m_ValtanPresentationState;
	vector<LostArk::Shared::WORLD_PICKUP_SNAPSHOT> m_WorldPickupSnapshots;
	CCombatObjectProjectionRuntime m_CombatObjectProjectionRuntime;
	// 활성 쿠크 레벨의 재생기는 앱이 소유한다. Reset_World에서 이 차용 포인터를 비운다.
	CKoukuSaydonPresentationPlayer* m_pTargetedCombatPresentationPlayer = nullptr;
	CWorldDestructionProjectionRuntime m_WorldDestructionProjectionRuntime;
	deque<LostArk::Shared::WORLD_DESTRUCTION_EVENT_WIRE> m_WorldDestructionLiveEvents;
	uint64_t m_iWorldDestructionPresentationGeneration = 0u;
	LostArk::Shared::WORLD_DESTRUCTION_RUNTIME_DIAGNOSTICS m_WorldDestructionDiagnostics{};
	LostArk::Shared::S2C_ENCOUNTER_PROP_SYNC m_EncounterPropState{};
	LostArk::Shared::S2C_INVENTORY_SNAPSHOT m_InventoryState{};
	bool m_hasPendingPartyInvite = false;
	LostArk::Shared::S2C_PARTY_INVITE_RECEIVED m_PendingPartyInvite{};
	LostArk::Shared::S2C_PARTY_ROSTER m_PartyRoster{};
	CReplicatedPlayerHealth m_PlayerHealth;
	bool m_hasPendingPartyTransferResult = false;
	LostArk::Shared::S2C_PARTY_TRANSFER_RESULT m_PendingPartyTransferResult{};
	bool m_hasPendingRaidEntryPrompt = false;
	LostArk::Shared::S2C_RAID_ENTRY_PROMPT m_PendingRaidEntryPrompt{};
	bool m_hasPendingRaidEntryVote = false;
	LostArk::Shared::S2C_RAID_ENTRY_VOTE m_PendingRaidEntryVote{};
	vector<LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY> m_PendingWorldSequencePlays;
	LostArk::Shared::S2C_KOUKUSAYDON_BUNDLE_STATE m_KoukuBundleState;
	LostArk::Shared::S2C_KOUKUSAYDON_RAID_STATE m_KoukuRaidState, m_KoukuRaidReply;
	uint32_t m_iKoukuRaidReplyRequestSequence = 0u;
	uint64_t m_iKoukuRaidReplyWorldGeneration = 0u;
	string m_strInteractPromptTriggerId;

	// ClientReplication.cpp의 CClientReplication::Apply_ChatReceived에서 참조하는 자료형이다.
	struct CHAT_BUBBLE_ENTRY
	{
		string strText;
		std::chrono::steady_clock::time_point ExpireAt;
	};
	static constexpr std::chrono::seconds CHAT_BUBBLE_DURATION{5};
	unordered_map<LostArk::Shared::NET_ENTITY_ID, CHAT_BUBBLE_ENTRY> m_ChatBubblesByNetEntityId;
	/* 채팅창이 없는 레벨에서도 수신 큐가 끝없이 늘지 않도록 보관량에 상한을 둔다. */
	static constexpr size_t MAX_PENDING_CHAT_LINES = 64;
	vector<CHAT_LINE> m_PendingChatLines;
	optional<LostArk::Shared::S2C_GUIDE_STATE> m_GuideState;
	unordered_map<LostArk::Shared::NET_ENTITY_ID, deque<LostArk::Shared::S2C_GUIDE_PROMPT>> m_PendingGuideBubbles;
	unordered_map<LostArk::Shared::NET_ENTITY_ID, uint32_t> m_GuidePromptSequences;
	/* 직전 스냅샷의 플레이어별 장착 칭호다. Collect_PlayerViews가 이름표에 전달한다. */
	unordered_map<LostArk::Shared::NET_ENTITY_ID, LostArk::Shared::HONOR_TITLE_ID> m_HonorTitleByNetEntityId;
	/* 플레이어별로 마지막에 시도한 머리·의상 조합을 보관한다. 제거 또는 몸체 교체 때 비워 새 몸체에 장비를 다시 입힌다. */
	unordered_map<LostArk::Shared::NET_ENTITY_ID, pair<string, string>> m_AppliedAvatarByNetEntityId;
	unordered_set<LostArk::Shared::NET_ENTITY_ID> m_FailedAvatarPresentations;
	/* 첫 외형 적용 때 Data/Actors/EquipmentPresentationCatalog.json에서 선언을 읽는다. */
	CEquipmentPresentationCatalog m_EquipmentCatalog;
	unique_ptr<CEquipmentPresentationService> m_pEquipmentPresentation;
	bool_t m_isEquipmentCatalogLoaded = false;
	bool_t m_isEquipmentCatalogLoadAttempted = false;
	COMBAT_DEBUG_VISIBILITY_SNAPSHOT m_CombatDebugVisibility{};
#ifdef _DEBUG
	bool_t m_isCombatObjectHitAreaDebugLoadAttempted = false;
	unordered_map<string, vector<COMBAT_OBJECT_HIT_AREA_DEBUG>> m_CombatObjectHitAreasByArchetype;
#endif

	// ClientReplication.cpp의 CClientReplication::Apply_WorldEntitySpawn에서 지역 선언에 쓰고, CClientReplication::Ensure_ValtanPresentationRevision에서 매개변수로 받는다.
	struct WORLD_ENTITY_PRESENTATION
	{
		LostArk::Shared::WORLD_ENTITY_SNAPSHOT KoukuSnapshot{};
		LostArk::Shared::NET_ENTITY_ID iOwnerBossNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		LostArk::Shared::WORLD_ENTITY_KIND eKind = LostArk::Shared::WORLD_ENTITY_KIND::END;
		string strPlacementId;
		string strArchetypeId;
		string strEncounterId;
		string strCurrentClip;
		/* 생성할 때 검증한 배치 연결을 복사해 이 엔티티가 살아 있는 동안 같은 연출 정의를 쓴다. */
		string strResolvedIdleClip;
		NPC_PLACEMENT_PRESENTATION_ENTRY NpcPresentation;
		NPC_ACTION_EDGE_STATE NpcActionEdge;
		MONSTER_PRESENTATION_ACTION_STATE MonsterActionState;
		string strActiveActionId;
		uint32_t iKoukuActionStartTick = 0u;
		size_t iActionClipIndex = 0u;
		uint32_t iPatternSequence = 0u;
		uint32_t iPatternStageIndex = 0u;
		ESTHER_ACTION_SOUND_PLAYBACK_STATE EstherActionSoundState;
		f32_t fCollisionRadius = 0.f;
		/* 서버가 지정한 실행 revision과 CValtan이 승인한 표현 세대를 각각 보관한다. 구조가 맞지 않으면 거절한 revision을 기록한다. 준비 중 잠금 경합은 그 기록을 남기지 않아 다음 표본에서 같은 실행을 재시도할 수 있다. */
		LostArk::Shared::GameplayDataRevision PinnedDefinitionRevision{};
		LostArk::Shared::GameplayDataRevision AdmittedPresentationRevision{};
		LostArk::Shared::GameplayDataRevision RejectedPresentationRevision{};
		bool_t bPresentationIsolated = false;
		bool_t bUsesValtanGhostPool = false;
		weak_ptr<CActorObject> pActor;
		weak_ptr<CValtan> pValtan;
	};
	// 전투 몸체의 네트워크 엔티티 ID와 화면의 월드 시퀀스 객체를 연결한다. 표시 객체를 약한 참조로만 잡는다.
	struct WORLD_COMBAT_PRESENTATION final
	{
		LostArk::Shared::NET_ENTITY_ID iBodyNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		weak_ptr<CWorldSequenceObject> object;
	};
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Reload_PrimaryValtanPresentationAuthoring
	WORLD_ENTITY_PRESENTATION* Find_ValtanPresentation(const shared_ptr<CValtan>& pValtan);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot (Presentation에 iter->second 전달)
	bool_t Ensure_ValtanPresentationRevision(
		WORLD_ENTITY_PRESENTATION& Presentation,
		const shared_ptr<CValtan>& pValtan,
		const LostArk::Shared::GameplayDataRevision& ExpectedRevision,
		bool_t bIsPrimary,
		string& strOutStatus);
	vector<WORLD_COMBAT_PRESENTATION> m_WorldCombatTargets;
	unordered_set<LostArk::Shared::NET_ENTITY_ID> m_PendingWorldCombatHits;
	unordered_map<LostArk::Shared::NET_ENTITY_ID, WORLD_ENTITY_PRESENTATION> m_WorldEntities;
	static constexpr size_t VALTAN_GHOST_PRESENTATION_POOL_CAPACITY = 4u;
	// ClientReplication.cpp의 CClientReplication::Prepare_ValtanGhostPresentationPool에서 지역 선언에 쓰고, CClientReplication::Checkin_ValtanGhostPresentation에서 매개변수로 받는다.
	struct VALTAN_GHOST_PRESENTATION_POOL_SLOT final
	{
		LostArk::Shared::NET_ENTITY_ID iOwnerBossNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		f32_t fCollisionRadius = 0.f;
		LostArk::Shared::GameplayDataRevision AdmittedPresentationRevision{};
		VALTAN_PRESENTATION_GENERATION_RECEIPT AdmittedPresentationReceipt;
		shared_ptr<CValtan> pValtan;
		bool_t bCheckedOut = false;
	};
	vector<VALTAN_GHOST_PRESENTATION_POOL_SLOT> m_ValtanGhostPresentationPool;
	// ClientReplication.cpp의 CClientReplication::Retry_DeferredValtanGhostPresentationPoolRefresh에서 지역 선언에 쓰는 형식이다.
	struct DEFERRED_VALTAN_GHOST_PRESENTATION_POOL_REFRESH final
	{
		bool_t bPending = false;
		LostArk::Shared::NET_ENTITY_ID iOwnerBossNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		f32_t fCollisionRadius = 0.f;
		LostArk::Shared::GameplayDataRevision PresentationRevision{};
		VALTAN_PRESENTATION_GENERATION_RECEIPT PresentationReceipt;
		weak_ptr<CValtan> pPrimaryValtan;
	};
	DEFERRED_VALTAN_GHOST_PRESENTATION_POOL_REFRESH
	m_DeferredValtanGhostPresentationPoolRefresh;
	VALTAN_PRESENTATION_GENERATION_RECEIPT
	m_RejectedValtanGhostPoolReceipt;
	CPrimaryValtanPresentationFreshnessGate m_PrimaryValtanJoinedPresentationFreshness;
	CPrimaryValtanPresentationFreshnessGate m_PrimaryValtanCombatObjectSoundFreshness;
	/* 사망 후 남은 연출은 기존 레이어가 수명을 관리한다. 네트워크 레지스트리에서는 이미 제거됐다. */
	vector<weak_ptr<CValtan>> m_DeathPresentations;

public:
	CClientReplication();
	~CClientReplication();
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Ready_ServerGameplay
	bool Initialize(const DESC& desc);
};
NS_END
