#pragma once

#include "Server_Defines.h"
#include "ServerPlayer.h"
#include "WorldBootstrap.h"

NS_BEGIN(LostArk::Server)

class CGameRoom;
class CServerNavigation;
struct TRIGGER_ROOM_ACTIONS;

using LostArk::Shared::CHARACTER_CLASS_ID;

// 주요 사용처 · CServerTriggerSystem::Activate_Here, CServerTriggerSystem::Activate_Interact
struct SERVER_WORLD_TRANSFER_REQUEST final
{
	SESSION_ID iSessionId = INVALID_SESSION_ID;
	LostArk::Shared::WORLD_ID eTargetWorldId = LostArk::Shared::WORLD_ID::END;
	CHARACTER_CLASS_ID eCharacterClass = CHARACTER_CLASS_ID::END;
	string strNickName;
	uint8_t iVoiceType = LostArk::Shared::MIN_VOICE_TYPE;
	string strAppearanceJson;
	// Worn honor title, re-applied by the target room's admission.
	LostArk::Shared::HONOR_TITLE_ID iHonorTitleId = LostArk::Shared::INVALID_HONOR_TITLE_ID;
	/* 리더가 앞선 하나의 party batch다. room thread가 모든 target 입장을 준비한 뒤 source 퇴장을 처리한다. */
	vector<SESSION_ID> PartyBatchSessionIds;
	// Colosseum match 입장 여부다. 승인된 좌석 순서는 짝수 index가 A팀, 홀수가 B팀이다.
	bool bColosseumMatch = false;
	uint32_t iPartyRequestSequence = 0u;
	/* Empty picks the target world's usual free PLAYER_SPAWN placement
		(Stage_PlayerEntry's default). Non-empty names ANY placement id in the
		target world's own bootstrap (of any kind, not just PLAYER_SPAWN) whose
		position/yaw is used directly instead -- e.g. Valtan's own "돌아가기"
		return trip lands the player next to Bern's Valtan-entry guide NPC
		rather than a generic spawn point. */
	string strSpawnPlacementOverrideId;
	string strRaidReturnNpcPlacementId;
	/* Empty means "grant the default fresh-entry loadout" (Stage_PlayerEntry's
		3 starting potions), same as any other world entry. Non-empty replaces
		that grant with these exact items -- Handle_ReturnToBern populates this
		from the departing player's live Valtan inventory so clear rewards
		survive the "돌아가기" trip back to Bern instead of being silently reset. */
	vector<LostArk::Shared::INVENTORY_ITEM_SNAPSHOT> CarriedInventory;
	/* The purse, carried under the same rule as CarriedInventory. */
	SERVER_PURSE CarriedPurse;
};

/* player별 상호작용 제안의 변경이다. room이 Client prompt로 변환해 전달한다. */
// 주요 사용처 · CServerTriggerSystem::Evaluate_Entries, CGameRoom::Update_TriggersAndTransfers(GameRoom_FixedTick.cpp)
struct SERVER_INTERACT_PROMPT_EDGE final
{
	LostArk::Shared::PLAYER_ID iPlayerId = 0;
	string strTriggerPlacementId;
	bool bAvailable = false;
};

/* 특정 이동 진입의 허용·중단 정책은 room이 소유한다. RETRY_WHILE_INSIDE면 겹쳐 있는 동안 다시 시도할 수 있다. */
enum class SERVER_TRIGGER_MOVE_ENTRY_RESULT
{
	USE_DEFAULT,
	STARTED,
	RETRY_WHILE_INSIDE
};

// 독립 실행에서는 호출자가 판정과 이동의 소유자다. 트리거는 한 번의 처리 동안만 참조를 빌린다.
class ITriggerTarget
{
public:
	virtual ~ITriggerTarget() = default;
	virtual bool Activate_TriggerTarget(WORLD_TRIGGER_ACTION_KIND kind, const string& id) const = 0;
};

