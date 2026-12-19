#pragma once

#include "Shared_Macros.h"
#include "ServerGameplayContractTests_Internal.h"
#include "ServerTriggerSystem.h"

NS_BEGIN(LostArk::Shared)

struct C2S_USE_SKILL;
NS_END

NS_BEGIN(LostArk::Server)

// 트리거가 요청한 종류와 대상을 검사하고 실행 횟수만 기록한다. 한 호출에서 참조하는 카운터는 시험이 소유한다.
template <typename Counter> class CTriggerCounter final : public ITriggerTarget
{
public:
	bool Activate_TriggerTarget(WORLD_TRIGGER_ACTION_KIND kind, const string& id) const override
	{
		if ((m_Kind && kind != *m_Kind) || (!m_ExpectedId.empty() && id != m_ExpectedId))
		{
			return false;
		}

		++m_Count;
		if (m_pRecordedId)
		{
			*m_pRecordedId = id;
		}
		// 첫 호출만 승인하는 경우에도 호출 횟수는 먼저 센다.
		// 두 번째 호출이 거부되더라도 트리거가 두 번 요청한 사실은 검사에서 볼 수 있다.
		return !m_bFirstOnly || m_Count == 1;
	}

private:
	Counter& m_Count;
	std::optional<WORLD_TRIGGER_ACTION_KIND> m_Kind;
	string m_ExpectedId;
	string* m_pRecordedId;
	bool m_bFirstOnly;

public:
	explicit CTriggerCounter(
		Counter& count,
		std::optional<WORLD_TRIGGER_ACTION_KIND> kind = {},
		const string& expectedId = {},
		string* recordedId = nullptr,
		bool firstOnly = false)
		: m_Count(count), m_Kind(kind), m_ExpectedId(expectedId), m_pRecordedId(recordedId), m_bFirstOnly(firstOnly)
	{
	}
};

class CServerNavigation;
class CValtanBrain;
struct SERVER_WORLD_ENTITY;
struct PLAYER_SKILL_DEFINITION;

// The executable contract keeps its private probes in one named test owner.
// Public runtime classes expose no additional accessors for these fixtures.
class CServerGameplayContractRunner final
{
public:
	// 각 검사 파일의 도우미만 게임룸의 비공개 검증 지점에 접근한다.
	struct CBattleItemsChecks;
	struct CBingoChecks;
	struct CCardMazeChecks;
	struct CCharacterAdmissionChecks;
	struct CColosseumCombatChecks;
	struct CColosseumMatchChecks;
	struct CDebugTeleportChecks;
	struct CGenerationRetentionChecks;
	struct CGroundTargetChecks;
	struct CGuideChecks;
	struct CKoukuBundlesChecks;
	struct CKoukuLogicChecks;
	struct CKoukuOverlapChecks;
	struct CKoukuProductChecks;
	struct CKoukuRaidChecks;
	struct CKoukuSupportSurfaceChecks;
	struct CMaharakaAIChecks;
	struct CNavigationChecks;
	struct CPlayerActionsChecks;
	struct CPlayerCombosChecks;
	struct CRevisionProtocolChecks;
	struct CRoomIngressChecks;
	struct CRunnerChecks;
	struct CSessionTransportChecks;
	struct CSkillStagesChecks;
	struct CSpawnGroupsChecks;
	struct CValtanDashChecks;
	struct CValtanLifecycleChecks;
	struct CValtanMechanicLedgerChecks;
	struct CValtanPinnedGenerationChecks;
	struct CValtanReleaseControlChecks;
	struct CValtanResetlessNextChecks;
	struct CValtanRevisionChecks;
	struct CValtanSkyAxeChecks;
	struct CValtanTestChecks;
	struct CValtanTimelinesChecks;
	struct CVehicleRidingChecks;
	struct CWorldDestructionChecks;
	struct CWorldPlaybackChecks;
	struct CWorldTriggersChecks;

