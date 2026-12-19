#pragma once

#include "Client_StdDefines.h"
#include <WinSock2.h>
#include <WS2tcpip.h>
#include "ClientReplicationEvent.h"
#include "ClientSessionDiagnostic.h"
#include "Loading_BossValtanGeneration.h"
#include "Network/PacketFrame.h"
#include "Network/PacketMessages.h"
#include "Network/PacketStreamParser.h"

NS_BEGIN(LostArk::Shared)
class CPacketReader;
NS_END

class CNetworkManager final
{
public:
	static constexpr size_t MAX_REPLICATION_EVENT_QUEUE = 4096u;
	static constexpr size_t MAX_INBOUND_FRAME_QUEUE = 4096u;
	static constexpr size_t MAX_REVISION_CONTROL_QUEUE = 64u;
	// 작은 응답 큐가 한 번의 수신 폭주로 가득 차기 전에 메인 스레드 소비자에게 실행을 돌려준다.
	static constexpr size_t MAX_INBOUND_DISPATCH_PER_UPDATE = MAX_REVISION_CONTROL_QUEUE;
	static constexpr size_t MAX_PRESENTATION_ALIAS_GENERATIONS = 16u;

	// NetworkManager_Revision.cpp의 CNetworkManager::Stage_ByteIdenticalPresentationAlias에서 지역 선언에 쓰는 형식이다.
	struct PRESENTATION_ARTIFACT_BASELINE final
	{
		string strRelativePath;
		string strLane;
		string strSha256;
		uint64_t iBytes = 0u;
	};

	enum class PRESENTATION_CANDIDATE_PREFLIGHT_RESULT : uint8_t
	{
		CURRENT_GENERATION_READY = 0u,
		REJECTED,
	};

	// 발탄 PREPARE는 저장된 표현 파일 묶음의 검증 기록을 소유한다. 서버 revision은 CAS 식별자로 유지한다.
	// 이후 수정한 파일이 이미 준비한 세대로 잘못 적용되는 일을 이 기록으로 막는다.
	// BalanceTool.cpp의 CBalanceTool::Render에서 지역 선언에 쓰는 형식이다.
	struct GAMEPLAY_REVISION_CLIENT_STATE final
	{
		// 입장 때 확인한 표현 파일 기록은 입장 진단에 보관한다. PREPARE에서는 그 시점에 저장된 파일을 새로 읽어 StagedPresentationReceipt에 보관한다.
		bool hasPresentationArtifactBaseline = false;
		// 입장 중 표현 파일의 짧은 읽기·쓰기 작업이 겹칠 수 있다. 서버 gameplay 승인을 유지하고 메인 스레드가 제한된 횟수로 같은 저장본을 다시 확인한다.
		bool hasPendingEntryPresentationBaselineRecovery = false;
		uint64_t iNextEntryPresentationBaselineRecoveryAtMilliseconds = 0u;
		vector<PRESENTATION_ARTIFACT_BASELINE> PresentationArtifactBaseline;
		Client::VALTAN_PRESENTATION_GENERATION_RECEIPT BootstrapPresentationReceipt;
		bool hasBootstrapPresentationRevision = false;
		LostArk::Shared::GameplayDataRevision BootstrapPresentationRevision{};
		LostArk::Shared::GameplayDataRevision ServerActiveRevision{};
		vector<LostArk::Shared::GameplayDataRevision> RequiredPinnedRevisions;
		uint32_t iLatestTransactionSequence = 0u;
		bool hasLatestPrepare = false;
		LostArk::Shared::GameplayDataRevision LatestPrepareBaseRevision{};
		LostArk::Shared::GameplayDataRevision LatestCandidateRevision{};
		uint32_t iLatestRequiredPresentationLaneMask = 0u;
		bool hasOutstandingPrepareRequest = false;
		uint32_t iOutstandingPrepareRequestSequence = 0u;
		LostArk::Shared::GameplayDataRevision OutstandingPrepareCandidateRevision{};
		// PREPARE를 거절한 참가자도 해당 서버 트랜잭션의 ABORT를 소비해야 한다. 기존 READY와 분리해 겹친 요청의 거절이 앞서 준비한 세대를 지우지 않게 한다.
		bool hasRejectedPrepareAwaitingAbort = false;
		uint32_t iRejectedPrepareTransactionSequence = 0u;
		LostArk::Shared::GameplayDataRevision RejectedPrepareBaseRevision{};
		LostArk::Shared::GameplayDataRevision RejectedPrepareCandidateRevision{};
		bool hasStagedPresentationAlias = false;
		LostArk::Shared::GameplayDataRevision StagedPresentationAlias{};
		uint32_t iStagedPresentationTransactionSequence = 0u;
		uint32_t iStagedPresentationLaneMask = 0u;
		Client::VALTAN_PRESENTATION_GENERATION_RECEIPT StagedPresentationReceipt;
		vector<LostArk::Shared::GameplayDataRevision> AvailablePresentationAliases;
		vector<Client::VALTAN_PRESENTATION_GENERATION_RECEIPT> AvailablePresentationReceipts;
		LostArk::Shared::DATA_REVISION_PREPARE_STATUS eLatestPrepareResponse =
			LostArk::Shared::DATA_REVISION_PREPARE_STATUS::NACK;
		bool hasLatestResult = false;
		LostArk::Shared::DATA_REVISION_RESULT eLatestResult = LostArk::Shared::DATA_REVISION_RESULT::ABORTED;
		string strLatestTransactionReason;
		bool isPresentationIsolated = false;
		string strIsolationReason;
	};

	// F1은 대기 중인 질의 하나와 마지막 실제 서버 결정 하나를 보관한다. UNCHANGED와 거절은 질의 상태만 갱신한다.
	// BalanceTool.cpp의 CBalanceTool::RenderValtanDecisionTrace에서 지역 선언에 쓰는 형식이다.
	struct VALTAN_DECISION_TRACE_CLIENT_STATE final
	{
		bool isQueryPending = false;
		uint32_t iSubmittedRequestSequence = 0u;
		string strSubmittedBossPlacementId;
		uint64_t iSubmittedAfterTraceSequence = 0u;
		bool hasLatestResponse = false;
		uint32_t iLatestResponseRequestSequence = 0u;
		LostArk::Shared::VALTAN_DECISION_TRACE_QUERY_RESULT eLatestResponse =
			LostArk::Shared::VALTAN_DECISION_TRACE_QUERY_RESULT::NO_TRACE;
		bool hasLatestTrace = false;
		string strLatestBossPlacementId;
		LostArk::Shared::GameplayDataRevision LatestDefinitionRevision{};
		LostArk::Shared::VALTAN_DECISION_TRACE_WIRE LatestTrace{};
	};

	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CNetworkManager& operator=(const CNetworkManager&) = delete;

public:
	static CNetworkManager& Get();
	// 대표 호출 위치 · CNetworkManager::Connect_To_Server
	static string Resolve_ServerHost();
	// 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Submit_PendingNetworkEntry
	// Resolve_ServerHost에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static string Resolve_MapEditorServerHost();
	// 호출 위치 · MainApp.cpp의 CMainApp::Update_Network
	void Update();