class ITriggerMove
{
public:
	virtual ~ITriggerMove() = default;
	virtual SERVER_TRIGGER_MOVE_ENTRY_RESULT Begin_MarioTriggerMove(
		const WORLD_BOOTSTRAP_PLACEMENT& placement, SERVER_PLAYER& player, uint32_t tick) const = 0;
};

class ITriggerLog
{
public:
	virtual ~ITriggerLog() = default;
	virtual void Write_TriggerLog(const string& line) = 0;
};

using SERVER_TRIGGER_TARGET_HANDLER = function<bool(WORLD_TRIGGER_ACTION_KIND, const string&)>;
using SERVER_TRIGGER_MOVE_ENTRY_HANDLER =
	function<SERVER_TRIGGER_MOVE_ENTRY_RESULT(const WORLD_BOOTSTRAP_PLACEMENT&, SERVER_PLAYER&, uint32_t)>;

/* world의 F1 wave 버튼과 trigger·spawn group을 연결한다. room은 이 표로 trigger 자동 발동 억제와 재소환 대상을 함께 결정한다. */
// 사용처 · CGameRoom::Handle_DebugResummonWaveMonsters(GameRoom_PartyWorld.cpp)
struct WAVE_MONSTER_BUTTON_ROW final
{
	LostArk::Shared::WORLD_ID eWorld;
	LostArk::Shared::WAVE_MONSTER_BUTTON eButton;
	const char* pTriggerPlacementId;
	const char* pSpawnGroupId;
};

// 룸이 소유한 trigger 배치와 플레이어별 진입·G 입력 상태를 비교해 실행할 동작과 이동 요청을 만든다.
// 실제 월드 전환은 요청을 받은 ServerApp·GameRoom이 승인하고, 이 객체는 겹침과 재발동 상태를 유지한다.
class CServerTriggerSystem final
{
public:
	bool Update_PlayerMotion(SERVER_PLAYER& player, float fixedDeltaSeconds) const;
	// 호출 · CGameRoom::Update_TriggersAndTransfers(GameRoom_FixedTick.cpp)
	void Evaluate_Entries(
		CGameRoom& room,
		map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
		uint32_t actionStartTick,
		vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers,
		vector<SERVER_INTERACT_PROMPT_EDGE>& outPromptEdges);
	/* 지정한 G 전용 상자를 현재 Server 위치·생존·debounce로 검사한다. 이동 상자는 자동 진입과 같은 room handler를 거쳐 G 입력으로 입장 정책을 우회하지 못하게 한다. */
	// 호출 · CGameRoom::Handle_InteractTrigger(GameRoom_PartyWorld.cpp)
	bool Activate_Interact(
		CGameRoom& room,
		LostArk::Shared::PLAYER_ID playerId,
		const string& triggerPlacementId,
		map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
		uint32_t actionStartTick,
		vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers);
	/* Server 위치에서 겹친 G 전용 상자를 실행하고 성공 개수를 반환한다. 자동 발동·억제·소진 상자는 제외하며 성공했을 때만 debounce tick을 기록한다. */
	// 호출 · CGameRoom::Handle_InteractTrigger(GameRoom_PartyWorld.cpp)
	uint32_t Activate_Here(
		CGameRoom& room,
		LostArk::Shared::PLAYER_ID playerId,
		map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
		uint32_t actionStartTick,
		vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers);

