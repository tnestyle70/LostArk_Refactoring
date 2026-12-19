#include "ServerStartOptions.h"
#include "Server_Defines.h"
#include <charconv>

// 유효한 후보만 호출자에게 돌려준다. 잘못된 옵션으로 리스너를 여는 경우는 없다.
// Server/Private/Main.cpp의 main이 명령행 개수와 문자열 배열을 넘긴다. 유효한 경우에만 반환한 옵션으로 서버가 시작한다.

NS_BEGIN(LostArk::Server)

optional<SERVER_START_OPTIONS> Parse_ServerOptions(const int argumentCount, char** arguments)
{
	SERVER_START_OPTIONS options;

	// 값의 기본값과 옵션 지정 여부를 분리해 같은 옵션의 중복 입력을 거부한다.
	bool hasSmokeTimeout = false;
	bool hasBindAddress = false;
	bool hasPort = false;
	bool hasTransport = false;

	// 값이 필요한 옵션은 뒤 인자 존재를 확인한 뒤 index를 한 번 더 전진시킨다.
	// 숫자 파싱은 일부 prefix만 성공한 문자열을 허용하지 않고 전체 소비와 범위를 함께 검사한다.
	for (int index = 1; index < argumentCount; ++index)
	{
		const string_view argument(arguments[index]);

		// 판단 1. 자동 종료는 밀리초 단위 100~60000만 받는다. 일반 무기한 실행과 검증용 시간 제한을 구분한다.
		if ("--smoke-timeout-ms" == argument)
		{
			if (hasSmokeTimeout || index + 1 >= argumentCount)
			{
				std::cerr << "--smoke-timeout-ms requires one value.\n";
				return nullopt;
			}

			const string_view value(arguments[++index]);
			const auto result =
				std::from_chars(value.data(), value.data() + value.size(), options.automaticShutdownMilliseconds);

			if (result.ec != std::errc{} || result.ptr != value.data() + value.size() ||
				options.automaticShutdownMilliseconds < 100u || options.automaticShutdownMilliseconds > 60000u)
			{
				std::cerr << "Smoke timeout must be an integer from 100 to 60000.\n";
				return nullopt;
			}

			hasSmokeTimeout = true;
			continue;
		}

		// 판단 2. 여기서는 빈 값·길이만 검사한다. 실제 IPv4 해석과 bind 실패는 TcpListener::Open이 진단한다.
		if ("--bind-address" == argument)
		{
			if (hasBindAddress || index + 1 >= argumentCount)
			{
				std::cerr << "--bind-address requires one IPv4 value.\n";
				return nullopt;
			}

			options.bindAddress = arguments[++index];

			if (options.bindAddress.empty() || options.bindAddress.size() > 63u)
			{
				std::cerr << "Bind address is invalid.\n";
				return nullopt;
			}

			hasBindAddress = true;
			continue;
		}

		// 판단 3. 콘솔 Enter 대기를 사용하지 않도록 요청한다. 실제 stdin 종류와 최종 대기 방식은 Run이 결정한다.
		if ("--headless" == argument)
		{
			if (options.headless)
			{
				std::cerr << "--headless may be specified only once.\n";
				return nullopt;
			}

			options.headless = true;
			continue;
		}

		// 판단 4. 리스너와 같은 16비트 형식으로 읽는다. from_chars가 상한 초과를, 아래 검사가 포트 0을 거부한다.
		if ("--port" == argument)
		{
			if (hasPort || index + 1 >= argumentCount)
			{
				std::cerr << "--port requires one value.\n";
				return nullopt;
			}

			const string_view value(arguments[++index]);
			const auto result = std::from_chars(value.data(), value.data() + value.size(), options.serverPort);

			if (result.ec != std::errc{} || result.ptr != value.data() + value.size() || 0u == options.serverPort)
			{
				std::cerr << "Port must be an integer from 1 to 65535.\n";
				return nullopt;
			}

			hasPort = true;
			continue;
		}

		// 판단 5. 전송 방식은 select와 IOCP 중 하나만 한 번 지정할 수 있다. 값 누락·중복·알 수 없는 이름으로 서버가 잘못된 수신 구현을 켜지 않게 한다.
		if ("--transport" == argument)
		{
			if (hasTransport || ++index >= argumentCount)
			{
				std::cerr << "--transport requires select or iocp.\n";
				return nullopt;
			}

			const string_view mode(arguments[index]);

			if (mode != "select" && mode != "iocp")
			{
				std::cerr << "Unknown transport. Choose select or iocp.\n";
				return nullopt;
			}

			hasTransport = true;
			options.useIocp = mode == "iocp";
			continue;
		}

		// 판단 6. 선택적 UDP 포트는 이미 값이 지정됐는지 검사한 뒤 실제 포트 범위로 변환한다. 잘못된 값을 기본 포트로 간주해 다른 endpoint를 열지 않는다.
		if ("--udp-port" == argument)
		{
			if (options.udpPort.has_value() || ++index >= argumentCount)
			{
				std::cerr << "--udp-port requires one port.\n";
				return nullopt;
			}

			const string_view value(arguments[index]);
			uint16_t port = 0;
			const auto parsed = std::from_chars(value.data(), value.data() + value.size(), port);

			if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size())
			{
				std::cerr << "UDP port must be an integer from 0 to 65535.\n";
				return nullopt;
			}

			options.udpPort = port;
			continue;
		}

		std::cerr
			<< "Usage: Server [--bind-address IPv4] [--port 1..65535] [--transport select|iocp] [--udp-port 0..65535] "
			   "[--headless] [--smoke-timeout-ms 100..60000]\n";
		return nullopt;
	}

	if (options.udpPort.has_value() && !options.useIocp)
	{
		std::cerr << "--udp-port requires --transport iocp.\n";
		return nullopt;
	}

	return options;
}

NS_END