	// 대표 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Submit_PendingNetworkEntry (host에 m_Entry.serverHost 전달)
	bool Connect_To_Server(string_view host, uint16_t port);
	// 호스트를 생략한 연결 요청은 Resolve_ServerHost로 주소를 정한 뒤 지정한 포트로 접속한다.
	bool Connect_To_Server(uint16_t port)
	{
		return Connect_To_Server(Resolve_ServerHost(), port);
	}

	// 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Submit_PendingNetworkEntry
	bool Send_EnterWorld(
		LostArk::Shared::WORLD_ID worldId,
		LostArk::Shared::CHARACTER_CLASS_ID characterClass,
		string_view nickName,
		uint8_t voiceType);
	// Controller가 순번을 부여한 비행 입력과 지면 이동 목표(XZ)를 서버로 보낸다. 위치는 서버 표본에서 확정한다.
	bool Send_VehicleFlightInput(uint32_t sequence, float x, float z, float vertical);
	bool Send_MoveGoal(uint32_t clientSequence, float goalX, float goalZ);
	bool Send_UseSkill(uint32_t clientSequence, LostArk::Shared::SKILL_ID skillId, float aimX, float aimZ);
	bool Send_UseGroundTargetSkill(
		uint32_t clientSequence, LostArk::Shared::SKILL_ID skillId, float targetX, float targetZ);
	bool Send_ReleaseSkill(uint32_t clientSequence, LostArk::Shared::SKILL_ID skillId);
	bool Send_SkillAim(uint32_t clientSequence, LostArk::Shared::SKILL_ID skillId, float aimX, float aimZ);
	bool Send_RevivePlayer(uint32_t clientSequence);
	static constexpr uint16_t DEFAULT_SERVER_PORT = 7777;
#ifdef _DEBUG
	// Debug/Development 사망 시험은 C2S_DEBUG_KILL_SELF 계약을 사용한다.
	bool Send_DebugKillSelf(uint32_t clientSequence);
#endif
	bool Send_EstherSkill(uint32_t clientSequence, uint8_t slotIndex, float aimX, float aimZ);
	// F1 에스더 이름 소환은 서버가 시전과 소환을 함께 결정해 월드 표본으로 돌려준다.
	bool Send_DebugUseEsther(uint32_t requestSequence, LostArk::Shared::ESTHER_ID esther, float aimX, float aimZ);
	bool Send_UseSquareHole(uint32_t clientSequence, uint16_t holeId);
	bool Send_ChangeCharacterClass(uint32_t clientSequence, LostArk::Shared::CHARACTER_CLASS_ID characterClass);
	// 호출 위치 · NetworkWorldEntityCommandSink.cpp의 CNetworkWorldEntityCommandSink::Request_SpawnWorldEntity
	bool Send_SpawnWorldEntity(string_view placementId, uint64_t* outRequestToken = nullptr);
	// 직업 선택의 Debug 되돌리기는 서버에 제거를 요청한다. 제거한 개체마다 S2C_WORLD_ENTITY_DESPAWNED가 일반 복제 큐로 들어온다.
	// 호출 위치 · NetworkWorldEntityCommandSink.cpp의 CNetworkWorldEntityCommandSink::Request_DespawnAllWorldEntities
	bool Send_DespawnAllWorldEntities(uint32_t requestSequence);
	// 저작 도구의 이동은 요청이다. 월드 이동 승인과 위치 표본은 서버 응답에서 확정한다.
	// 호출 위치 · NetworkWorldEntityCommandSink.cpp의 CNetworkWorldEntityCommandSink::Request_EnterKoukuSaydonArena
	bool Send_DebugEnterKoukuSaydonArena(uint32_t requestSequence);
	bool Send_DebugTeleportToPosition(uint32_t requestSequence, float pickedX, float pickedY, float pickedZ);
	bool Try_Consume_DebugTeleportResult(LostArk::Shared::S2C_DEBUG_TELEPORT_TO_POSITION_RESULT& result);
	bool Send_DebugMarioJump(uint32_t clientSequence, LostArk::Shared::MARIO_DIRECTION direction);
	bool Send_MarioReturn(uint32_t clientSequence);
	bool Try_Consume_MarioReturnResult(LostArk::Shared::S2C_MARIO_RETURN_RESULT& result);
	bool Send_MarioMove(uint32_t clientSequence, LostArk::Shared::MARIO_DIRECTION direction);
	bool Try_Consume_DebugMarioJumpResult(LostArk::Shared::S2C_DEBUG_MARIO_JUMP_RESULT& result);
	// F1의 광대·플레이어 외형 전환은 서버 요청이다. 실제 외형 변경은 돌아온 표본에 따른다.
	bool Send_DebugSetMadnessForm(uint32_t requestSequence, LostArk::Shared::PLAYER_MADNESS_FORM form);
	bool Send_InteractionSlot(uint32_t sequence, LostArk::Shared::INTERACTION_SLOT slot);
	bool Send_DebugKoukuHudMode(uint32_t sequence, LostArk::Shared::KOUKU_HUD_MODE mode);
	bool Send_DebugBingoFill(uint32_t sequence, uint32_t cellMask, bool reset);
	bool Send_DebugBingoBomb(uint32_t sequence);
	bool Send_DebugBingoHammer(uint32_t sequence);
	// 쿠크·발탄 아레나의 F1 일반 몬스터는 월드 표본으로 생성 결과가 도착한다.
	bool Send_DebugResummonWaveMonsters(uint32_t sequence, LostArk::Shared::WAVE_MONSTER_BUTTON button);
	bool Try_Consume_DebugKoukuHudModeResult(LostArk::Shared::S2C_DEBUG_SET_KOUKU_HUD_MODE_RESULT& result);
	bool Try_Consume_DebugMadnessFormResult(LostArk::Shared::S2C_DEBUG_SET_MADNESS_FORM_RESULT& result);
	// H 키로 승하차를 요청하고 월드 표본에서 실제 탑승 여부를 반영한다.
	bool Send_SetVehicleRiding(uint32_t requestSequence, LostArk::Shared::VEHICLE_ID vehicleId);
	bool Try_Consume_VehicleRidingResult(LostArk::Shared::S2C_SET_VEHICLE_RIDING_RESULT& result);
	// 칭호 변경 결과는 미적용 사유를 알려준다. 착용한 칭호는 서버 표본을 따른다.
	bool Send_SetHonorTitle(uint32_t requestSequence, LostArk::Shared::HONOR_TITLE_ID titleId);
	bool Try_Consume_HonorTitleResult(LostArk::Shared::S2C_SET_HONOR_TITLE_RESULT& result);
	// 호출 위치 · NetworkWorldEntityCommandSink.cpp의 CNetworkWorldEntityCommandSink::Request_StageTeleport
	bool Send_DebugTeleportToPlacement(uint32_t requestSequence, string_view placementId);
	// 베른 NPC 입장 확인을 누르면 서버가 NPC 거리와 대상을 다시 검사하고 S2C_ENTER_ACCEPTED 또는 S2C_ENTER_REJECTED로 월드 이동 결과를 알린다.
	// 서버가 제시한 상호작용 영역 ID로 응답한다. 플레이어가 아직 영역 안에 있는지는 서버가 다시 검사한다.
	bool Send_DebugKillGateBosses(const LostArk::Shared::C2S_DEBUG_KILL_GATE_BOSSES& request);
	bool Request_BalanceRefresh();
	bool Send_BalancePatch(const LostArk::Shared::C2S_BALANCE_PATCH& request);
	// 응답 또는 새로 완성된 paged snapshot이 있는 프레임만 편집기에 넘긴다.
	// 호출 위치 · BalanceTestPanel.cpp의 CBalanceTestPanel::Needs_FrameUpdate
	bool Has_BalanceChanges(const LostArk::Shared::GameplayDataRevision& observed) const
	{
		return !m_BalanceResults.empty() ||
			   (m_BalanceNumericRevision.Is_Valid() && m_BalanceNumericRevision != observed);
	}
	bool Try_Consume_BalanceResult(LostArk::Shared::S2C_BALANCE_RESULT& result);
	bool Copy_BalanceSnapshot(
		LostArk::Shared::GameplayDataRevision& revision,
		vector<LostArk::Shared::BALANCE_NUMERIC_ENTRY>& entries) const;
	bool Send_SetCooldownMode(const LostArk::Shared::C2S_SET_COOLDOWN_MODE& request);
	bool Try_Consume_DebugKillGateBossesResult(LostArk::Shared::S2C_DEBUG_KILL_GATE_BOSSES_RESULT& result);
	bool Try_Consume_SetCooldownModeResult(LostArk::Shared::S2C_SET_COOLDOWN_MODE_RESULT& result);
	bool Send_MaharakaAITuning(const LostArk::Shared::C2S_MAHARAKA_AI_TUNING& request);
	bool Try_Consume_MaharakaAITuning(LostArk::Shared::S2C_MAHARAKA_AI_TUNING& result);
	bool Send_DebugWorldPlayback(const LostArk::Shared::C2S_DEBUG_WORLD_PLAYBACK& request);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_AuthoringPreviews
	// m_DebugWorldPlaybackResults에 원소가 있으면 true를 반환한다.
	bool Has_DebugWorldPlaybackResults() const
	{
		return !m_DebugWorldPlaybackResults.empty();
	}
	bool Try_Consume_DebugWorldPlaybackResult(LostArk::Shared::S2C_DEBUG_WORLD_PLAYBACK_RESULT& result);
	bool Send_InteractTrigger(uint32_t requestSequence, string_view triggerPlacementId);
	bool Send_ConfirmNpcEntry(uint32_t requestSequence, string_view npcPlacementId);
	// NPC가 제안한 레이드 입장을 서버에 보내면 파티 투표가 열린다. 발의·응답 결과는 S2C_RAID_ENTRY_PROMPT/S2C_RAID_ENTRY_VOTE로 수신한다.
	bool Send_RaidEntryPropose(
		uint32_t requestSequence, string_view npcPlacementId, LostArk::Shared::RAID_ENTRY_TARGET target);
	bool Send_RaidEntryRespond(uint32_t requestSequence, uint32_t proposalId, bool accepted);
	// 관문 클리어 후 파티장 또는 솔로 플레이어가 진행을 제안하고 참가자가 응답한다. 각 변경은 S2C_GATE_PROGRESS_STATE로 수신한다.
	bool Send_GateProgressPropose(uint32_t requestSequence, LostArk::Shared::GATE_PROGRESS_KIND kind);
	bool Send_GateProgressRespond(uint32_t requestSequence, uint32_t proposalId, bool accepted);
	bool Try_Consume_GateProgressState(LostArk::Shared::S2C_GATE_PROGRESS_STATE& outState);
	bool Try_Consume_RaidMvpResult(LostArk::Shared::S2C_RAID_MVP_RESULT& outResult);
	// 베른 콜로세움의 NPC 수락은 JOIN, 대기 중 Escape는 LEAVE다. 큐 상태는 Try_Consume_ColosseumQueueState로, 매칭된 팀 명단은 로딩을 위해 CLevelTransitionService로 전달한다.
	bool Send_ColosseumQueueJoin(uint32_t requestSequence, string_view npcPlacementId);
	bool Send_ColosseumQueueLeave(uint32_t requestSequence);
	bool Send_ColosseumRecruit(
		uint32_t requestSequence, uint64_t matchId, LostArk::Shared::NET_ENTITY_ID mercenaryNetEntityId);
	bool Try_Consume_ColosseumQueueState(LostArk::Shared::S2C_COLOSSEUM_QUEUE_STATE& outState);
	bool Send_ColosseumLoadReady(uint64_t matchId);
	bool Send_ColosseumReturn(uint64_t matchId);
	// 소유 객체의 m_ColosseumMatchState에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CClientReplication::Get_ColosseumMatchState(ClientReplication.cpp)
	const LostArk::Shared::S2C_COLOSSEUM_MATCH_STATE& Get_ColosseumMatchState() const
	{
		return m_ColosseumMatchState;
	}
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Get_ColosseumServerTick
	double Get_ColosseumServerTick() const;
	// 발탄 레이드 클리어 화면의 돌아가기는 베른 복귀를 요청한다.
	// 입장 요청과 달리 NPC 대상은 필요하지 않다.
	bool Send_ReturnToBern(uint32_t requestSequence);
	// 파티 초대 대상이 같은 방의 실제 플레이어인지는 서버가 확인한다. 초대를 받은 플레이어의 연결로 S2C_PARTY_INVITE_RECEIVED를 보낸다.
	bool Send_GuideControl(const LostArk::Shared::C2S_GUIDE_CONTROL& request);
	bool Send_PartyInvite(uint32_t requestSequence, LostArk::Shared::NET_ENTITY_ID targetNetEntityId);
	bool Send_PartyInviteRespond(
		uint32_t requestSequence, LostArk::Shared::NET_ENTITY_ID fromNetEntityId, bool accepted);
	// 채팅은 서버가 보낸 사람을 포함한 현재 방 참가자에게 S2C_CHAT으로 방송한다. 자기 메시지도 이 복제 경로를 따른다.
	bool Send_Chat(const string& text);
	bool Send_RoomPing(uint32_t sequence, float x, float y, float z);
	bool Try_Consume_RoomPing(LostArk::Shared::S2C_ROOM_PING& ping);
	// Debug 인벤토리 변경은 서버에 요청하고 S2C_INVENTORY_SNAPSHOT으로 확정한다.
	bool Send_DebugGiveItem(uint32_t requestSequence, string_view itemId, uint32_t quantity);
	// 퀵슬롯 소모품 수량은 서버 인벤토리 표본으로, 회복한 HP는 다음 월드 표본으로 반영한다.
	bool Send_UseItem(const LostArk::Shared::C2S_USE_ITEM& request);
	bool Send_UpgradeEquipment(const LostArk::Shared::C2S_UPGRADE_EQUIPMENT& request);
	bool Send_CaptureCharacter(uint32_t requestSequence);
	// NPC 상점 장바구니 처리 후 서버가 인벤토리 표본을 돌려준다.
	bool Send_BuyItems(
		uint32_t requestSequence,
		string_view npcPlacementId,
		const vector<LostArk::Shared::SHOP_BASKET_ENTRY>& entries);
	// 새 베른 입장당 한 번 저장된 캐릭터의 인벤토리·지갑·칭호를 복원한다. 서버의 인벤토리 표본 다음에 복원 결과가 온다.
	bool Send_RestoreCharacter(
		uint32_t requestSequence,
		const vector<LostArk::Shared::INVENTORY_ITEM_SNAPSHOT>& items,
		uint32_t silver,
		uint32_t gold,
		uint32_t honorTitleId);
	// 우클릭 장착은 대상 슬롯과 itemId를, 해제는 장착 슬롯을 전달한다. 결과는 서버 인벤토리 표본으로 갱신한다.
	bool Send_SetEquipment(
		uint32_t requestSequence, LostArk::Shared::EQUIPMENT_SLOT slot, bool bEquip, string_view itemId);
	// 수리 NPC 창은 서버에 장착 장비의 내구도 복원을 요청한다.
	bool Send_RepairEquipment(uint32_t requestSequence, bool bAllSlots);
	// 발탄 패턴 시연은 서버가 승인 여부를 정한다. 이 경로는 요청과 결과를 전달한다.
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_TestTransaction (requestSequence에 m_PendingTestRequest.iSequence 전달)
	bool Send_ValtanTest(
		uint32_t requestSequence, LostArk::Shared::VALTAN_TEST_OPERATION operation, uint32_t targetHealthBar);
	// stable ID 시연은 활성 정의와 요청의 CAS 식별자가 일치할 때 진행한다. 전용 응답 큐를 사용해 아레나와 이펙트 도구가 상대 요청을 소비하지 않게 한다.
	// 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Send_Request (requestSequence에 Request.iRequestSequence 전달)
	bool Send_ValtanPatternTestById(
		uint32_t requestSequence,
		string_view bossPlacementId,
		string_view patternId,
		const LostArk::Shared::GameplayDataRevision& expectedActiveDefinitionRevision);
	// 현재 패턴 occurrence를 다시 시작하려면 호출자가 이전 실행의 전체 CAS 식별자를 넘겨야 한다. 전송 시 모든 필드를 보존한다.
	// 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Send_Request
	bool Send_ValtanPatternRestart(const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& message);
	// 예약·교체·취소에는 이전 실행과 예약의 전체 CAS 식별자가 필요하다. 세 결과는 공통 시연 서비스가 소비한다.
	// 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Send_Request
	bool Send_ValtanNextPatternCommand(const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& message);
	// 쿠크 재생은 호출자가 지정한 Product 식별자 전체를 서버로 전달한다. 발탄 상태나 추정한 식별자로 대체할 수 없다.
	bool Send_KoukuRaid(const LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST& request);
	// 대표 호출 위치 · KoukuSaydonPatternTestService.cpp의 CKoukuSaydonPatternTestService::Submit
	bool Send_KoukuSaydonPatternTest(const LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST& message);
	// 호출 위치 · Loading_BossKoukuSaydon.cpp의 CLoading_BossKoukuSaydon::Prepare_DraftProduct (outRevision에 candidate->RowsRevision 전달)
	static bool Compute_KoukuDraftRowsRevision(
		const string& rows, LostArk::Shared::GameplayDataRevision& outRevision);
	// 호출 위치 · KoukuSaydonPatternTestService.cpp의 CKoukuSaydonPatternTestService::Submit
	bool Send_KoukuSaydonPatternTestDraft(
		LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST& message, string_view rows);
	// 발탄 Flow는 저장·승인된 revision 하나를 보낸다. 서버가 모든 슬롯을 사전 검사하고 한 번 초기화한 뒤 각 실행을 소유한다.
	// 호출 위치 · ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Send_StartRequest
	bool Send_ValtanPatternFlowStart(const LostArk::Shared::C2S_DEBUG_VALTAN_PATTERN_FLOW_START& message);
	// 호출 위치 · ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Send_StopRequest
	bool Send_ValtanPatternFlowStopAfterCurrent(
		const LostArk::Shared::C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT& message);
	// 밸런스 도구가 서버 전체의 revision 트랜잭션을 요청한다. 후보 승인·영향받은 방의 준비·최종 룸 틱 반영은 서버가 수행한다.
	// 호출 위치 · ValtanTuningCommandService.cpp의 CValtanTuningCommandService::Send_PrepareRequest
	bool Send_DataRevisionPrepareRequest(const LostArk::Shared::C2S_DATA_REVISION_PREPARE_REQUEST& message);
	// 표현 준비 측은 적용된 lane 마스크를 이 2단계 커밋 응답으로 전달한다.
	// 호출 위치 · NetworkManager_Revision.cpp의 CNetworkManager::Handle_DataRevisionPrepare
	bool Send_DataRevisionPrepareResponse(const LostArk::Shared::C2S_DATA_REVISION_PREPARE_RESPONSE& message);
	// Debug 관측 질의에는 횟수·크기 제한이 있다. Release 서버도 패킷을 식별해 REJECTED_RELEASE_BUILD로 응답한다.
	// 호출 위치 · BalanceTool.cpp의 CBalanceTool::RequestValtanDecisionTrace
	bool Send_ValtanDecisionTraceQuery(
		uint32_t requestSequence, string_view bossPlacementId, uint64_t afterTraceSequence);