	// 룸 없이 동작하는 계약 검사에서 타깃 활성화 결과와 이동 허용 여부를 지정한다.
	void Evaluate_Entries(
		map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
		uint32_t actionStartTick,
		vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers,
		const SERVER_TRIGGER_TARGET_HANDLER& activateTarget,
		vector<SERVER_INTERACT_PROMPT_EDGE>& outPromptEdges,
		const SERVER_TRIGGER_MOVE_ENTRY_HANDLER& moveEntry = {});
	bool Activate_Interact(
		LostArk::Shared::PLAYER_ID playerId,
		const string& triggerPlacementId,
		map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
		uint32_t actionStartTick,
		vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers,
		const SERVER_TRIGGER_TARGET_HANDLER& activateTarget,
		const SERVER_TRIGGER_MOVE_ENTRY_HANDLER& moveEntry = {});
	uint32_t Activate_Here(
		LostArk::Shared::PLAYER_ID playerId,
		map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
		uint32_t actionStartTick,
		vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers,
		const SERVER_TRIGGER_TARGET_HANDLER& activateTarget,
		const SERVER_TRIGGER_MOVE_ENTRY_HANDLER& moveEntry = {});

	// 독립 검사에서도 활성화와 이동의 소유자를 첫 인자로 명시한다.
	void Evaluate_Entries(
		const ITriggerTarget& target,
		map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
		uint32_t actionStartTick,
		vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers,
		vector<SERVER_INTERACT_PROMPT_EDGE>& outPromptEdges);
	void Evaluate_Entries(
		const ITriggerMove& movement,
		map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
		uint32_t actionStartTick,
		vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers,
		vector<SERVER_INTERACT_PROMPT_EDGE>& outPromptEdges);
	bool Activate_Interact(
		const ITriggerTarget& target,
		LostArk::Shared::PLAYER_ID playerId,
		const string& triggerPlacementId,
		map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
		uint32_t actionStartTick,
		vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers);
	bool Activate_Interact(
		const ITriggerMove& movement,
		LostArk::Shared::PLAYER_ID playerId,
		const string& triggerPlacementId,
		map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
		uint32_t actionStartTick,
		vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers);
	uint32_t Activate_Here(
		const ITriggerTarget& target,
		LostArk::Shared::PLAYER_ID playerId,
		map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
		uint32_t actionStartTick,
		vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers);

	/* Initialize 전에 world를 설정해 AUTO_ENTRY_RULES를 선택한다. 미설정이면 world 공통 자동 동작만 적용한다. */
	// 호출 · CGameRoom::CGameRoom(GameRoom.cpp)
	void Set_WorldId(const LostArk::Shared::WORLD_ID worldId);

	/* 발동 ID·player·ENTER/KEY를 sink에 전달한다. 출력 위치와 I/O는 room이 정한다. */
	// 호출 · CGameRoom::CGameRoom(GameRoom.cpp)
	// 참조를 등록한 호출자가 로그를 쓰는 마지막 트리거 처리까지 수신자를 유지한다.
	void Set_FireLog(ITriggerLog& log);

	void Set_FireLog(function<void(const string&)> sink);

	// 룸 소유 내비게이션은 이 트리거 시스템보다 오래 유지된다. 샘플링이 실패하면 배치의 높이를 유지한다.
	void Set_Navigation(const CServerNavigation& navigation);

	// 독립 검사에서 내비게이션 파일 없이 성공·실패하는 지면을 지정한다.
	void Set_GroundSampler(function<bool(float, float, float&)> sampler);

	/* 기본 Initialize는 isTriggerOnce를 지워 player들이 반복 사용할 수 있게 한다. latch 자체를 검사하는 test는 초기화 전에 보존을 선택한다. */
	// 호출 · CGameRoom::Apply_DebugReturnToKoukuStart(GameRoom_KoukuPlayerCommands.cpp)
	void Set_HonourTriggerOnce(const bool honour);

	/* 지정한 wave 상자의 자동 발동·G 제안·G 실행을 F1 버튼에 넘긴다. 다른 상자와 Debug_Activate는 유지하며 Release room에서는 이 억제를 설정하지 않는다. */
	// 호출 · CGameRoom::CGameRoom(GameRoom.cpp)
	void Set_SuppressWaveMonsterTriggers(const bool suppress);

