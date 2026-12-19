#include "GameData_Manager.h"
#include "../../Build/Tool_Defines.h"
#include "ServerGameplayContractTests.h"
#include "ServerGameplayContractTests_Runner.h"

#ifdef _DEBUG
#include <crtdbg.h>

#endif

// 검사는 한 번에 하나를 선택한다. 개별 검사와 오프라인 복구의 종료 코드를 호출자에게 그대로 전달한다.
// 명령줄에서 프로그램을 시작할 때 CRT가 호출하며 실행 결과를 종료 코드로 돌려준다.
int main(const int argumentCount, char** arguments)
{
#ifdef _DEBUG
	// Debug assertion을 대화상자 대신 stderr로 보내 자동 실행에서도 진단을 수집할 수 있게 한다.
	_CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
	_CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
#endif
	// 판단 1. 진단 프로그램은 한 번에 한 명령의 종료 코드를 전달한다. 인자가 없거나 둘 이상이면 검사를 선택하지 않고 사용법을 돌려준다.
	if (argumentCount != 2)
	{
		cerr << "Usage: ServerDiagnostics <standalone command>\n";
		return 2;
	}

	const string_view command(arguments[1]);

	if (command == "--contract-test")
	{
		return LostArk::Server::Run_ServerGameplayContractTests();
	}

	if (command == "--character-admission-contract-test")
	{
		return LostArk::Server::CServerGameplayContractRunner::Run_CharacterAdmissionOnly();
	}

	if (command == "--maharaka-ai-contract-test")
	{
		return LostArk::Server::CServerGameplayContractRunner::Run_MaharakaAI();
	}

	if (command == "--colosseum-contract-test")
	{
		return LostArk::Server::CServerGameplayContractRunner::Run_ColosseumOnly();
	}

	if (command == "--guide-ai-contract-test")
	{
		return LostArk::Server::CServerGameplayContractRunner::Run_GuideAI();
	}

	if (command == "--valtan-pattern-control-contract-test")
	{
		return LostArk::Server::CServerGameplayContractRunner::Run_ValtanPatternControl();
	}

	if (command == "--battle-items-contract-test")
	{
		return LostArk::Server::CServerGameplayContractRunner::Run_BattleItemsOnly();
	}

	if (command == "--character-state-contract-test")
	{
		return LostArk::Server::CServerGameplayContractRunner::Run_CharacterStateOnly();
	}

	if (command == "--room-ping-contract-test")
	{
		return LostArk::Server::CServerGameplayContractRunner::Run_RoomPing();
	}

	if (command == "--kouku-draft-contract-test")
	{
		return LostArk::Server::CServerGameplayContractRunner::Run_KoukuDraft();
	}

	if (command == "--kouku-product-contract-test")
	{
		return LostArk::Server::CServerGameplayContractRunner::Run_KoukuProductOnly();
	}

	if (command == "--valtan-presentation-contract-test")
	{
		return LostArk::Server::CServerGameplayContractRunner::Run_ValtanPresentationOnly();
	}

	if (command == "--numeric-balance-contract-test")
	{
		return LostArk::Server::CServerGameplayContractRunner::Run_NumericBalanceOnly();
	}

	if (command == "--valtan-lifecycle-contract-test")
	{
		return LostArk::Server::CServerGameplayContractRunner::Run_ValtanLifecycleOnly();
	}

	if (command == "--colosseum-match-contract-test")
	{
		return LostArk::Server::CServerGameplayContractRunner::Run_ColosseumMatch();
	}

	if (command == "--colosseum-combat-contract-test")
	{
		return LostArk::Server::CServerGameplayContractRunner::Run_ColosseumCombat();
	}

	if (command == "--skill-stages-contract-test")
	{
		return LostArk::Server::CServerGameplayContractRunner::Run_SkillStagesOnly();
	}

	if (command == "--kouku-dice-hit-contract-test")
	{
		return LostArk::Server::CServerGameplayContractRunner::Run_KoukuDiceDamageContracts();
	}

	// 기존 조커 표적/종료 방향 검사를 단독 실행해 실제 Room tick 결과를 확인한다.
	if (command == "--kouku-joker-aim-contract-test")
	{
		return LostArk::Server::CServerGameplayContractRunner::Run_KoukuJokerAimContracts();
	}

	if (command == "--kouku-raid-contract-test")
	{
		return LostArk::Server::CServerGameplayContractRunner::Run_KoukuRaid();
	}

	if (command == "--npc-raid-return-contract-test")
	{
		return LostArk::Server::CServerGameplayContractRunner::Run_NpcRaidReturn();
	}

	if (command == "--kouku-bundle-contract-test")
	{
		return LostArk::Server::Run_ServerGameplayContractTests(false, false, true);
	}

	if (command == "--card-maze-contract-test")
	{
		return LostArk::Server::Run_ServerCardMazeContractTests();
	}

	if (command == "--bingo-contract-test")
	{
		return LostArk::Server::Run_ServerBingoContractTests();
	}

	if (command == "--vehicle-riding-contract-test")
	{
		return LostArk::Server::Run_ServerVehicleRidingContractTests();
	}

	if (command == "--debug-teleport-contract-test")
	{
		return LostArk::Server::Run_ServerGameplayContractTests(false, true);
	}

	if (command == "--world-playback-contract-test")
	{
		return LostArk::Server::Run_ServerGameplayContractTests(false, false, false, true);
	}

	if (command == "--kouku-object-overlap-contract-test")
	{
		return LostArk::Server::Run_ServerKoukuObjectOverlapContractTests();
	}

	if (command == "--kouku-showtime-bomb-contract-test")
	{
		return LostArk::Server::CServerGameplayContractRunner::Run_ShowtimeBombs();
	}

	if (command == "--kouku-support-surface-contract-test")
	{
		return LostArk::Server::Run_ServerKoukuSupportSurfaceContractTests();
	}

	if (command == "--valtan-arena-support-contract-test")
	{
		return LostArk::Server::CServerGameplayContractRunner::Run_ValtanArenaSupport();
	}

	if (command == "--navigation-contract-test")
	{
		return LostArk::Server::Run_ServerNavigationContractTests();
	}

	if (command == "--dimensionmaster-ground-target-contract")
	{
		return LostArk::Server::Run_ServerGameplayContractTests(true);
	}

	// 명시적 reset은 네트워크 listener를 시작하지 않는 별도 경로다.
	// 실제 Debug 허용·process mutex·디스크 세대 검증은 ServerApp의 reset 함수가 맡는다.
	if (command == "--reset-valtan-runtime-to-packaged")
	{
		return LostArk::Server::CGameData_Manager::Reset_ValtanRuntimeToPackaged();
	}

	cerr << "Unknown ServerDiagnostics command: " << command << '\n';

	return 2;
}