	// 수신 큐를 해석한 메인 스레드에서 Lobby가 실제 응답을 처리할 프레임을 판별한다.
	// 대표 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Update
	bool Has_PendingWorldEntryResponse() const
	{
		return m_hasPendingEnterAccepted || m_hasPendingEnterRejected;
	}
	// 대표 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Consume_EnterAccepted
	bool Try_Consume_EnterAccepted(LostArk::Shared::S2C_ENTER_ACCEPTED& message);
	// 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Consume_EnterRejected
	bool Try_Consume_EnterRejected(LostArk::Shared::S2C_ENTER_REJECTED& message);
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update
	// m_WorldEntitySpawnResults에 원소가 있으면 true를 반환한다.
	bool Has_WorldEntitySpawnResults() const
	{
		return !m_WorldEntitySpawnResults.empty();
	}
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ServerArena
	bool Try_Consume_WorldEntitySpawnResult(
		LostArk::Shared::S2C_WORLD_ENTITY_SPAWN_RESULT& message, uint64_t* outRequestToken = nullptr);
	// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Consume_ClassChangeResults
	bool Try_Consume_CharacterClassChangeResult(LostArk::Shared::S2C_CHARACTER_CLASS_CHANGE_RESULT& message);
	// 수신 스레드의 원시 FIFO를 배출한 뒤, 주 스레드의 typed 큐만 확인한다.
	// 호출 위치 · ClientWorldFrame.cpp의 CScenePresentation::Update_RaidRequests
	bool Has_KoukuTestEvents() const
	{
		return !m_KoukuSaydonPatternTestResults.empty() || !m_KoukuSaydonPatternTestLifecycleEvents.empty();
	}
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update
	// m_ValtanTestResults에 원소가 있으면 true를 반환한다.
	bool Has_ValtanTestResults() const
	{
		return !m_ValtanTestResults.empty();
	}
	// 호출 위치 · ClientWorldFrame.cpp의 CScenePresentation::Update_RaidRequests
	// m_ValtanPatternTestByIdResults가 비어 있지 않은 경우 또는 m_ValtanTestLifecycleEvents가 비어 있지 않은 경우 true를 반환한다.
	bool Has_ValtanPatternTestEvents() const
	{
		return !m_ValtanPatternTestByIdResults.empty() || !m_ValtanTestLifecycleEvents.empty();
	}
	// 호출 위치 · ClientWorldFrame.cpp의 CScenePresentation::Update_RaidRequests
	// m_ValtanPatternFlowResults가 비어 있지 않은 경우 또는 m_ValtanPatternFlowLifecycleEvents가 비어 있지 않은 경우 true를 반환한다.
	bool Has_ValtanFlowEvents() const
	{
		return !m_ValtanPatternFlowResults.empty() || !m_ValtanPatternFlowLifecycleEvents.empty();
	}
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_TestTransaction
	bool Try_Consume_ValtanTestResult(LostArk::Shared::S2C_VALTAN_TEST_RESULT& message);
	// 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Consume_Result
	bool Try_Consume_ValtanPatternTestByIdResult(LostArk::Shared::S2C_VALTAN_TEST_RESULT& message);
	// 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Consume_Lifecycle
	bool Try_Consume_ValtanTestLifecycle(LostArk::Shared::S2C_VALTAN_TEST_LIFECYCLE& message);
	// 호출 위치 · KoukuSaydonPatternTestService.cpp의 CKoukuSaydonPatternTestService::Update
	bool Try_Consume_KoukuSaydonPatternTestResult(LostArk::Shared::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT& message);
	// 호출 위치 · KoukuSaydonPatternTestService.cpp의 CKoukuSaydonPatternTestService::Update
	bool Try_Consume_KoukuSaydonPatternTestLifecycle(
		LostArk::Shared::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE& message);
	// 호출 위치 · ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Consume_Result
	bool Try_Consume_ValtanPatternFlowResult(LostArk::Shared::S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT& message);
	// 호출 위치 · ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Consume_Lifecycle
	bool Try_Consume_ValtanPatternFlowLifecycle(LostArk::Shared::S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE& message);

	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Update
	bool Try_Consume_ReplicationEvent(Client::CLIENT_REPLICATION_EVENT& event);