	/* world·button에 대응하는 정적 행을 차용한다. 없으면 nullptr다. */
	static const WAVE_MONSTER_BUTTON_ROW* Find_WaveMonsterButton(
		LostArk::Shared::WORLD_ID worldId, LostArk::Shared::WAVE_MONSTER_BUTTON button);
	/* world·상자 ID뿐 아니라 단일 spawn-group 활성화 action까지 표와 같은지 검사한다. */
	static bool Is_WaveMonsterTrigger(LostArk::Shared::WORLD_ID worldId, const WORLD_BOOTSTRAP_PLACEMENT& placement);
	void Remove_Player(LostArk::Shared::PLAYER_ID playerId);
	void Reset_SequenceActivation(const string& instanceId);
	LostArk::Shared::DEBUG_WORLD_PLAYBACK_RESULT Debug_Activate(
		CGameRoom& room,
		LostArk::Shared::PLAYER_ID playerId,
		const string& triggerId,
		bool replay,
		map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
		uint32_t tick,
		vector<SERVER_WORLD_TRANSFER_REQUEST>& transfers);
	LostArk::Shared::DEBUG_WORLD_PLAYBACK_RESULT Debug_Activate(
		LostArk::Shared::PLAYER_ID playerId,
		const string& triggerId,
		bool replay,
		map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
		uint32_t tick,
		vector<SERVER_WORLD_TRANSFER_REQUEST>& transfers,
		const ITriggerTarget& target);
	static bool Contains_Placement(const WORLD_BOOTSTRAP_PLACEMENT& box, const SERVER_PLAYER& player);
	/* Server가 검증한 저작 이동을 시작한다. trigger·Debug jump가 같은 motion·snapshot 상태를 사용한다. */
	static bool Begin_MovePlayer(SERVER_PLAYER& player, const WORLD_TRIGGER_ACTION& action, uint32_t actionStartTick);
	bool Place_PlayerAtValtanTestBait(SERVER_PLAYER& player, uint32_t actionStartTick) const;

	// 검사 호출 · CServerGameplayContractRunner::Run_WorldTriggers(ServerGameplayContractTests_WorldTriggers.cpp)
	size_t Get_TriggerCount() const
	{
		return m_Triggers.size();
	}
	/* 한 player의 G 활성화 간격은 30Hz 기준 9tick=0.3초다. */
	static constexpr uint32_t KEY_ACTIVATION_DEBOUNCE_TICKS = 9u;

private:
	LostArk::Shared::DEBUG_WORLD_PLAYBACK_RESULT Debug_ActivateTarget(
		LostArk::Shared::PLAYER_ID playerId,
		const string& triggerId,
		bool replay,
		map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
		uint32_t tick,
		vector<SERVER_WORLD_TRANSFER_REQUEST>& transfers,
		const TRIGGER_ROOM_ACTIONS& actions);

	// 저작된 트리거 정의와 직전까지 안에 있던 플레이어 집합을 방에서 보관한다. 새 진입과 한 번만 발화하는 트리거를 구분한다.
	struct RUNTIME_TRIGGER
	{
		WORLD_BOOTSTRAP_PLACEMENT Definition;
		unordered_set<LostArk::Shared::PLAYER_ID> PlayersInside;
		/* Inert unless Set_HonourTriggerOnce kept isTriggerOnce at load. */
		bool hasFired = false;
	};

	void Evaluate_PlayerEntries(
		const TRIGGER_ROOM_ACTIONS& room,
		map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
		uint32_t actionStartTick,
		vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers,
		vector<SERVER_INTERACT_PROMPT_EDGE>& outPromptEdges);
	bool Activate_Placement(
		const TRIGGER_ROOM_ACTIONS& room,
		LostArk::Shared::PLAYER_ID playerId,
		const string& triggerPlacementId,
		map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
		uint32_t actionStartTick,
		vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers);
	uint32_t Activate_Overlaps(
		const TRIGGER_ROOM_ACTIONS& room,
		LostArk::Shared::PLAYER_ID playerId,
		map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
		uint32_t actionStartTick,
		vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers);