	static int Run(ServerGameplayContractDetail::CONTRACT_TEST_RUN_CONTEXT& context);
	static int Run_KoukuRaid();
	static int Run_GuideAI();
	static int Run_MaharakaAI();
	static int Run_CharacterAdmissionOnly();
	static int Run_ColosseumOnly();
	static int Run_RoomPing();
	static int Run_BattleItemsOnly();
	static int Run_CharacterStateOnly();
	static int Run_ShowtimeBombs();
	static void Run_InannaProtection(TESTS& tests, const CGameplayCatalog& catalog);
	static int Run_KoukuDiceDamageContracts();
	static int Run_KoukuJokerAimContracts();
	static int Run_KoukuDraft();
	static int Run_KoukuProductOnly();
	static int Run_ValtanLifecycleOnly();
	static int Run_NumericBalanceOnly();
	static int Run_ValtanPresentationOnly();
	static int Run_SkillStagesOnly();
	static int Run_ColosseumCombat();
	static int Run_ColosseumMatch();
	static int Run_ValtanArenaSupport();
	static int Run_ValtanPatternControl();
	static int Run_NpcRaidReturn();
	static void Run_RuntimeSupportPrediction(TESTS& tests, const CServerNavigation& navigation);
	static void Run_MoveRetarget(TESTS& tests, const CServerNavigation& navigation);
	static void Run_KoukuPushContracts(TESTS& tests, const CGameplayCatalog& catalog);

private:
	static int Run_ColosseumMatchContracts();
	static int Run_WorldPlayback(TESTS& tests);
	static int Run_DebugTeleport(TESTS& tests);
	static void Run_KoukuBundles(TESTS& tests);
	static void Run_KoukuRaidIntegration(TESTS& tests);
	static void Run_KoukuGate3Entry(TESTS& tests);
	static void Run_KoukuMarioEntryContact(TESTS& tests);
	static void Run_KoukuProduct(TESTS& tests, CGameplayCatalog& catalog);
	static void Run_KoukuDraftContracts(TESTS& tests, CGameplayCatalog& catalog);
	static void Run_ValtanLifecycle(TESTS& tests, CGameplayCatalog& catalog);
	static void Run_ValtanPinnedGeneration(TESTS& tests, CGameplayCatalog& catalog);
	static void Run_ValtanRevision(TESTS& tests, CGameplayCatalog& catalog);
	static void Run_RevisionProtocol(TESTS& tests);
	static void Run_NumericBalanceProtocol(TESTS& tests);
	static void Run_GenerationRetention(TESTS& tests, CGameplayCatalog& catalog);
	static void Run_SessionTransport(TESTS& tests);
	static void Run_RoomIngress(TESTS& tests);
	static void Run_CharacterAdmission(TESTS& tests, CGameplayCatalog& catalog);
	static void Run_GroundTarget(TESTS& tests, CGameplayCatalog& catalog);
	static void Run_PlayerCombos(TESTS& tests, CGameplayCatalog& catalog);
	static void Run_PlayerActions(
		TESTS& tests,
		CGameplayCatalog& catalog,
		CServerNavigation& navigation,
		const float& navCellSize,
		const float& boundaryProbeZ,
		float& lastWalkableX,
		float& firstBlockedX,
		SERVER_WORLD_ENTITY& boss,
		const PLAYER_SKILL_DEFINITION*& talonStrike,
		LostArk::Shared::C2S_USE_SKILL& useSkill);
	static void Run_ValtanMechanicLedger(
		TESTS& tests, CGameplayCatalog& catalog, CServerNavigation& navigation, CValtanBrain& brain);
	static void Run_ValtanSkyAxe(TESTS& tests);
	static void Run_ValtanTimelines(TESTS& tests);
	static void Run_WorldTriggers(TESTS& tests, CGameplayCatalog& catalog);
	static void Run_SkillStages(TESTS& tests, CGameplayCatalog& catalog);
	static void Run_SpawnGroups(TESTS& tests, CGameplayCatalog& catalog);
	static void Run_WaveMonsterButtons(TESTS& tests);
	static void Run_ValtanDash(
		TESTS& tests,
		CGameplayCatalog& catalog,
		const char* VALTAN_WALL_COLLISION_STATE,
		float VALTAN_WALL_CENTER_X,
		float VALTAN_WALL_CENTER_Y,
		float VALTAN_WALL_CENTER_Z);
	static void Run_ValtanTest(TESTS& tests);
	static void Run_ValtanResetlessNext(
		TESTS& tests, const char* VALTAN_WALL_COLLISION_STATE, bool presentationOnly = false);
	static void Run_ValtanReleaseControl(TESTS& tests);
	static void Run_WorldDestruction(TESTS& tests, CGameplayCatalog& catalog, CServerNavigation& navigation);
};

NS_END
