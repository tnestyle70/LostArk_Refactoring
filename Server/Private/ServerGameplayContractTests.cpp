#include "ServerGameplayContractTests.h"
#include "Server_Defines.h"
#include "ServerGameplayContractTests_Runner.h"

NS_BEGIN(LostArk::Server)

// 검사 호출 · main(Main.cpp)
int Run_ServerGameplayContractTests(
	const bool dimensionMasterGroundTargetOnly,
	const bool debugTeleportOnly,
	const bool koukuBundlesOnly,
	const bool worldPlaybackOnly)
{
	CONTRACT_TEST_RUN_CONTEXT
		context{dimensionMasterGroundTargetOnly, debugTeleportOnly, koukuBundlesOnly, worldPlaybackOnly, 1};

	struct TEST_RUN_CONTRACT final
	{
		static void Run(void* opaque)
		{
			CONTRACT_TEST_RUN_CONTEXT& context = *static_cast<CONTRACT_TEST_RUN_CONTEXT*>(opaque);
			context.result = CServerGameplayContractRunner::Run(context);
		}
	};

	const auto runContract = &TEST_RUN_CONTRACT::Run;

	if (!Run_WithContractWorkerStack(runContract, &context))
	{
		std::cerr << "[FAILURE] Server gameplay contract worker did not complete\n";
		return 1;
	}

	return context.result;
}

NS_END