	// 대표 호출 위치 · NetworkManager.cpp의 CNetworkManager::Shutdown
	void Close_ServerConnection();

	// 대표 호출 위치 · MainApp.cpp의 CMainApp::Update_Network
	// m_hServerSocket 값이 INVALID_SOCKET와 다른지 확인한다.
	bool Has_ServerSocket() const
	{
		return m_hServerSocket != INVALID_SOCKET;
	}
	bool Is_Connected() const;
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Update
	// 이 객체에 저장된 m_iWorldInboundGeneration 값을 반환한다.
	uint64_t Get_WorldInboundGeneration() const
	{
		return m_iWorldInboundGeneration;
	}
	// 대표 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Begin_NetworkEntry
	// m_iLastErrorCode.load에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	int Get_LastErrorCode() const;
	// 대표 호출 위치 · LevelTransitionService.cpp의 CLevelTransitionService::Report_Recovery (반환값을 session에 저장)
	// m_SessionDiagnostic.Get_Snapshot에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	Client::CLIENT_SESSION_DIAGNOSTIC_SNAPSHOT Get_SessionDiagnosticSnapshot() const
	{
		return m_SessionDiagnostic.Get_Snapshot();
	}
	// 대표 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Update_RecoveryNotice
	void Record_SessionEvent(string_view eventName, string_view detail = {});
	// 호출 위치 · LevelTransitionService.cpp의 CLevelTransitionService::Report_Recovery
	void Record_SessionRecovery(
		LostArk::Shared::SESSION_DIAGNOSTIC_REASON reason, string_view source, string_view detail);
	// 호출 위치 · LevelTransitionService.cpp의 CLevelTransitionService::Report_Recovery (triggeringPacket에 LostArk::Shared::PACKET_TYPE::INVALID 전달)
	// m_SessionDiagnostic.Record_Terminal에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Record_SessionTerminal(
		LostArk::Shared::SESSION_DIAGNOSTIC_REASON reason,
		int wsaError,
		LostArk::Shared::PACKET_TYPE triggeringPacket,
		string_view detail);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Update
	LostArk::Shared::PLAYER_ID Get_LocalPlayerId() const;
	// 대표 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_Minimap (반환값을 local에 저장)
	LostArk::Shared::NET_ENTITY_ID Get_LocalEntityId() const;
	// 대표 호출 위치 · Loader.cpp의 CLoader::Initialize
	LostArk::Shared::CHARACTER_CLASS_ID Get_LocalCharacterClass() const;
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Ready_Layer_Camera
	bool Try_Get_LocalSpawn(LostArk::Shared::S2C_PLAYER_SPAWNED& outSpawn) const;
	// 소유 객체의 m_GameplayRevisionState에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CBalanceTool::Complete_ValtanCandidateActivation(BalanceTool.cpp)
	const GAMEPLAY_REVISION_CLIENT_STATE& Get_GameplayRevisionState() const
	{
		return m_GameplayRevisionState;
	}
	// 소유 객체의 m_ValtanDecisionTraceState에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CBalanceTool::RenderValtanDecisionTrace(BalanceTool.cpp)
	const VALTAN_DECISION_TRACE_CLIENT_STATE& Get_ValtanDecisionTraceState() const
	{
		return m_ValtanDecisionTraceState;
	}
	bool Try_Get_LatestValtanDecisionTrace(
		LostArk::Shared::GameplayDataRevision& outDefinitionRevision,
		LostArk::Shared::VALTAN_DECISION_TRACE_WIRE& outTrace) const;
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_LiveSummary (revision에 Boss.PinnedDefinitionRevision 전달)
	bool Is_PresentationRevisionAvailable(const LostArk::Shared::GameplayDataRevision& revision) const;
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldEntitySpawn (revision에 spawned.PinnedDefinitionRevision 전달)
	// entryReceipt의 값을 출력 참조 outReceipt로 옮긴다.
	bool Try_Get_ValtanPresentationGenerationReceipt(
		const LostArk::Shared::GameplayDataRevision& revision,
		Client::VALTAN_PRESENTATION_GENERATION_RECEIPT& outReceipt,
		string& status);
	// 저작 도구가 표현 JSON을 다시 열 때 현재 정본 읽기 절차에서 검증한 파일 묶음을 조회한다. 입장 당시 기록과의 비교는 별도다.
	bool Is_CurrentPresentationBaselineIntact(string& status) const;
	// PREPARE 전 불변 후보와 현재 저장된 표현 묶음의 일치를 확인한다. 검증한 묶음에 들어 있는 새 Pattern·Stage와 Effect 경로도 허용한다.
	// 호출 위치 · ValtanTuningCommandService.cpp의 CValtanTuningCommandService::Submit_Candidate
	PRESENTATION_CANDIDATE_PREFLIGHT_RESULT
	Preflight_PresentationCandidate(
		const LostArk::Shared::GameplayDataRevision& candidateRevision,
		uint32_t requiredPresentationLaneMask,
		string& status) const;

