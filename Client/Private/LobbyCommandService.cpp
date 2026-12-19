#include "LobbyCommandService.h"

// token 최대값에 도달하면 접수를 거부해 다음 증가의 wrap을 피한다.

#include "Client_StdDefines.h"

// 접수·취소·소비·상태 조회가 같은 대기 명령을 동시에 바꾸지 않게 한다.
// 명령 한 개의 값과 대기 없음 상태를 함께 저장한다.

// 프로세스 수명 대기 칸이다. mutex는 명령과 token·상태 문자열 접근을 함께 보호한다.
static mutex g_CommandMutex;
static optional<Client::LOBBY_COMMAND> g_PendingCommand;
static Client::LOBBY_COMMAND_TOKEN g_iNextToken = 1;
static string g_Status = "No lobby command is pending.";

NS_BEGIN(Client)
// 직접 호출 위치 · CLevel_Lobby::Submit_ProductCommand(Level_Lobby.cpp).
bool_t CLobbyCommandService::Request(const LOBBY_STAGE eStage)
{
	//64 bits, 8 bytes의 LOBBY_COMMAND_TOKEN을 using으로 선언한 것을 사용해서
	//LOBBY_COMMAND_TOKEN으로 사용한다. 그냥 int64_t로 써도 무방하다.
	uint64_t ignoredToken = INVALID_LOBBY_COMMAND_TOKEN;

	//LOBBY_COMMAND_TOKEN ignoredToken = INVALID_LOBBY_COMMAND_TOKEN;

	return Request(eStage, LOBBY_COMMAND_PURPOSE::GAMEPLAY, ignoredToken);
}

// 결과 토큰이 필요 없는 호출은 지역 토큰을 사용해 단계·목적을 받는 로비 명령 요청에 위임한다.
bool_t CLobbyCommandService::Request(const LOBBY_STAGE eStage, const LOBBY_COMMAND_PURPOSE purpose)
{
	uint64_t ignoredToken = INVALID_LOBBY_COMMAND_TOKEN;

	//LOBBY_COMMAND_TOKEN ignoredToken = INVALID_LOBBY_COMMAND_TOKEN;
	return Request(eStage, purpose, ignoredToken);
}

// 별도 목적을 지정하지 않은 단계 요청은 GAMEPLAY로 보내고 발급한 토큰을 outToken으로 돌려준다.
bool_t CLobbyCommandService::Request(const LOBBY_STAGE eStage, LOBBY_COMMAND_TOKEN& outToken)
{
	return Request(eStage, LOBBY_COMMAND_PURPOSE::GAMEPLAY, outToken);
}

bool_t CLobbyCommandService::Request(
	const LOBBY_STAGE eStage, const LOBBY_COMMAND_PURPOSE purpose, LOBBY_COMMAND_TOKEN& outToken)
{
	// END 표식과 TEST 이외의 편집 목적을 거부한다. 아래 접수까지 성공해야 유효 token이 나온다.
	outToken = INVALID_LOBBY_COMMAND_TOKEN;

	if (LOBBY_STAGE::END == eStage || LOBBY_COMMAND_PURPOSE::END == purpose ||
		(LOBBY_COMMAND_PURPOSE::MAP_EDITOR_WORKSPACE == purpose && LOBBY_STAGE::TEST != eStage))
	{
		scoped_lock lock{g_CommandMutex};
		g_Status = "Rejected invalid lobby command.";
		return false;
	}

	scoped_lock lock{g_CommandMutex};

	// 판단 1. 이미 대기 중이면 교체하지 않는다. 소비 또는 일치 token의 취소 뒤에 새 요청을 받을 수 있다.
	if (g_PendingCommand.has_value())
	{
		g_Status = "A lobby command is already pending.";
		return false;
	}

	if ((numeric_limits<LOBBY_COMMAND_TOKEN>::max)() == g_iNextToken)
	{
		g_Status = "Lobby command token space is exhausted.";
		return false;
	}

	outToken = g_iNextToken++;
	// 여기서는 명령 값만 저장한다. 접속·Server 승인·Level 전환은 이후 Lobby 소비 경로가 수행한다.
	g_PendingCommand = LOBBY_COMMAND{eStage, purpose, outToken};

	g_Status = "Lobby command staged with token " + std::to_string(outToken) + ".";

	return true;
}

// 호출 위치 · CLevel_CharacterSelect::Enter_Stage(Level_CharacterSelect.cpp)
bool_t CLobbyCommandService::Cancel(const LOBBY_COMMAND_TOKEN token, const char_t* pReason)
{
	// 판단 1. g_PendingCommand의 참조를 해제한다.
	if (INVALID_LOBBY_COMMAND_TOKEN == token || nullptr == pReason || '\0' == *pReason)
	{
		scoped_lock lock{g_CommandMutex};
		g_Status = "Rejected invalid lobby command cancellation.";
		return false;
	}

	scoped_lock lock{g_CommandMutex};

	if (!g_PendingCommand.has_value() || g_PendingCommand->iToken != token)
	{
		g_Status = "Lobby command cancellation token did not match.";
		return false;
	}

	g_PendingCommand.reset();
	g_Status = string("Lobby command cancelled: ") + pReason;

	return true;
}

bool_t CLobbyCommandService::Try_Consume(LOBBY_COMMAND& outCommand)
{
	scoped_lock lock{g_CommandMutex};

	// 판단 1. g_PendingCommand가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (!g_PendingCommand.has_value())
	{
		return false;
	}

	outCommand = *g_PendingCommand;
	g_PendingCommand.reset();
	g_Status = "Lobby command consumed.";

	return true;
}

string CLobbyCommandService::Get_Status()
{
	scoped_lock lock{g_CommandMutex};

	return g_Status;
}
NS_END