	static bool Contains(const RUNTIME_TRIGGER& trigger, const SERVER_PLAYER& player);
	static bool Build_ValtanStageBypassMove(const string& triggerPlacementId, WORLD_TRIGGER_ACTION& outAction);
	/* 자동 진입과 상호작용이 공유하는 저작 action의 Server 상태 적용 경계다. */
	bool Run_Action(
		RUNTIME_TRIGGER& trigger,
		SERVER_PLAYER& player,
		uint32_t actionStartTick,
		vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers,
		const TRIGGER_ROOM_ACTIONS& room) const;
	/* 활성 Stage_Boss_ArenaEntry 상자 중심으로 player를 보낸다. 상자가 없거나 이동 불가 상태면 false다. */
	bool Place_PlayerAtValtanArenaEntry(SERVER_PLAYER& player, uint32_t actionStartTick) const;
	void Log_Fire(const RUNTIME_TRIGGER& trigger, LostArk::Shared::PLAYER_ID playerId, const char* pSource) const;
	/* requiresInteract는 자동 발동하지 않는다. 그 외는 world·action·ID prefix 규칙을 검사하며 Debug 우회 이동은 G 입력을 기다린다. */
	bool Fires_OnEntry(const RUNTIME_TRIGGER& trigger) const;
	/* 해당 room이 F1에 넘긴 wave 상자일 때만 억제한다. */
	bool Is_WaveMonsterSuppressed(const RUNTIME_TRIGGER& trigger) const;
	/* G 입력에서 원래 action 또는 Debug Valtan 지름길 이동을 실행한다. */
	bool Run_Trigger(
		RUNTIME_TRIGGER& trigger,
		SERVER_PLAYER& player,
		uint32_t actionStartTick,
		vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers,
		const TRIGGER_ROOM_ACTIONS& room) const;
	/* room 소유 이동 상자는 자동 진입과 같은 입장 handler를 거친다. 그 외에는 기존 Run_Trigger를 사용한다. */
	bool Run_KeyTrigger(
		RUNTIME_TRIGGER& trigger,
		SERVER_PLAYER& player,
		uint32_t actionStartTick,
		vector<SERVER_WORLD_TRANSFER_REQUEST>& outTransfers,
		const TRIGGER_ROOM_ACTIONS& room) const;
	bool Is_KeyDebounced(LostArk::Shared::PLAYER_ID playerId, uint32_t tick) const;
	static bool Build_WorldTransfer(
		const SERVER_PLAYER& player,
		const WORLD_TRIGGER_ACTION& action,
		SERVER_WORLD_TRANSFER_REQUEST& outTransfer,
		LostArk::Shared::WORLD_ID fromWorldId = LostArk::Shared::WORLD_ID::END);

private:
	vector<RUNTIME_TRIGGER> m_Triggers;
	bool m_bDebugValtanStageBypass = false;
	bool m_bHonourTriggerOnce = false;
	bool m_bSuppressWaveMonsterTriggers = false;
	LostArk::Shared::WORLD_ID m_eWorldId = LostArk::Shared::WORLD_ID::END;
	/* Tick of each player's last accepted G activation (debounce). */
	unordered_map<LostArk::Shared::PLAYER_ID, uint32_t> m_LastKeyActivationTick;
	/* Bern에서 TRIGGER_MOVE 중인 player를 기억해 착지한 tick을 감지한다. */
	unordered_set<LostArk::Shared::PLAYER_ID> m_TriggerMoveInFlight;
	function<void(const string&)> m_FireLog;
	ITriggerLog* m_pTriggerLog = nullptr;
	const CServerNavigation* m_pNavigation = nullptr;
	function<bool(float, float, float&)> m_GroundSampler;

public:
	bool Initialize(
		const vector<WORLD_BOOTSTRAP_PLACEMENT>& placements,
		string& outStatus,
		bool enableDebugValtanStageBypass = false);
};

NS_END