private:
	// 대표 호출 위치 · NetworkManager_Session.cpp의 CNetworkManager::Send_EnterWorld (triggeringPacket에 PACKET_TYPE::C2S_ENTER_WORLD 전달)
	bool Send_All(
		span<const uint8_t> bytes,
		LostArk::Shared::PACKET_TYPE triggeringPacket = LostArk::Shared::PACKET_TYPE::INVALID);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Receive_Loop
	bool Enqueue_InboundFrame(LostArk::Shared::PACKET_FRAME&& frame);
	// 메인 스레드가 잠금 안에서 맨 앞 프레임만 인계받는다. 목적지에 공간이 없으면 소비를 미룬다.
	bool Try_PopInboundFrame(LostArk::Shared::PACKET_FRAME& frame);

	// Try_PopInboundFrame에서 맨 앞 패킷의 수용 여부를 확인한다.
	bool Has_DispatchCapacity(LostArk::Shared::PACKET_TYPE packetType) const;
	// 대표 호출 위치 · NetworkManager_Party.cpp의 CNetworkManager::Handle_Chat
	bool Enqueue_ReplicationEvent(Client::CLIENT_REPLICATION_EVENT&& event);
	// 대표 호출 위치 · NetworkManager_Party.cpp의 CNetworkManager::Handle_RoomPing (triggeringPacket에 PACKET_TYPE::S2C_ROOM_PING 전달)
	void Fail_Protocol(
		int errorCode,
		LostArk::Shared::SESSION_DIAGNOSTIC_REASON reason =
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_INVALID_SERVER_RESPONSE,
		LostArk::Shared::PACKET_TYPE triggeringPacket = LostArk::Shared::PACKET_TYPE::INVALID,
		string_view detail = "Protocol validation failed.");
	// 대표 호출 위치 · NetworkManager.cpp의 CNetworkManager::Fail_Protocol
	void Reset_WorldInboundState();
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Update
	void Pump_BalanceSnapshot();
	// 대표 호출 위치 · NetworkManager_DevTool.cpp의 CNetworkManager::Pump_BalanceSnapshot
	bool Send_BalanceQueryPage(uint32_t page);
	// 호출 위치 · NetworkManager_DevTool.cpp의 CNetworkManager::Handle_BalanceSnapshot
	void Receive_BalanceSnapshot(const LostArk::Shared::S2C_BALANCE_SNAPSHOT& snapshot);
	// 호출 위치 · NetworkManager_Revision.cpp의 CNetworkManager::Try_Get_ValtanPresentationGenerationReceipt
	bool Try_Recover_EntryPresentationBaseline(string& status);
	// 호출 위치 · NetworkManager_World.cpp의 CNetworkManager::Handle_WorldSnapshot
	void Record_WorldRevisionSet(
		const LostArk::Shared::GameplayDataRevision& activeRevision,
		const vector<LostArk::Shared::GameplayDataRevision>& requiredPinnedRevisions);
	// 대표 호출 위치 · NetworkManager_Revision.cpp의 CNetworkManager::Record_WorldRevisionSet
	void Prune_PresentationAliases();
	// 호출 위치 · NetworkManager_Revision.cpp의 CNetworkManager::Try_Get_ValtanPresentationGenerationReceipt
	bool Is_AnnouncedWorldRevision(const LostArk::Shared::GameplayDataRevision& revision) const;
	// 호출 위치 · NetworkManager_Revision.cpp의 CNetworkManager::Handle_DataRevisionResult (revision에 result.ActiveRevision 전달)
	void Record_PresentationIsolation(const LostArk::Shared::GameplayDataRevision& revision, string_view context);
	// 호출 위치 · NetworkManager_Revision.cpp의 CNetworkManager::Handle_DataRevisionPrepare (반환값을 staged에 저장)
	bool Stage_ByteIdenticalPresentationAlias(
		const LostArk::Shared::S2C_DATA_REVISION_PREPARE& prepare, string& status);
	// 호출 위치 · NetworkManager_Revision.cpp의 CNetworkManager::Handle_DataRevisionResult (반환값을 presentationCommitted에 저장)
	bool Commit_StagedPresentationAlias(const LostArk::Shared::S2C_DATA_REVISION_RESULT& result, string& status);
	// 호출 위치 · NetworkManager_Revision.cpp의 CNetworkManager::Commit_StagedPresentationAlias
	void Discard_StagedPresentationAlias() noexcept;
	// 연결당 수신 worker 하나가 4096바이트 버퍼를 재사용해 서버 TCP 스트림을 읽는다.
	void Receive_Loop(SOCKET serverSocket);
