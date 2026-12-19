#include "GameData_Manager.h"
#include "Server_Defines.h"
#include "Room_Manager.h"
#include "Session_Manager.h"
#include "ServerGameplayFile.h"

using namespace LostArk::Server::ServerGameplayFile;

NS_BEGIN(LostArk::Server)

// Run이 소켓을 열기 전에 호출한다. 세대와 수치 조회, 공유 방 일체를 준비하고 세션 잠금 안에서 함께 공개한다.
bool CGameData_Manager::Initialize_Gameplay(CRoom_Manager& rooms)
{
#ifdef _DEBUG
	string processMutexStatus;
	// 판단 1. 프로세스 간 기록권을 확보한 뒤에만 활성 게임 데이터와 수치 장부를 연다. 서로 다른 서버가 같은 활성 파일을 동시에 결정하지 않게 한다.
	if (!CGameData_Manager::Acquire_RuntimeGameplayProcessMutex(m_hRuntimeGameplayProcessMutex, processMutexStatus))
	{
		std::cerr << "Server runtime gameplay lock acquisition failed. Status=" << processMutexStatus << '\n';
		return false;
	}
#endif

	// 먼저 설치된 gameplay와 실제 bootstrap 내용의 식별자를 준비한다.
	// 네트워크를 열기 전이므로 실패한 초기 후보를 세션이 관찰하지 않는다.
	auto packagedGameplayCatalog = std::make_shared<CGameplayCatalog>();

	if (!packagedGameplayCatalog->Load())
	{
		std::cerr << "Process gameplay generation failed to initialize. Status="
				  << packagedGameplayCatalog->Get_Status() << '\n';
		return false;
	}

	shared_ptr<const CGameplayCatalog> packagedGameplayGeneration = std::move(packagedGameplayCatalog);
	shared_ptr<const CGameplayCatalog> initialGameplayGeneration = packagedGameplayGeneration;
	GameplayDataRevision initialNonValtanGameplayRevision{};
	string nonValtanStatus;
	const std::filesystem::path runtimeGameplayBootstrap = Resolve_RuntimeGameplayBootstrap();

	if (runtimeGameplayBootstrap.empty() ||
		!Build_NonValtanGameplayRevision(runtimeGameplayBootstrap, initialNonValtanGameplayRevision, nonValtanStatus))
	{
		std::cerr << "Process non-Valtan gameplay identity failed to initialize. "
					 "Status="
				  << (nonValtanStatus.empty() ? "Runtime gameplay bootstrap is unavailable" : nonValtanStatus) << '\n';
		return false;
	}

	RUNTIME_ACTIVE_GAMEPLAY_GENERATION packagedRuntimeGeneration{};
	packagedRuntimeGeneration.eSource = RUNTIME_GAMEPLAY_GENERATION_SOURCE::PACKAGED_BASELINE;
	packagedRuntimeGeneration.Revision = packagedGameplayGeneration->Get_ActiveRevision();

	if (!Hash_FileSha256(runtimeGameplayBootstrap, packagedRuntimeGeneration.BootstrapContentRevision, nonValtanStatus))
	{
		std::cerr << "Process gameplay content identity failed: " << nonValtanStatus << '\n';
		return false;
	}

	packagedRuntimeGeneration.NonValtanGameplayRevision = initialNonValtanGameplayRevision;
	RUNTIME_ACTIVE_GAMEPLAY_GENERATION initialRuntimeGeneration = packagedRuntimeGeneration;
	bool initialGenerationIsCandidate = false;
#ifdef _DEBUG
	string runtimeRecoveryStatus;
	if (!CGameData_Manager::Load_RuntimeActiveGameplayGeneration(
			Resolve_RuntimeActiveGameplayRoot(),
			packagedGameplayGeneration,
			packagedRuntimeGeneration,
			initialGameplayGeneration,
			initialRuntimeGeneration,
			initialGenerationIsCandidate,
			runtimeRecoveryStatus))
	{
		std::cerr << "Runtime active gameplay recovery failed closed. Status=" << runtimeRecoveryStatus << '\n';
		return false;
	}
#endif

	CRoom_Manager::SHARED_WORLDS stagedWorlds;

	if (!rooms.Stage_StartupWorlds(initialGameplayGeneration, stagedWorlds))
	{
		return false;
	}

	// 활성 세대에 대응하는 수치 조회/저장 계층을 준비한 뒤 WinSock과 listener를 연다.
	string numericStatus;

	if (!m_NumericBalanceStore.Initialize(initialGameplayGeneration, numericStatus))
	{
		std::cerr << "Numeric balance initialization failed: " << numericStatus << '\n';
		return false;
	}

	{
		scoped_lock lock{m_SessionManager.m_SessionsMutex};
		rooms.Install_StartupWorldsLocked(std::move(stagedWorlds));
		m_pActiveGameplayGeneration = std::move(initialGameplayGeneration);
		m_ActiveGameplayBootstrapContentRevision = initialRuntimeGeneration.BootstrapContentRevision;
		m_ActiveNonValtanGameplayRevision = initialRuntimeGeneration.NonValtanGameplayRevision;
		m_isActiveGameplayGenerationFromCandidate = initialGenerationIsCandidate;
#ifdef _DEBUG
		m_isRuntimeActivePersistenceEnabled = true;
#else
		m_isRuntimeActivePersistenceEnabled = false;
#endif
	}
	return true;
}

// 방과 세션 worker가 합류한 후 호출한다. 방과 활성 세대는 같은 잠금에서 폐기하며 남은 제어 이벤트도 회수한다.
void CGameData_Manager::Shutdown_Gameplay(CRoom_Manager& rooms)
{
	{
		scoped_lock lock{m_SessionManager.m_SessionsMutex};
		rooms.Install_StartupWorldsLocked({});
		m_pActiveGameplayGeneration.reset();
		m_ActiveGameplayBootstrapContentRevision = {};
		m_ActiveNonValtanGameplayRevision = {};
		m_isActiveGameplayGenerationFromCandidate = false;
		m_isRuntimeActivePersistenceEnabled = false;
	}
	m_DataRevisionResponseTombstones.clear();
	{
		scoped_lock lock{m_ServerControlMutex};

		m_ServerControlEvents.clear();
	}
}

// WinSock 종료 뒤 해제한다. Debug의 다른 서버가 디스크 세대를 복구할 수 있는 시점이다.
void CGameData_Manager::Release_ProcessLock() noexcept
{
	Release_RuntimeGameplayProcessMutex(m_hRuntimeGameplayProcessMutex);
}

NS_END