#ifdef _DEBUG
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Resolve_ServerHost (반환값을 localHost에 저장)
	static string Resolve_DebugLocalServerHost();
#endif
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Update
	void Handle_Frame(const LostArk::Shared::PACKET_FRAME& frame);

	// Boss 응답을 디코딩한 뒤 해당 큐 또는 복제 상태에 전달한다.
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_MarioReturnResult(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_DebugMarioJumpResult(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_DebugKillGateBossesResult(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_DebugSetKoukuHUDModeResult(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_DebugSetMadnessFormResult(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_ValtanTestResult(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_ValtanTestLifecycle(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_DebugKoukuSaydonPatternTestResult(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_DebugKoukuSaydonPatternTestLifecycle(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_DebugValtanPatternFlowResult(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_DebugValtanPatternFlowLifecycle(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_ValtanDecisionTraceResponse(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_KoukuSaydonRaidState(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_KoukuSaydonBundleState(LostArk::Shared::CPacketReader& reader);

	// DevTool 응답을 디코딩한 뒤 해당 큐 또는 복제 상태에 전달한다.
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_DebugTeleportToPositionResult(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_BalanceSnapshot(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_BalanceResult(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_SetCooldownModeResult(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_MaharakaAITuning(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_DebugWorldPlaybackResult(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_WorldEntitySpawnResult(LostArk::Shared::CPacketReader& reader);

	// Inventory 응답을 디코딩한 뒤 해당 큐 또는 복제 상태에 전달한다.
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_SetHonorTitleResult(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_UpgradeEquipmentResult(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_CaptureCharacterResult(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_RestoreCharacterResult(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_InventorySnapshot(LostArk::Shared::CPacketReader& reader);

	// Party 응답을 디코딩한 뒤 해당 큐 또는 복제 상태에 전달한다.
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_PartyInviteReceived(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_PartyRoster(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_PartyTransferResult(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_RaidEntryPrompt(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_ColosseumQueueState(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_ColosseumMatchFound(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_ColosseumMatchState(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_GateProgressState(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_RaidMvpResult(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_RaidEntryVote(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_RoomPing(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_GuidePrompt(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_GuideState(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_Chat(LostArk::Shared::CPacketReader& reader);

	// Player 응답을 디코딩한 뒤 해당 큐 또는 복제 상태에 전달한다.
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_PlayerSpawned(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_SetVehicleRidingResult(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_CharacterClassChangeResult(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_PlayerDespawned(LostArk::Shared::CPacketReader& reader);

	// Revision 응답을 디코딩한 뒤 해당 큐 또는 복제 상태에 전달한다.
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_DataRevisionPrepare(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_DataRevisionResult(LostArk::Shared::CPacketReader& reader);

	// Session 응답을 디코딩한 뒤 해당 큐 또는 복제 상태에 전달한다.
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_EnterAccepted(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_EnterRejected(LostArk::Shared::CPacketReader& reader);

	// World 응답을 디코딩한 뒤 해당 큐 또는 복제 상태에 전달한다.
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_WorldEntitySpawned(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_CombatObjectSpawned(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_CombatObjectPresentationEvent(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_WorldEntityDespawned(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_CombatObjectDespawned(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_WorldSequencePlay(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_InteractPrompt(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_WorldSnapshot(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_WorldDestructionFullSync(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_EncounterPropSync(LostArk::Shared::CPacketReader& reader);
	// 호출 위치 · NetworkManager.cpp의 CNetworkManager::Handle_Frame
	void Handle_WorldDestructionDelta(LostArk::Shared::CPacketReader& reader);

#if defined(LOSTARK_NETWORK_MANAGER_HARNESS)
public:
	// 네트워크 검증 하네스의 연결을 정리하고 이전 소켓 오류를 0으로 초기화한다.
	void Harness_Reset()
	{
		Close_ServerConnection();
		m_iLastErrorCode.store(0);
	}
	// 하네스에서 만든 프레임을 실제 수신 디스패처에 직접 넣어 같은 처리 규칙으로 검증한다.
	void Harness_HandleFrame(const LostArk::Shared::PACKET_FRAME& frame)
	{
		Handle_Frame(frame);
	}
	// 하네스가 승인된 월드를 설정할 때 이전 월드 수신 상태를 비운 뒤 worldId를 설치한다.
	void Harness_SetAcceptedWorld(const LostArk::Shared::WORLD_ID worldId)
	{
		Reset_WorldInboundState();
		m_eWorldId = worldId;
	}
	// characterClass를 m_eLocalCharacterClass에 저장해 이 객체의 다음 처리에서도 사용한다.
	void Harness_SetRequestedCharacterClass(const LostArk::Shared::CHARACTER_CLASS_ID characterClass)
	{
		m_eLocalCharacterClass = characterClass;
	}
	// Enqueue_ReplicationEvent에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Harness_EnqueueReplicationEvent(Client::CLIENT_REPLICATION_EVENT&& event)
	{
		return Enqueue_ReplicationEvent(static_cast<Client::CLIENT_REPLICATION_EVENT&&>(event));
	}
	// m_ReplicationEvents.size에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	size_t Harness_GetReplicationEventCount() const
	{
		return m_ReplicationEvents.size();
	}
#endif

private:
	LostArk::Shared::GameplayDataRevision m_BalanceNumericRevision{}, m_BalanceStagingRevision{},
		m_BalanceExpectedRevision{};
	// 도착한 잔여 조각은 staging에 누적한다. 마지막 페이지에서 리비전과 항목 중복 검사가 끝나야 현재 조회 목록을 교체하므로 UI는 수신 중에도 완결된 목록을 읽는다.
	vector<LostArk::Shared::BALANCE_NUMERIC_ENTRY> m_BalanceEntries, m_BalanceStagingEntries;
	deque<LostArk::Shared::S2C_BALANCE_RESULT> m_BalanceResults;
	uint32_t m_iBalanceQuerySequence = 0x80000000u, m_iBalancePendingQuery = 0u;
	uint32_t m_iBalanceNextPage = 0u, m_iBalancePageCount = 0u;
	uint64_t m_iBalanceQueryStarted = 0u;
	bool m_bBalanceRefreshRequested = true;
	SOCKET m_hServerSocket = INVALID_SOCKET;
	// 수신 worker의 소켓 오류 코드를 메인 스레드에서도 읽으므로 원자적으로 전달한다.
	std::atomic<int> m_iLastErrorCode{0};
	bool m_isWinSocketInitialized = false;

	std::thread m_ReceiveThread;

	std::atomic_bool m_isReceiveRunning{false};
	std::atomic_bool m_hasProtocolFailure{false};
	Client::CClientSessionDiagnostic m_SessionDiagnostic;

	LostArk::Shared::CPacketStreamParser m_StreamParser;

	// 수신 스레드와 메인 스레드가 공유하는 것은 해석 전의 프레임 큐다.
	std::mutex m_InboundMutex;
	deque<LostArk::Shared::PACKET_FRAME> m_InboundFrames;

	// 완성된 프레임을 해석해 이 복제·응답 큐를 채우고 비우는 쪽은 메인 스레드다.
	deque<Client::CLIENT_REPLICATION_EVENT> m_ReplicationEvents;
	deque<LostArk::Shared::S2C_DEBUG_TELEPORT_TO_POSITION_RESULT> m_DebugTeleportResults;
	deque<LostArk::Shared::S2C_DEBUG_MARIO_JUMP_RESULT> m_DebugMarioJumpResults;
	deque<LostArk::Shared::S2C_MARIO_RETURN_RESULT> m_MarioReturnResults;
	deque<LostArk::Shared::S2C_ROOM_PING> m_RoomPings;
	deque<LostArk::Shared::S2C_DEBUG_KILL_GATE_BOSSES_RESULT> m_DebugKillGateBossesResults;
	deque<LostArk::Shared::S2C_SET_COOLDOWN_MODE_RESULT> m_SetCooldownModeResults;
	deque<LostArk::Shared::S2C_DEBUG_WORLD_PLAYBACK_RESULT> m_DebugWorldPlaybackResults;
	deque<LostArk::Shared::S2C_MAHARAKA_AI_TUNING> m_MaharakaAITuningResults;
	deque<LostArk::Shared::S2C_DEBUG_SET_MADNESS_FORM_RESULT> m_DebugMadnessFormResults;
	deque<LostArk::Shared::S2C_SET_VEHICLE_RIDING_RESULT> m_VehicleRidingResults;
	deque<LostArk::Shared::S2C_SET_HONOR_TITLE_RESULT> m_HonorTitleResults;
	deque<LostArk::Shared::S2C_GATE_PROGRESS_STATE> m_GateProgressStates;
	deque<LostArk::Shared::S2C_RAID_MVP_RESULT> m_RaidMvpResults;
	deque<LostArk::Shared::S2C_COLOSSEUM_QUEUE_STATE> m_ColosseumQueueStates;
	LostArk::Shared::S2C_COLOSSEUM_MATCH_STATE m_ColosseumMatchState{};
	uint64_t m_iColosseumStateReceivedMs = 0u;
	deque<LostArk::Shared::S2C_DEBUG_SET_KOUKU_HUD_MODE_RESULT> m_DebugKoukuHudModeResults;
	// 월드 엔티티 생성을 요청한 배치 ID와 로컬 추적 토큰을 송신 대기열에 한 항목으로 넣는다.
	struct WORLD_ENTITY_SPAWN_REQUEST
	{
		string placementId;
		uint64_t token = 0u;
	};
	// 서버의 월드 엔티티 생성 응답과 로컬 요청 토큰을 수신 결과 큐에 함께 보관해 요청과 결과를 대응시킨다.
	struct WORLD_ENTITY_SPAWN_REPLY
	{
		LostArk::Shared::S2C_WORLD_ENTITY_SPAWN_RESULT message;
		uint64_t token = 0u;
	};
	// 취소된 스폰 요청도 순서상 대응하는 서버 응답이 올 때까지 보관해 다음 요청과 섞이지 않게 한다.
	deque<WORLD_ENTITY_SPAWN_REQUEST> m_WorldEntitySpawnRequests;
	deque<WORLD_ENTITY_SPAWN_REPLY> m_WorldEntitySpawnResults;
	uint64_t m_nextWorldEntitySpawnToken = 1u;
	deque<LostArk::Shared::S2C_CHARACTER_CLASS_CHANGE_RESULT> m_CharacterClassChangeResults;
	deque<LostArk::Shared::S2C_VALTAN_TEST_RESULT> m_ValtanTestResults;
	deque<LostArk::Shared::S2C_VALTAN_TEST_RESULT> m_ValtanPatternTestByIdResults;
	deque<LostArk::Shared::S2C_VALTAN_TEST_LIFECYCLE> m_ValtanTestLifecycleEvents;
	deque<LostArk::Shared::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT> m_KoukuSaydonPatternTestResults;
	deque<LostArk::Shared::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE> m_KoukuSaydonPatternTestLifecycleEvents;
	deque<LostArk::Shared::S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT> m_ValtanPatternFlowResults;
	deque<LostArk::Shared::S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE> m_ValtanPatternFlowLifecycleEvents;
	GAMEPLAY_REVISION_CLIENT_STATE m_GameplayRevisionState;
	unique_ptr<Client::CValtanPresentationGenerationReadAdmission> m_pStagedPresentationAdmission;
	VALTAN_DECISION_TRACE_CLIENT_STATE m_ValtanDecisionTraceState;
	uint64_t m_iWorldInboundGeneration = 1u;

	bool m_hasPendingEnterAccepted = false;

	LostArk::Shared::S2C_ENTER_ACCEPTED m_PendingEnterAccepted{};
	bool m_hasPendingEnterRejected = false;
	LostArk::Shared::S2C_ENTER_REJECTED m_PendingEnterRejected{};

	LostArk::Shared::PLAYER_ID m_iLocalPlayerId = LostArk::Shared::INVALID_PLAYER_ID;

	LostArk::Shared::NET_ENTITY_ID m_iLocalNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	LostArk::Shared::WORLD_ID m_eWorldId = LostArk::Shared::WORLD_ID::END;
	LostArk::Shared::CHARACTER_CLASS_ID m_eLocalCharacterClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
	bool m_hasLocalSpawn = false;
	LostArk::Shared::S2C_PLAYER_SPAWNED m_LocalSpawn = {};

public:
	// CNetworkManager의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	CNetworkManager() = default;
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CNetworkManager(const CNetworkManager&) = delete;

private:
	// CNetworkManager의 멤버와 기반 클래스에 등록된 소멸 순서를 사용한다. 소멸 시 각 멤버의 자원은 선언의 역순으로 정리된다.
	~CNetworkManager() = default;

public:
	// 호출 위치 · MainApp.cpp의 CMainApp::Initialize
	bool Initialize();
	// 호출 위치 · MainApp.cpp의 CMainApp::Free
	void Shutdown();
};
