// 서버 프로세스의 접속·세션·고정 tick 방 실행을 관리하고, 월드 전환·데이터 세대 교체·종료를 조율한다.

// 프로세스 소유 세션·룸·데이터 트랜잭션을 구현하는 선언이다.
#include "GameData_Manager.h"
#include "Server_Defines.h"
#include <initializer_list>
#include "Session_Manager.h"

// 수락한 소켓을 세션으로 옮기고, 송신 큐·종료 진단·수신 콜백을 연결한다.
#include "ClientSession.h"

// 공유 메시지의 Read_Message/Write_Message와 프로토콜 enum을 사용한다.
#include "Network/PacketMessages.h"
// 수신 payload를 읽고 남은 바이트까지 검사해 패킷별 입력 계약을 확인한다.
#include "Network/PacketReader.h"
// 데이터 확정·수치 조정·진단 응답을 세션의 송신 프레임으로 직렬화한다.
#include "Network/PacketWriter.h"

// SOCKET의 실패 값·WSA 오류 코드와 수락 실패 소켓의 closesocket을 사용한다.
#include <WinSock2.h>
// CNG SHA-256으로 bootstrap·manifest의 실제 바이트 식별자를 계산한다.
#include <bcrypt.h>

// stdin을 가져와 콘솔 입력을 사용할 수 있는 프로세스인지 검사한다.
#include <cstdio>
// _fileno와 _isatty로 리디렉션 입력을 판별해 headless 대기를 선택한다.
#include <io.h>

// 30 Hz 룸 주기, 트랜잭션 제한 시간, Unix 진단 시각을 서로 맞는 시계로 계산한다.

// 모듈 경로를 받는 고정 크기 진단용 버퍼를 둔다.

// locale 영향 없이 JSON 정수와 bootstrap 버전·행 수를 파싱한다.
#include <charconv>
// 후보 경로·파일 크기·심볼릭 링크·정규 경로와 영속화 파일을 검사한다.

// 후보 파일을 읽고 세션·룸 진단 로그를 기록한다.

// 프로세스 시작·종료·실패를 콘솔에 알리고 대화형 종료 입력을 기다린다.
// JSON 정수와 Win32 청크 길이의 자료형 상한을 검사한다.

// 후보 artifact 경로 중복과 presentation lane의 정확한 집합을 검사한다.

// 연결 종료 시 수집한 값들을 한 JSON 진단 문자열로 조립한다.

// 소유권을 옮기지 않고 메모리 바이트 범위를 SHA-256 함수에 전달한다.

// 경로 식별자, 파싱 문자열, 실패 이유와 송신 응답 텍스트를 소유한다.

// 준비된 세션·룸·명령·트랜잭션 값을 다음 소유 컨테이너로 이동한다.

// JSON 트리, 파일 바이트, 참여 룸과 일괄 종료 세션의 수명을 보관한다.

// 아래 BCrypt 호출이 사용하는 Windows CNG import library를 링크한다.
#pragma comment(lib, "bcrypt.lib")

#include "ServerGameplayFile.h"

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server::ServerGameplayFile)
using LostArk::Shared::GameplayDataRevision;

// 세션 종료와 스케줄러 로그를 외부 기록과 대조하도록 Unix epoch 밀리초를 만든다.
// 경과 시간 제한에는 이 벽시계 대신 steady_clock을 사용한다.
// 호출 · ServerGameplayFile::Build_ServerSessionDiagnosticJson
uint64_t Current_UnixMilliseconds()
{
	return static_cast<uint64_t>(
		std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
			.count());
}

// 종료 이유·주소처럼 런타임에서 받은 문자열을 JSON 문자열 내부에 넣을 수 있게 이스케이프한다.
// 따옴표 자체는 호출자가 붙이며, 원본 입력을 소유하거나 변경하지 않는다.
// 호출 · ServerGameplayFile::Build_ServerSessionDiagnosticJson
string Escape_JsonString(const string_view value)
{
	string escaped;
	escaped.reserve(value.size());
	constexpr char HEX[] = "0123456789abcdef";

	for (const unsigned char character : value)
	{
		switch (character)
		{
		case '"':
			escaped += "\\\"";
			break;
		case '\\':
			escaped += "\\\\";
			break;
		case '\b':
			escaped += "\\b";
			break;
		case '\f':
			escaped += "\\f";
			break;
		case '\n':
			escaped += "\\n";
			break;
		case '\r':
			escaped += "\\r";
			break;
		case '\t':
			escaped += "\\t";
			break;
		default:
			// 판단 1. 종료 원인에서 특수 표기가 없는 제어 바이트까지 그대로 두면 로그의 JSON 문자열이 깨진다. 0x20 미만의 나머지 문자는 두 자리 16진수 이스케이프로 남긴다.
			if (character < 0x20u)
			{
				escaped += "\\u00";
				escaped.push_back(HEX[(character >> 4u) & 0x0fu]);
				escaped.push_back(HEX[character & 0x0fu]);
			}
			else
			{
				escaped.push_back(static_cast<char>(character));
			}
			break;
		}
	}

	return escaped;
}

// 실행 파일 옆 Diagnostics 폴더에 프로세스별 JSONL 경로를 만든다.
// 모듈 경로나 폴더 생성이 실패하면 빈 경로를 반환해 호출자가 기록 실패를 알린다.
// 호출 · CRoom_Manager::Update_Rooms(Room_Manager.cpp), CSession_Manager::Handle_SessionClosed(Session_Manager.cpp)
std::filesystem::path Resolve_ServerSessionDiagnosticPath()
{
	array<wchar_t, 32768u> modulePath{};
	const DWORD length = ::GetModuleFileNameW(nullptr, modulePath.data(), static_cast<DWORD>(modulePath.size()));

	if (0u == length || length >= modulePath.size())
	{
		return {};
	}

	error_code error;
	const std::filesystem::path diagnosticDirectory =
		std::filesystem::path{modulePath.data()}.parent_path() / L"Diagnostics";

	std::filesystem::create_directories(diagnosticDirectory, error);

	if (error)
	{
		return {};
	}

	return diagnosticDirectory / (L"server-session-" + std::to_wstring(::GetCurrentProcessId()) + L".jsonl");
}

// 프로세스별 룸 성능 로그는 현재 파일과 이전 파일을 각각 최대 4 MiB로 유지한다.
// 호출 · CRoom_Manager::Update_Rooms(Room_Manager.cpp)
bool Append_BoundedRoomPerformanceDiagnostic(const std::filesystem::path& path, const string_view line) noexcept
{
	constexpr std::uintmax_t MAX_FILE_BYTES = 4u * 1024u * 1024u;

	try
	{
		// 판단 1. 한 진단 행 자체가 파일 한도 이상이면 회전으로 해결할 수 없다. 파일을 열거나 직전 기록을 밀어내기 전에 행을 거절한다.
		if (path.empty() || line.size() >= MAX_FILE_BYTES)
		{
			return false;
		}

		error_code error;
		const bool exists = std::filesystem::exists(path, error);

		if (error)
		{
			return false;
		}

		const auto currentBytes = exists ? std::filesystem::file_size(path, error) : 0u;

		if (error)
		{
			return false;
		}

		// 판단 2. 새 줄을 넣으면 진단 파일 상한을 넘을 때만 이전 로그를 교체한다. 한 줄 길이와 개행까지 포함해 현재 파일이 제한 없이 자라지 않게 한다.
		if (currentBytes > MAX_FILE_BYTES - (line.size() + 1u))
		{
			auto previousPath = path;
			previousPath.replace_extension(L".previous.log");
			std::filesystem::remove(previousPath, error);

			if (error)
			{
				return false;
			}

			std::filesystem::rename(path, previousPath, error);

			if (error)
			{
				return false;
			}
		}

		ofstream log{path, std::ios::binary | std::ios::app};

		if (!log)
		{
			return false;
		}

		log << line << '\n';
		log.flush();
		return static_cast<bool>(log);
	}
	catch (...)
	{
		return false; // 진단 I/O 실패는 시뮬레이션 오류로 전파하지 않는다.
	}
}

// On_SessionClosed가 잠금별로 복사한 종료 원인·바인딩·송신 통계를 한 행으로 직렬화한다.
// 입력은 값 스냅샷이며 이 함수가 세션이나 룸 상태를 다시 조회하지 않는다.
// 호출 · CSession_Manager::Handle_SessionClosed(Session_Manager.cpp)
string Build_ServerSessionDiagnosticJson(
	const LostArk::Server::SESSION_ID sessionId,
	const LostArk::Server::CLIENT_SESSION_PEER_ENDPOINT& peer,
	const LostArk::Server::CLIENT_SESSION_CLOSE_DIAGNOSTIC& diagnostic,
	const LostArk::Shared::WORLD_ID worldId,
	const LostArk::Shared::PLAYER_ID playerId,
	const bool wasBound,
	const bool leaveEnqueued,
	const LostArk::Server::CLIENT_SESSION_OUTBOUND_METRICS& metrics)
{
	const uint64_t occurredAt =
		0u == diagnostic.iOccurredUnixMilliseconds ? Current_UnixMilliseconds() : diagnostic.iOccurredUnixMilliseconds;
	ostringstream json;
	json << "{\"schema\":\"lostark.server-session-diagnostic\""
		 << ",\"formatVersion\":1"
		 << ",\"event\":\"connection.closed\""
		 << ",\"processId\":" << ::GetCurrentProcessId()
#ifdef _DEBUG
		 << ",\"buildConfig\":\"Debug\""
#else
		 << ",\"buildConfig\":\"Release\""
#endif
		 << ",\"networkProtocolVersion\":" << static_cast<uint16_t>(LostArk::Shared::NETWORK_PROTOCOL_VERSION)
		 << ",\"occurredUnixMs\":" << occurredAt << ",\"sessionId\":" << sessionId << ",\"peerAddress\":\""
		 << Escape_JsonString(peer.strAddress) << "\",\"peerPort\":" << peer.iPort << ",\"reason\":\""
		 << LostArk::Shared::To_SessionDiagnosticReasonName(diagnostic.eReason) << '"'
		 << ",\"nativeErrorCode\":" << diagnostic.iNativeErrorCode << ",\"context\":\""
		 << Escape_JsonString(diagnostic.strContext) << '"'
		 << ",\"lastInboundPacket\":" << static_cast<uint16_t>(diagnostic.eLastInboundPacket)
		 << ",\"lastInboundUnixMs\":" << diagnostic.iLastInboundUnixMilliseconds << ",\"lastInboundAgeMs\":"
		 << (0u != diagnostic.iLastInboundUnixMilliseconds && occurredAt >= diagnostic.iLastInboundUnixMilliseconds
				 ? occurredAt - diagnostic.iLastInboundUnixMilliseconds
				 : 0u)
		 << ",\"worldId\":" << static_cast<uint16_t>(worldId) << ",\"playerId\":" << playerId
		 << ",\"wasBound\":" << (wasBound ? "true" : "false")
		 << ",\"leaveEnqueued\":" << (leaveEnqueued ? "true" : "false") << ",\"outbound\":{"
		 << "\"queuedFramesAtClose\":" << diagnostic.iQueuedFrameCountAtClose
		 << ",\"queuedBytesAtClose\":" << diagnostic.iQueuedByteCountAtClose
		 << ",\"queuedFramesAfterClose\":" << metrics.iCurrentQueuedFrameCount
		 << ",\"queuedBytesAfterClose\":" << metrics.iCurrentQueuedByteCount
		 << ",\"frameHighWatermark\":" << metrics.iQueuedFrameHighWatermark
		 << ",\"byteHighWatermark\":" << metrics.iQueuedByteHighWatermark
		 << ",\"reliableEnqueued\":" << metrics.iReliableEnqueuedFrameCount
		 << ",\"reliableRejected\":" << metrics.iReliableRejectedFrameCount
		 << ",\"snapshotEnqueued\":" << metrics.iSnapshotEnqueuedFrameCount
		 << ",\"snapshotCoalesced\":" << metrics.iSnapshotCoalescedFrameCount
		 << ",\"snapshotDropped\":" << metrics.iSnapshotDroppedFrameCount
		 << ",\"sentFrames\":" << metrics.iSentFrameCount << ",\"sentBytes\":" << metrics.iSentByteCount
		 << ",\"sendFailures\":" << metrics.iSendFailureCount
		 << ",\"lastSendUs\":" << metrics.iLastFrameSendMicroseconds
		 << ",\"maxSendUs\":" << metrics.iMaximumFrameSendMicroseconds << "}}";

	return json.str();
}

// 후보 manifest와 영속화 포인터에 필요한 JSON 종류만 표현한다.
// 부동소수점은 revision 정규 표현에 쓰지 않으므로 파서에서 거부한다.
enum class JSON_KIND : uint8_t
{
	OBJECT,
	ARRAY,
	STRING,
	INTEGER,
	BOOLEAN,
	NULL_VALUE
};

// 파싱한 문자열과 자식을 값으로 소유한다. 객체 이름과 값은 같은 인덱스가 한 쌍이다.
// 정수는 uint64 크기와 부호를 따로 보관해 부호 변환에 따른 손실을 피한다.
// 주요 사용처 · CSession_Manager::Validate_ServerSessionDiagnosticJson, ServerGameplayFile::Admit_ValtanCandidateGeneration
struct JSON_VALUE final
{
	JSON_KIND eKind = JSON_KIND::NULL_VALUE;
	string String;
	uint64_t Integer = 0u;
	bool isNegative = false;
	bool Boolean = false;
	vector<string> MemberNames;
	vector<JSON_VALUE> MemberValues;
	vector<JSON_VALUE> Elements;
};

// JSON 문자열·bootstrap 입력의 UTF-8을 검증한다. 잘린 연속 바이트, 과잉 인코딩,
// surrogate와 Unicode 상한 밖 값을 거부하며 입력 버퍼를 수정하지 않는다.
// 호출 · ServerGameplayFile::Build_NonValtanGameplayRevisionBytes, ServerGameplayFile::CBoundedJsonParser::Parse_String
bool Is_ValidUtf8(const string_view value)
{
	for (size_t index = 0u; index < value.size();)
	{
		const unsigned char lead = static_cast<unsigned char>(value[index]);

		// 판단 1. ASCII는 한 바이트로 완성된다. 비ASCII 선두 바이트에서만 뒤따를 바이트 수와 코드 포인트 범위를 검사한다.
		if (lead < 0x80u)
		{
			++index;
			continue;
		}

		size_t count = 0u;
		uint32_t codePoint = 0u;

		if (0xc2u <= lead && lead <= 0xdfu)
		{
			count = 2u;
			codePoint = lead & 0x1fu;
		}
		else if (0xe0u <= lead && lead <= 0xefu)
		{
			count = 3u;
			codePoint = lead & 0x0fu;
		}
		else if (0xf0u <= lead && lead <= 0xf4u)
		{
			count = 4u;
			codePoint = lead & 0x07u;
		}
		else
		{
			return false;
		}

		if (index + count > value.size())
		{
			return false;
		}

		for (size_t offset = 1u; offset < count; ++offset)
		{
			const unsigned char next = static_cast<unsigned char>(value[index + offset]);

			if (0x80u != (next & 0xc0u))
			{
				return false;
			}

			codePoint = (codePoint << 6u) | (next & 0x3fu);
		}

		if ((2u == count && codePoint < 0x80u) || (3u == count && codePoint < 0x800u) ||
			(4u == count && codePoint < 0x10000u) || (0xd800u <= codePoint && codePoint <= 0xdfffu) ||
			codePoint > 0x10ffffu)
		{
			return false;
		}

		index += count;
	}

	return true;
}

// Parse_String이 검증하고 결합한 Unicode code point를 1~4바이트 UTF-8로 덧붙인다.
// 유효성 검사는 호출자 몫이며, 이 함수는 출력 문자열 끝에 인코딩만 추가한다.
// 호출 · ServerGameplayFile::CBoundedJsonParser::Parse_String
void Append_Utf8(const uint32_t codePoint, string& value)
{
	// 판단 1. 파서가 결합한 코드 포인트의 범위에 따라 1~4바이트로 나눈다. ASCII는 그대로 붙이고 더 큰 값은 선두 바이트와 연속 바이트로 저장한다.
	if (codePoint <= 0x7fu)
	{
		value.push_back(static_cast<char>(codePoint));
	}
	else if (codePoint <= 0x7ffu)
	{
		value.push_back(static_cast<char>(0xc0u | (codePoint >> 6u)));
		value.push_back(static_cast<char>(0x80u | (codePoint & 0x3fu)));
	}
	else if (codePoint <= 0xffffu)
	{
		value.push_back(static_cast<char>(0xe0u | (codePoint >> 12u)));
		value.push_back(static_cast<char>(0x80u | ((codePoint >> 6u) & 0x3fu)));
		value.push_back(static_cast<char>(0x80u | (codePoint & 0x3fu)));
	}
	else
	{
		value.push_back(static_cast<char>(0xf0u | (codePoint >> 18u)));
		value.push_back(static_cast<char>(0x80u | ((codePoint >> 12u) & 0x3fu)));
		value.push_back(static_cast<char>(0x80u | ((codePoint >> 6u) & 0x3fu)));
		value.push_back(static_cast<char>(0x80u | (codePoint & 0x3fu)));
	}
}

// 이 파일의 manifest·영속화 JSON을 제한된 트리로 읽는다. 입력 string_view는 차용하므로
// Parse가 끝날 때까지 원본 바이트가 살아 있어야 하며 파서는 한 번의 파싱에 사용한다.
class CBoundedJsonParser final
{
public:
	// BOM·남는 바이트를 거부해 하나의 완전한 JSON 값만 받는다.
	// 실패 시 value에는 부분 파싱 결과가 남을 수 있어 호출자는 지역 후보를 폐기한다.
	// 호출 · CSession_Manager::Validate_ServerSessionDiagnosticJson, ServerGameplayFile::Parse_JsonBytes
	bool Parse(JSON_VALUE& value, string& status)
	{
		if (m_Source.size() >= 3u && static_cast<unsigned char>(m_Source[0]) == 0xefu &&
			static_cast<unsigned char>(m_Source[1]) == 0xbbu && static_cast<unsigned char>(m_Source[2]) == 0xbfu)
		{
			status = "UTF-8 BOM is forbidden in candidate JSON";
			return false;
		}

		Skip_Whitespace();

		if (!Parse_Value(value, 0u, status))
		{
			return false;
		}

		Skip_Whitespace();

		// 판단 1. 한 값을 읽은 뒤 공백을 제외한 바이트가 남았으면 전체 입력은 단일 문서가 아니다. 앞부분이 파싱되었더라도 후보를 성공으로 돌려주지 않는다.
		if (m_iCursor != m_Source.size())
		{
			status = "Candidate JSON has trailing bytes";
			return false;
		}

		return true;
	}

private:
	// Unicode escape의 한 자리를 0~15로 바꾸며, 16진수가 아니면 -1로 거부하게 한다.
	// 호출 · ServerGameplayFile::CBoundedJsonParser::Parse_String
	static int Hex_Nibble(const char value)
	{
		if ('0' <= value && value <= '9')
		{
			return value - '0';
		}

		// 판단 1. 유니코드 이스케이프에는 숫자 외에 대문자·소문자 A~F도 허용된다. 그 밖의 문자는 유효한 하위 4비트와 구분되는 음수로 돌려준다.
		if ('a' <= value && value <= 'f')
		{
			return value - 'a' + 10;
		}

		if ('A' <= value && value <= 'F')
		{
			return value - 'A' + 10;
		}

		return -1;
	}

	// JSON이 허용하는 네 종류 공백만 건너뛰고 다음 토큰 위치에 커서를 둔다.
	// 주요 호출 · ServerGameplayFile::CBoundedJsonParser::Parse, ServerGameplayFile::CBoundedJsonParser::Parse_Array
	void Skip_Whitespace()
	{
		while (m_iCursor < m_Source.size())
		{
			const char value = m_Source[m_iCursor];

			if (' ' != value && '\t' != value && '\r' != value && '\n' != value)
			{
				break;
			}

			++m_iCursor;
		}
	}

	// 중첩 깊이 64와 누적 노드 200000을 넘기기 전에 중단한 뒤 첫 바이트로 분기한다.
	// 자식 파싱이 실패하면 커서와 부분 결과를 되돌리지 않고 상위 호출까지 실패를 전달한다.
	// 주요 호출 · ServerGameplayFile::CBoundedJsonParser::Parse, ServerGameplayFile::CBoundedJsonParser::Parse_Array
	bool Parse_Value(JSON_VALUE& value, const size_t depth, string& status)
	{
		// 판단 1. 문서를 재귀로 읽기 전에 깊이·노드 수·남은 바이트를 함께 제한한다. 자식이 없는 불완전한 입력을 더 내려가 해석하지 않는다.
		if (depth > 64u || ++m_iNodeCount > 200000u || m_iCursor >= m_Source.size())
		{
			status = "Candidate JSON exceeds structural limits";
			return false;
		}

		const char lead = m_Source[m_iCursor];

		if ('{' == lead)
		{
			return Parse_Object(value, depth, status);
		}

		if ('[' == lead)
		{
			return Parse_Array(value, depth, status);
		}

		if ('\"' == lead)
		{
			value.eKind = JSON_KIND::STRING;
			return Parse_String(value.String, status);
		}

		if ('-' == lead || ('0' <= lead && lead <= '9'))
		{
			return Parse_Integer(value, status);
		}

		if (m_Source.substr(m_iCursor, 4u) == "true")
		{
			m_iCursor += 4u;
			value.eKind = JSON_KIND::BOOLEAN;
			value.Boolean = true;
			return true;
		}

		if (m_Source.substr(m_iCursor, 5u) == "false")
		{
			m_iCursor += 5u;
			value.eKind = JSON_KIND::BOOLEAN;
			value.Boolean = false;
			return true;
		}

		if (m_Source.substr(m_iCursor, 4u) == "null")
		{
			m_iCursor += 4u;
			value.eKind = JSON_KIND::NULL_VALUE;
			return true;
		}

		status = "Candidate JSON token is invalid";

		return false;
	}

	// 중복 키와 잘못된 구분자를 거부한다. 이름과 값은 자식 하나를 완전히 읽은 뒤
	// 각 vector의 같은 인덱스에 넣어 이후 정확한 필드 집합 검사와 정규 직렬화에 넘긴다.
	// 호출 · ServerGameplayFile::CBoundedJsonParser::Parse_Value
	bool Parse_Object(JSON_VALUE& value, const size_t depth, string& status)
	{
		value.eKind = JSON_KIND::OBJECT;
		++m_iCursor;
		Skip_Whitespace();

		// 판단 1. 여는 중괄호 바로 뒤에 닫는 중괄호가 오면 이름을 하나도 읽지 않아도 빈 객체가 완성된다. 다른 경우에만 키와 값을 한 쌍씩 요구한다.
		if (m_iCursor < m_Source.size() && '}' == m_Source[m_iCursor])
		{
			++m_iCursor;
			return true;
		}

		while (m_iCursor < m_Source.size())
		{
			string name;

			if (!Parse_String(name, status))
			{
				return false;
			}

			if (std::find(value.MemberNames.begin(), value.MemberNames.end(), name) != value.MemberNames.end())
			{
				status = "Candidate JSON contains a duplicate object member";
				return false;
			}

			Skip_Whitespace();

			if (m_iCursor >= m_Source.size() || ':' != m_Source[m_iCursor++])
			{
				status = "Candidate JSON object separator is invalid";
				return false;
			}

			Skip_Whitespace();
			JSON_VALUE member;

			if (!Parse_Value(member, depth + 1u, status))
			{
				return false;
			}

			value.MemberNames.push_back(std::move(name));
			value.MemberValues.push_back(std::move(member));
			Skip_Whitespace();

			if (m_iCursor >= m_Source.size())
			{
				break;
			}

			if ('}' == m_Source[m_iCursor])
			{
				++m_iCursor;
				return true;
			}

			if (',' != m_Source[m_iCursor++])
			{
				break;
			}

			Skip_Whitespace();
		}

		status = "Candidate JSON object is unterminated";

		return false;
	}

	// 배열 원소의 순서를 유지해 소유한다. 쉼표·닫는 괄호를 검사하며 자식 실패를 전파한다.
	// 호출 · ServerGameplayFile::CBoundedJsonParser::Parse_Value
	bool Parse_Array(JSON_VALUE& value, const size_t depth, string& status)
	{
		value.eKind = JSON_KIND::ARRAY;
		++m_iCursor;
		Skip_Whitespace();

		if (m_iCursor < m_Source.size() && ']' == m_Source[m_iCursor])
		{
			++m_iCursor;
			return true;
		}

		while (m_iCursor < m_Source.size())
		{
			JSON_VALUE element;

			// 판단 1. 완전히 읽은 자식만 목록에 넣는다. 뒤쪽 원소에서 실패하면 그 앞까지 채운 배열은 남을 수 있으므로 상위 파서가 실패한 후보 전체를 버린다.
			if (!Parse_Value(element, depth + 1u, status))
			{
				return false;
			}

			value.Elements.push_back(std::move(element));
			Skip_Whitespace();

			if (m_iCursor >= m_Source.size())
			{
				break;
			}

			if (']' == m_Source[m_iCursor])
			{
				++m_iCursor;
				return true;
			}

			if (',' != m_Source[m_iCursor++])
			{
				break;
			}

			Skip_Whitespace();
		}

		status = "Candidate JSON array is unterminated";

		return false;
	}

	// 따옴표 내부의 escape를 풀고 surrogate 쌍을 하나의 code point로 결합한다.
	// 닫는 따옴표에서 1 MiB 길이와 UTF-8을 확인하며, 실패 중에도 출력은 변경될 수 있다.
	// 호출 · ServerGameplayFile::CBoundedJsonParser::Parse_Object, ServerGameplayFile::CBoundedJsonParser::Parse_Value
	bool Parse_String(string& value, string& status)
	{
		if (m_iCursor >= m_Source.size() || '\"' != m_Source[m_iCursor++])
		{
			status = "Candidate JSON string is invalid";
			return false;
		}

		value.clear();

		while (m_iCursor < m_Source.size())
		{
			const unsigned char raw = static_cast<unsigned char>(m_Source[m_iCursor++]);

			if ('\"' == raw)
			{
				if (value.size() > 1024u * 1024u || !Is_ValidUtf8(value))
				{
					status = "Candidate JSON string exceeds UTF-8 limits";
					return false;
				}

				return true;
			}

			// 판단 1. 일반 byte는 제어 문자만 즉시 거부하고 그대로 모은다. 다중 byte UTF-8의 완결성은 닫는 따옴표를 만났을 때 검사한다.
			if ('\\' != raw)
			{
				if (raw < 0x20u)
				{
					status = "Candidate JSON string contains a control byte";
					return false;
				}

				value.push_back(static_cast<char>(raw));
				continue;
			}

			if (m_iCursor >= m_Source.size())
			{
				break;
			}

			const char escape = m_Source[m_iCursor++];

			switch (escape)
			{
			case '\"':
				value.push_back('\"');
				break;
			case '\\':
				value.push_back('\\');
				break;
			case '/':
				value.push_back('/');
				break;
			case 'b':
				value.push_back('\b');
				break;
			case 'f':
				value.push_back('\f');
				break;
			case 'n':
				value.push_back('\n');
				break;
			case 'r':
				value.push_back('\r');
				break;
			case 't':
				value.push_back('\t');
				break;

			// 유니코드 escape의 16비트 값을 읽고 상위 surrogate이면 뒤의 하위 surrogate까지 소비해 하나의 UTF-8 문자로 만든다.
			case 'u':
			{
				if (m_iCursor + 4u > m_Source.size())
				{
					status = "Candidate JSON unicode escape is incomplete";
					return false;
				}

				uint32_t codePoint = 0u;

				for (size_t index = 0u; index < 4u; ++index)
				{
					const int nibble = Hex_Nibble(m_Source[m_iCursor + index]);

					if (nibble < 0)
					{
						status = "Candidate JSON unicode escape is invalid";
						return false;
					}

					codePoint = (codePoint << 4u) | static_cast<uint32_t>(nibble);
				}

				m_iCursor += 4u;

				// 판단 2. 높은 서로게이트가 나오면 다음 여섯 바이트에 낮은 서로게이트 이스케이프가 있어야 한다. 필요한 두 절반을 확인해 다른 문자를 임의로 조합하지 않는다.
				if (0xd800u <= codePoint && codePoint <= 0xdbffu)
				{
					if (m_iCursor + 6u > m_Source.size() || '\\' != m_Source[m_iCursor] ||
						'u' != m_Source[m_iCursor + 1u])
					{
						status = "Candidate JSON surrogate pair is incomplete";
						return false;
					}

					uint32_t low = 0u;

					for (size_t index = 0u; index < 4u; ++index)
					{
						const int nibble = Hex_Nibble(m_Source[m_iCursor + 2u + index]);

						if (nibble < 0)
						{
							status = "Candidate JSON surrogate escape is invalid";
							return false;
						}

						low = (low << 4u) | static_cast<uint32_t>(nibble);
					}

					if (low < 0xdc00u || low > 0xdfffu)
					{
						status = "Candidate JSON low surrogate is invalid";
						return false;
					}

					m_iCursor += 6u;
					codePoint = 0x10000u + ((codePoint - 0xd800u) << 10u) + (low - 0xdc00u);
				}
				else if (0xdc00u <= codePoint && codePoint <= 0xdfffu)
				{
					status = "Candidate JSON has an unpaired low surrogate";
					return false;
				}

				Append_Utf8(codePoint, value);
				break;
			}
			default:
				status = "Candidate JSON escape is invalid";
				return false;
			}
		}

		status = "Candidate JSON string is unterminated";

		return false;
	}

	// 부호와 크기를 분리해 읽되 선행 0, -0, 소수·지수 표기와 uint64 범위 초과를 거부한다.
	// 같은 의미의 수가 서로 다른 revision 바이트를 만드는 표현을 이 단계에서 제한한다.
	// 호출 · ServerGameplayFile::CBoundedJsonParser::Parse_Value
	bool Parse_Integer(JSON_VALUE& value, string& status)
	{
		value.isNegative = '-' == m_Source[m_iCursor];

		if (value.isNegative)
		{
			++m_iCursor;
		}

		const size_t digits = m_iCursor;

		if (m_iCursor >= m_Source.size() || m_Source[m_iCursor] < '0' || m_Source[m_iCursor] > '9')
		{
			status = "Candidate JSON integer is invalid";
			return false;
		}

		// 판단 1. 첫 자리가 0인데 숫자가 또 이어지면 같은 값을 여러 바이트 표현으로 쓸 수 있다. 이 단계에서 거절해 후보 해시에 쓰는 정수 표기를 제한한다.
		if ('0' == m_Source[m_iCursor] && m_iCursor + 1u < m_Source.size() && '0' <= m_Source[m_iCursor + 1u] &&
			m_Source[m_iCursor + 1u] <= '9')
		{
			status = "Candidate JSON integer has a leading zero";
			return false;
		}

		while (m_iCursor < m_Source.size() && '0' <= m_Source[m_iCursor] && m_Source[m_iCursor] <= '9')
		{
			++m_iCursor;
		}

		if (m_iCursor < m_Source.size() &&
			('.' == m_Source[m_iCursor] || 'e' == m_Source[m_iCursor] || 'E' == m_Source[m_iCursor]))
		{
			status = "Candidate manifest forbids floating-point numbers";
			return false;
		}

		const char* first = m_Source.data() + digits;
		const char* last = m_Source.data() + m_iCursor;
		const auto parsed = std::from_chars(first, last, value.Integer);

		if (parsed.ec != std::errc{} || parsed.ptr != last || (value.isNegative && 0u == value.Integer))
		{
			status = "Candidate JSON integer is out of range";
			return false;
		}

		value.eKind = JSON_KIND::INTEGER;

		return true;
	}

	// 입력은 외부 소유다. 커서·노드 수는 이 파서만 변경하므로 인스턴스를 동시 사용하지 않는다.
	string_view m_Source;
	size_t m_iCursor = 0u;
	size_t m_iNodeCount = 0u;

public:
	// 입력 소유권을 가져오지 않고 커서와 노드 수를 0에서 시작한다.
	// 호출 · ServerGameplayFile::Parse_JsonBytes
	explicit CBoundedJsonParser(const string_view source) : m_Source(source)
	{
	}
};

// 파싱된 객체에서 이름에 대응하는 값을 차용한다. 반환 포인터는 원본 트리의
// 수명과 vector 재할당에 종속되며, 객체가 아니거나 이름이 없으면 nullptr이다.
// 주요 호출 · ServerGameplayFile::Admit_ValtanCandidateGeneration, ServerGameplayFile::Find_Member
const JSON_VALUE* Find_Member(const JSON_VALUE& object, const string_view name)
{
	if (JSON_KIND::OBJECT != object.eKind)
	{
		return nullptr;
	}

	for (size_t index = 0u; index < object.MemberNames.size(); ++index)
	{
		// 판단 1. 이름 벡터에서 일치한 인덱스로 값 벡터의 같은 칸을 차용한다. 값을 복사하지 않으므로 호출자는 원본 파싱 트리가 살아 있는 동안만 읽는다.
		if (object.MemberNames[index] == name)
		{
			return &object.MemberValues[index];
		}
	}

	return nullptr;
}

// manifest 복사본의 revisionId를 비울 때 사용하는 수정 가능한 조회 경로다.
// 원본 트리의 요소를 가리키므로 호출자가 그 트리를 유지해야 한다.
// 주요 호출 · ServerGameplayFile::Admit_ValtanCandidateGeneration, ServerGameplayFile::ParseRuntimeActivationJournal
JSON_VALUE* Find_Member(JSON_VALUE& object, const string_view name)
{
	return const_cast<JSON_VALUE*>(Find_Member(static_cast<const JSON_VALUE&>(object), name));
}

// manifest 버전별 허용 필드와 개수가 모두 일치하는지 검사해 누락·추가 필드를 거부한다.
// 주요 호출 · ServerGameplayFile::Admit_ValtanCandidateGeneration, ServerGameplayFile::ParseRuntimeActivationJournal
bool Has_ExactMembers(const JSON_VALUE& object, const initializer_list<string_view> expected)
{
	if (JSON_KIND::OBJECT != object.eKind || object.MemberNames.size() != expected.size())
	{
		return false;
	}

	// 판단 1. 필드 수가 같아도 필수 이름이 다른 이름으로 대체되었을 수 있다. 예상 이름을 하나씩 실제 객체에서 찾아야 해당 버전의 스키마로 인정한다.
	for (const string_view name : expected)
	{
		if (!(nullptr != Find_Member(object, name)))
		{
			return false;
		}
	}

	return true;
}

// 필수 문자열의 존재·종류·정확한 값을 함께 검사해 schema와 모드를 판정한다.
// 주요 호출 · ServerGameplayFile::Admit_ValtanCandidateGeneration, ServerGameplayFile::ParseRuntimeActivationJournal
bool Is_String(const JSON_VALUE* value, const string_view expected)
{
	return nullptr != value && JSON_KIND::STRING == value->eKind && value->String == expected;
}

// 음수가 아닌 정수인지와 닫힌 구간 [minimum, maximum] 안인지 함께 검사한다.
// 주요 호출 · ServerGameplayFile::Admit_ValtanCandidateGeneration, ServerGameplayFile::ParseRuntimeActivationJournal
bool Is_Integer(const JSON_VALUE* value, const uint64_t minimum, const uint64_t maximum)
{
	return nullptr != value && JSON_KIND::INTEGER == value->eKind && !value->isNegative && minimum <= value->Integer &&
		   value->Integer <= maximum;
}

static bool Is_Value(const char character)
{
	return ('0' <= character && character <= '9') || ('a' <= character && character <= 'f');
}

// manifest 식별자가 소문자 16진수 64자리인지 검사한다. 실제 파일 내용의 해시는 별도로 대조한다.
// 호출 · ServerGameplayFile::Admit_ValtanCandidateGeneration, ServerGameplayFile::ParseRuntimeGenerationRecord
bool Is_LowerSha256(const JSON_VALUE* value)
{
	return nullptr != value && JSON_KIND::STRING == value->eKind &&
		   value->String.size() == LostArk::Shared::GAMEPLAY_DATA_REVISION_HEX_BYTES &&
		   std::all_of(value->String.begin(), value->String.end(), Is_Value);
}

// manifest 복사본과 identity의 구조를 비교한다. 객체의 키 나열 순서는 무시하고
// 배열 순서·정수 부호·문자열 값은 유지하므로 단순 텍스트 비교와 구별된다.
// 호출 · ServerGameplayFile::Admit_ValtanCandidateGeneration
bool Json_Equals(const JSON_VALUE& left, const JSON_VALUE& right)
{
	// 판단 1. 숫자와 문자열처럼 JSON 종류가 다르면 표기가 닮아도 같은 계약 값이 아니다. 같은 종류끼리만 배열·객체·원시값의 내용을 대조한다.
	if (left.eKind != right.eKind)
	{
		return false;
	}

	switch (left.eKind)
	{
	case JSON_KIND::STRING:
		return left.String == right.String;
	case JSON_KIND::INTEGER:
		return left.Integer == right.Integer && left.isNegative == right.isNegative;
	case JSON_KIND::BOOLEAN:
		return left.Boolean == right.Boolean;
	case JSON_KIND::NULL_VALUE:
		return true;
	case JSON_KIND::ARRAY:
		if (left.Elements.size() != right.Elements.size())
		{
			return false;
		}
		for (size_t index = 0u; index < left.Elements.size(); ++index)
		{
			if (!Json_Equals(left.Elements[index], right.Elements[index]))
			{
				return false;
			}
		}
		return true;
	case JSON_KIND::OBJECT:
		if (left.MemberNames.size() != right.MemberNames.size())
		{
			return false;
		}
		for (size_t index = 0u; index < left.MemberNames.size(); ++index)
		{
			const JSON_VALUE* other = Find_Member(right, left.MemberNames[index]);

			if (nullptr == other || !Json_Equals(left.MemberValues[index], *other))
			{
				return false;
			}
		}
		return true;
	}

	return false;
}

// 정규 JSON 문자열의 따옴표와 escape를 output 뒤에 쓴다.
// 파싱으로 검증된 문자열을 받아 원래 UTF-8 바이트는 그대로 유지한다.
// 호출 · ServerGameplayFile::AppendRuntimeGenerationRecord, ServerGameplayFile::Append_CanonicalJson
void Append_CanonicalString(const string& value, string& output)
{
	static constexpr char HEX[] = "0123456789abcdef";
	output.push_back('\"');

	for (const unsigned char character : value)
	{
		switch (character)
		{
		case '\"':
			output += "\\\"";
			break;
		case '\\':
			output += "\\\\";
			break;
		case '\b':
			output += "\\b";
			break;
		case '\f':
			output += "\\f";
			break;
		case '\n':
			output += "\\n";
			break;
		case '\r':
			output += "\\r";
			break;
		case '\t':
			output += "\\t";
			break;
		default:
			// 판단 1. 정규 직렬화에서 짧은 이스케이프 이름이 없는 제어 문자는 고정된 16진수 표기로 쓴다. 같은 문자열의 해시 입력이 매번 같은 바이트가 된다.
			if (character < 0x20u)
			{
				output += "\\u00";
				output.push_back(HEX[character >> 4u]);
				output.push_back(HEX[character & 0x0fu]);
			}
			else
			{
				output.push_back(static_cast<char>(character));
			}
			break;
		}
	}

	output.push_back('\"');
}

static void Order_MemberNames(std::vector<std::size_t>& entries, const ServerGameplayFile::JSON_VALUE& value)
{
	using ENTRY = std::pair<std::string_view, std::size_t>;
	std::vector<ENTRY> ordered;
	ordered.reserve(entries.size());

	for (const auto& item : entries)
	{
		ordered.emplace_back(std::string_view(value.MemberNames[item]), item);
	}

	std::ranges::sort(ordered, std::less{}, &ENTRY::first);

	for (size_t index = 0; index < entries.size(); ++index)
	{
		entries[index] = ordered[index].second;
	}
}

// 객체 키는 이름순, 배열은 원래 순서로 공백 없는 JSON을 덧붙인다.
// identity 원문이 이 정규 표현과 같은지 확인하고 artifact 집합 해시를 계산할 때 사용한다.
// 호출 · ServerGameplayFile::Admit_ValtanCandidateGeneration, ServerGameplayFile::ParseCanonicalRuntimeJson
void Append_CanonicalJson(const JSON_VALUE& value, string& output)
{
	// 판단 1. JSON 종류별로 정해진 표기를 선택해야 입력의 공백이나 키 배치에 의존하지 않는 기준 바이트를 만든다. 그 바이트를 활성 기록 검증에 쓴다.
	switch (value.eKind)
	{
	case JSON_KIND::STRING:
		Append_CanonicalString(value.String, output);
		break;
	case JSON_KIND::INTEGER:
		if (value.isNegative)
		{
			output.push_back('-');
		}
		output += std::to_string(value.Integer);
		break;
	case JSON_KIND::BOOLEAN:
		output += value.Boolean ? "true" : "false";
		break;
	case JSON_KIND::NULL_VALUE:
		output += "null";
		break;
	case JSON_KIND::ARRAY:
		output.push_back('[');
		for (size_t index = 0u; index < value.Elements.size(); ++index)
		{
			if (0u != index)
			{
				output.push_back(',');
			}

			Append_CanonicalJson(value.Elements[index], output);
		}
		output.push_back(']');
		break;
	case JSON_KIND::OBJECT:
	{
		vector<size_t> order(value.MemberNames.size());

		for (size_t index = 0u; index < order.size(); ++index)
		{
			order[index] = index;
		}

		Order_MemberNames(order, value);
		output.push_back('{');

		for (size_t ordinal = 0u; ordinal < order.size(); ++ordinal)
		{
			if (0u != ordinal)
			{
				output.push_back(',');
			}

			const size_t index = order[ordinal];

			Append_CanonicalString(value.MemberNames[index], output);
			output.push_back(':');
			Append_CanonicalJson(value.MemberValues[index], output);
		}

		output.push_back('}');
		break;
	}
	}
}

// 차용한 메모리 바이트를 CNG SHA-256으로 계산한다. CNG 호출 실패도 handle 정리로 모으며
// 완성한 해시만 revision에 넘기므로 false를 반환하는 경로는 기존 revision을 유지한다.
// 주요 호출 · ServerGameplayFile::Admit_ValtanCandidateGeneration, ServerGameplayFile::Build_NonValtanGameplayRevisionBytes
bool Hash_BytesSha256(const span<const uint8_t> bytes, GameplayDataRevision& revision)
{
	BCRYPT_ALG_HANDLE algorithm = nullptr;
	BCRYPT_HASH_HANDLE hash = nullptr;
	DWORD objectBytes = 0u;
	DWORD resultBytes = 0u;
	vector<uint8_t> object;
	GameplayDataRevision staged{};
	bool succeeded = false;

	if (0 <= BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0u) &&
		0 <= BCryptGetProperty(
				 algorithm,
				 BCRYPT_OBJECT_LENGTH,
				 reinterpret_cast<PUCHAR>(&objectBytes),
				 sizeof(objectBytes),
				 &resultBytes,
				 0u))
	{
		object.resize(objectBytes);

		// 판단 1. 해시 객체 생성에 성공한 뒤에만 입력 바이트를 처리한다. Win32가 받을 수 있는 길이로 나눠 전부 누적한 후 SHA-256을 확정한다.
		if (0 <= BCryptCreateHash(algorithm, &hash, object.data(), objectBytes, nullptr, 0u, 0u))
		{
			size_t offset = 0u;
			succeeded = true;

			while (offset < bytes.size())
			{
				const ULONG chunk = static_cast<ULONG>(
					(std::min)(bytes.size() - offset, static_cast<size_t>((numeric_limits<ULONG>::max)())));

				if (0 > BCryptHashData(hash, const_cast<PUCHAR>(bytes.data() + offset), chunk, 0u))
				{
					succeeded = false;
					break;
				}

				offset += chunk;
			}

			if (succeeded &&
				0 > BCryptFinishHash(hash, staged.Bytes.data(), static_cast<ULONG>(staged.Bytes.size()), 0u))
			{
				succeeded = false;
			}
		}
	}

	if (nullptr != hash)
	{
		BCryptDestroyHash(hash);
	}

	if (nullptr != algorithm)
	{
		BCryptCloseAlgorithmProvider(algorithm, 0u);
	}

	if (!succeeded || !staged.Is_Valid())
	{
		return false;
	}

	revision = staged;

	return true;
}

// 선언한 상한 이하인 파일 내용을 bytes에 읽는다. 크기 확인 뒤 resize하므로
// 읽기 실패 시 bytes가 변경될 수 있으며, 호출자는 실패한 후보를 사용하지 않는다.
// 주요 호출 · ServerGameplayFile::Admit_ValtanCandidateGeneration, ServerGameplayFile::Build_NonValtanGameplayRevision
bool Read_BoundedFile(
	const std::filesystem::path& path, const std::uintmax_t maximumBytes, vector<uint8_t>& bytes, string& status)
{
	error_code error;
	const std::uintmax_t size = std::filesystem::file_size(path, error);

	if (error || size > maximumBytes || size > static_cast<std::uintmax_t>((numeric_limits<size_t>::max)()))
	{
		status = "Candidate artifact exceeds its bounded file size";
		return false;
	}

	ifstream stream(path, std::ios::binary);

	if (!stream)
	{
		status = "Candidate artifact could not be opened";
		return false;
	}

	bytes.resize(static_cast<size_t>(size));

	if (!bytes.empty())
	{
		stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
	}

	// 판단 1. 크기 조회 이후 실제 파일이 줄거나 늘었는지도 확인한다. 읽을 길이를 먼저 확보했으므로 불완전한 경우 출력에 채워진 바이트를 승인된 입력으로 사용하지 않는다.
	if (!stream || stream.peek() != ifstream::traits_type::eof())
	{
		status = "Candidate artifact read was incomplete";
		return false;
	}

	return true;
}

// 후보 artifact를 청크로 읽어 실제 파일 SHA-256을 계산한다. 읽기·CNG 실패는
// handle 정리 뒤 false로 모으며 완성한 해시만 revision에 기록한다.
// 주요 호출 · CGameData_Manager::Hash_GameplayFileForAdmission, ServerGameplayFile::Admit_ValtanCandidateGeneration
bool Hash_FileSha256(const std::filesystem::path& path, GameplayDataRevision& revision, string& status)
{
	ifstream stream(path, std::ios::binary);

	// 판단 1. 게시 파일을 읽을 수 없으면 내용 지문도 확인할 수 없다. 읽기 실패를 빈 파일의 정상 SHA-256으로 해석하지 않는다.
	if (!stream)
	{
		status = "Candidate artifact could not be opened for hashing";
		return false;
	}

	BCRYPT_ALG_HANDLE algorithm = nullptr;
	BCRYPT_HASH_HANDLE hash = nullptr;
	DWORD objectBytes = 0u;
	DWORD resultBytes = 0u;
	vector<uint8_t> object;
	GameplayDataRevision staged{};
	bool succeeded = false;

	if (0 <= BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0u) &&
		0 <= BCryptGetProperty(
				 algorithm,
				 BCRYPT_OBJECT_LENGTH,
				 reinterpret_cast<PUCHAR>(&objectBytes),
				 sizeof(objectBytes),
				 &resultBytes,
				 0u))
	{
		object.resize(objectBytes);
		succeeded = 0 <= BCryptCreateHash(algorithm, &hash, object.data(), objectBytes, nullptr, 0u, 0u);
	}

	// Server.exe의 기본 스택 예약은 1 MiB다. 같은 크기의 지역 배열은 함수 진입 시
	// __chkstk에서 실패할 수 있으므로 1 MiB 청크 크기는 유지하면서 저장소는 heap에 둔다.
	vector<uint8_t> buffer(1024u * 1024u);

	while (succeeded && stream)
	{
		stream.read(reinterpret_cast<char*>(buffer.data()), buffer.size());

		const std::streamsize count = stream.gcount();

		if (count > 0 && 0 > BCryptHashData(hash, buffer.data(), static_cast<ULONG>(count), 0u))
		{
			succeeded = false;
		}
	}

	if (!stream.eof())
	{
		succeeded = false;
	}

	if (succeeded && 0 > BCryptFinishHash(hash, staged.Bytes.data(), static_cast<ULONG>(staged.Bytes.size()), 0u))
	{
		succeeded = false;
	}

	if (nullptr != hash)
	{
		BCryptDestroyHash(hash);
	}

	if (nullptr != algorithm)
	{
		BCryptCloseAlgorithmProvider(algorithm, 0u);
	}

	if (!succeeded || !staged.Is_Valid())
	{
		status = "Candidate artifact SHA-256 failed";
		return false;
	}

	revision = staged;

	return true;
}

// candidate 내부 상대 경로 계약을 검사한다. 절대·drive 경로, 역슬래시와
// 빈 경로 요소, . 또는 ..를 거부하며 실제 파일 존재 검사는 다음 단계에서 수행한다.
// 호출 · ServerGameplayFile::Admit_ValtanCandidateGeneration, ServerGameplayFile::Resolve_ExactRegularFile
bool Is_SafeRelativePath(const string& relative)
{
	if (relative.empty() || '/' == relative.front() || relative.find('\\') != string::npos ||
		relative.find(':') != string::npos)
	{
		return false;
	}

	size_t cursor = 0u;

	while (cursor <= relative.size())
	{
		const size_t slash = relative.find('/', cursor);
		const string_view segment(relative.data() + cursor, (string::npos == slash ? relative.size() : slash) - cursor);

		// 판단 1. 슬래시로 나눈 각 요소가 비거나 점·상위 경로이면 정해진 후보 폴더의 파일을 정확히 지칭하지 않는다. 이 단계는 경로 표기만 검사한다.
		if (segment.empty() || "." == segment || ".." == segment)
		{
			return false;
		}

		if (string::npos == slash)
		{
			break;
		}

		cursor = slash + 1u;
	}

	return true;
}

// 허용된 상대 경로를 후보 폴더 아래의 정규 일반 파일로 확정한다. 링크·경로 이탈을
// 거부하고 성공한 경로만 path에 넘겨 manifest 밖 파일을 읽지 않게 한다.
// 호출 · CGameData_Manager::Resolve_CandidateArtifactForAdmission, ServerGameplayFile::Admit_ValtanCandidateGeneration
bool Resolve_ExactRegularFile(
	const std::filesystem::path& candidateDirectory,
	const string& relative,
	std::filesystem::path& path,
	string& status)
{
	if (!Is_SafeRelativePath(relative))
	{
		status = "Candidate artifact relative path is invalid";
		return false;
	}

	error_code error;
	const std::filesystem::path relativePath{relative};

	if (relativePath.is_absolute() || relativePath.has_root_name() || relativePath.has_root_directory())
	{
		status = "Candidate artifact path is drive-qualified or absolute";
		return false;
	}

	const std::filesystem::path expected = (candidateDirectory / relativePath).lexically_normal();
	const std::filesystem::file_status linkStatus = std::filesystem::symlink_status(expected, error);

	if (error || !std::filesystem::is_regular_file(linkStatus) || std::filesystem::is_symlink(linkStatus))
	{
		status = "Candidate artifact is not a regular non-symlink file";
		return false;
	}

	const std::filesystem::path canonical = std::filesystem::canonical(expected, error);
	const std::filesystem::path relativeCanonical = canonical.lexically_relative(candidateDirectory);

	// 판단 1. 실제 정규화된 파일 경로가 기대한 경로와 다르거나 상대 경로가 루트를 벗어나면 읽지 않는다. 파일명만 맞는 다른 위치의 산출물을 후보에 끼우지 않는다.
	if (error || canonical != expected || relativeCanonical.empty() || relativeCanonical.is_absolute() ||
		relativeCanonical.has_root_name() || relativeCanonical.has_root_directory() ||
		relativeCanonical.begin() == relativeCanonical.end() || *relativeCanonical.begin() == L"..")
	{
		status = "Candidate artifact escaped its canonical revision directory";
		return false;
	}

	path = canonical;

	return true;
}

// 환경 변수, EXE 위치, 현재 디렉터리를 시작점으로 각 10단계 이내 부모를 찾는다.
// Data와 Tools/ValtanPipeline이 함께 있는 위치를 후보 저장소 루트로 사용한다.
// 주요 호출 · CGameData_Manager::Reset_ValtanRuntimeToPackaged, ServerGameplayFile::Admit_ValtanCandidateGeneration
std::filesystem::path Resolve_RepositoryRoot()
{
	vector<std::filesystem::path> starts;
	vector<wchar_t> pathBuffer(32768u);
	const DWORD configuredLength =
		GetEnvironmentVariableW(L"LOSTARK_SERVER_DATA_ROOT", pathBuffer.data(), static_cast<DWORD>(pathBuffer.size()));

	if (0u != configuredLength && configuredLength < pathBuffer.size())
	{
		starts.emplace_back(pathBuffer.data());
	}

	const DWORD moduleLength = GetModuleFileNameW(nullptr, pathBuffer.data(), static_cast<DWORD>(pathBuffer.size()));

	if (0u != moduleLength && moduleLength < pathBuffer.size())
	{
		starts.emplace_back(std::filesystem::path(pathBuffer.data()).parent_path());
	}

	error_code error;
	starts.push_back(std::filesystem::current_path(error));

	for (std::filesystem::path start : starts)
	{
		for (size_t depth = 0u; depth < 10u && !start.empty(); ++depth)
		{
			error.clear();

			// 판단 1. 상위 폴더 이름 하나만으로 저장소를 고르지 않는다. Data와 발탄 파이프라인 폴더가 같은 기준 아래 있는 첫 위치를 돌려준다.
			if (std::filesystem::is_directory(start / L"Data", error) &&
				std::filesystem::is_directory(start / L"Tools" / L"ValtanPipeline", error))
			{
				return std::filesystem::canonical(start, error);
			}

			const std::filesystem::path parent = start.parent_path();

			if (parent == start)
			{
				break;
			}

			start = parent;
		}
	}

	return {};
}

// LOSTARK_SERVER_DATA_ROOT를 우선하고 없으면 EXE 상위의 DataFiles를 사용한다.
// Gameplay.bootstrap이 정확한 정규 일반 파일일 때만 경로를 돌려준다.
// 호출 · CGameData_Manager::Reset_ValtanRuntimeToPackaged, CGameData_Manager::Initialize_Gameplay(GameData_Manager_Startup.cpp)
std::filesystem::path Resolve_RuntimeGameplayBootstrap()
{
	namespace fs = std::filesystem;
	vector<wchar_t> pathBuffer(32768u);
	fs::path dataRoot;
	const DWORD configuredLength =
		GetEnvironmentVariableW(L"LOSTARK_SERVER_DATA_ROOT", pathBuffer.data(), static_cast<DWORD>(pathBuffer.size()));

	// 판단 1. 유효한 서버 데이터 루트 설정을 먼저 쓴다. 설정을 얻을 수 없을 때만 실행 파일 위치에서 기본 데이터 경로를 만들고 실제 부트스트랩 파일인지 확인한다.
	if (0u != configuredLength && configuredLength < pathBuffer.size())
	{
		dataRoot = fs::path(pathBuffer.data()).lexically_normal();
	}
	else
	{
		const DWORD moduleLength =
			GetModuleFileNameW(nullptr, pathBuffer.data(), static_cast<DWORD>(pathBuffer.size()));

		if (0u == moduleLength || moduleLength >= pathBuffer.size())
		{
			return {};
		}

		dataRoot = fs::path(pathBuffer.data()).parent_path().parent_path() / L"DataFiles";
	}

	const fs::path expected = (dataRoot / L"Gameplay" / L"Gameplay.bootstrap").lexically_normal();
	error_code error;
	const fs::file_status linkStatus = fs::symlink_status(expected, error);
	const fs::path canonical = fs::canonical(expected, error);

	if (error || !fs::is_regular_file(linkStatus) || fs::is_symlink(linkStatus) || canonical != expected)
	{
		return {};
	}

	return canonical;
}

// bootstrap 한 행을 복사 없이 필드로 나눈다. 반환 view들은 line의 원본 버퍼를
// 차용하므로 이 행의 검사가 끝날 때까지 원본 내용을 유지해야 한다.
// 호출 · ServerGameplayFile::Build_NonValtanGameplayRevisionBytes
vector<string_view> Split_Tabs(const string_view line)
{
	vector<string_view> fields;
	size_t start = 0u;

	while (true)
	{
		const size_t tab = line.find('\t', start);
		fields.push_back(line.substr(start, string_view::npos == tab ? tab : tab - start));

		if (string_view::npos == tab)
		{
			break;
		}

		start = tab + 1u;
	}

	return fields;
}

// 발탄 전용 boss·damage·encounter 행만 식별해 비발탄 해시에서 제외한다.
// 종류와 owner를 함께 검사하므로 다른 encounter의 같은 종류 행은 그대로 비교한다.
// 호출 · ServerGameplayFile::Build_NonValtanGameplayRevisionBytes
bool Is_ValtanOwnedGameplayRow(const vector<string_view>& fields)
{
	if (fields.size() < 2u)
	{
		return false;
	}

	const string_view kind = fields[0];
	const string_view owner = fields[1];

	// 판단 1. 같은 종류의 보스·갑옷·부위 행을 모두 제외하면 다른 인카운터 변경도 탐지하지 못한다. 이 세 종류는 발탄 원형이 소유한 행만 발탄 전용으로 분류한다.
	if (("BOSS" == kind || "BOSSARMOR" == kind || "BOSSPART" == kind) && "BOSS_VALTAN" == owner)
	{
		return true;
	}

	if ("DAMAGE" == kind)
	{
		return owner.starts_with("damage.valtan.");
	}

	const bool encounterOwned = "ENCOUNTERINTRO" == kind || "BOSSCOMBATOBJECT" == kind ||
								"BOSSCOMBATOBJECTHIT" == kind || kind.starts_with("PATTERN") ||
								kind.starts_with("VALTANTIMELINE");

	return encounterOwned && "ENCOUNTER_VALTAN" == owner;
}

// bootstrap 버전·전체 행 수를 검증하고 발탄 전용 행을 뺀 내용을 LF로 정규화해 해시한다.
// 발탄 조정 후보가 다른 게임플레이를 바꾸지 않았는지 비교하는 값이며 시작 시 revision을 비운다.
// 호출 · ServerGameplayFile::Build_NonValtanGameplayRevision, CGameData_Manager::Prepare_NumericBalanceCandidate(GameData_Manager_Balance.cpp)
bool Build_NonValtanGameplayRevisionBytes(const string_view content, GameplayDataRevision& revision, string& status)
{
	revision = {};

	// 판단 1. 게임플레이 행을 분리하기 전에 유효한 UTF-8이고 중간 NUL이 없는지 확인한다. 같은 바이트를 다른 길이의 텍스트로 해석해 리비전이 어긋나지 않게 한다.
	if (!Is_ValidUtf8(content) || string_view::npos != content.find('\0'))
	{
		status = "Gameplay bootstrap is not bounded valid UTF-8 text";
		return false;
	}

	string normalized;
	normalized.reserve(content.size());
	uint64_t declaredRowCount = 0u;
	uint64_t actualRowCount = 0u;
	bool hasHeader = false;
	size_t start = 0u;

	while (start < content.size())
	{
		const size_t newline = content.find('\n', start);
		string_view line = content.substr(start, string_view::npos == newline ? newline : newline - start);

		if (!line.empty() && '\r' == line.back())
		{
			line.remove_suffix(1u);
		}

		if (line.empty())
		{
			status = "Gameplay bootstrap contains an empty row";
			return false;
		}

		const vector<string_view> fields = Split_Tabs(line);

		// 판단 2. 비발탄 도메인 해시는 첫 행의 버전과 헤더 형식을 먼저 확정한다. 헤더도 정규화된 바이트에 포함해 데이터 행만 같은 다른 형식을 같은 revision으로 취급하지 않는다.
		if (!hasHeader)
		{
			uint32_t version = 0u;
			const auto parsedVersion =
				fields.size() < 2u ? std::from_chars(line.data(), line.data(), version)
								   : std::from_chars(fields[1].data(), fields[1].data() + fields[1].size(), version);
			const auto parsedCount =
				fields.size() < 3u
					? std::from_chars(line.data(), line.data(), declaredRowCount)
					: std::from_chars(fields[2].data(), fields[2].data() + fields[2].size(), declaredRowCount);

			if (3u != fields.size() || "LOSTARK_GAMEPLAY_BOOTSTRAP" != fields[0] || std::errc{} != parsedVersion.ec ||
				parsedVersion.ptr != fields[1].data() + fields[1].size() ||
				LostArk::Server::GAMEPLAY_BOOTSTRAP_VERSION != version || std::errc{} != parsedCount.ec ||
				parsedCount.ptr != fields[2].data() + fields[2].size() || !declaredRowCount ||
				declaredRowCount > LostArk::Shared::GAMEPLAY_BOOTSTRAP_MAX_ROWS)
			{
				status = "Gameplay bootstrap header is invalid for domain hashing";
				return false;
			}

			normalized.append("LOSTARK_NON_VALTAN_GAMEPLAY\t");
			normalized.append(fields[1]);
			normalized.push_back('\n');
			hasHeader = true;
		}
		else
		{
			++actualRowCount;

			if (!Is_ValtanOwnedGameplayRow(fields))
			{
				normalized.append(line);
				normalized.push_back('\n');
			}
		}

		if (string_view::npos == newline)
		{
			break;
		}

		start = newline + 1u;
	}

	if (!hasHeader || actualRowCount != declaredRowCount ||
		!Hash_BytesSha256(
			span<const uint8_t>(reinterpret_cast<const uint8_t*>(normalized.data()), normalized.size()),
			revision))
	{
		status = "Gameplay bootstrap row count or non-Valtan hash is invalid";
		return false;
	}

	status.clear();

	return true;
}

// 파일 크기를 제한해 읽은 후 동일한 비발탄 행 해시 경로로 넘긴다.
// 파일 읽기 실패는 바이트 파싱 전에 반환하고 status에 원인을 남긴다.
// 주요 호출 · CGameData_Manager::Build_NonValtanGameplayRevisionForAdmission, CGameData_Manager::Reset_ValtanRuntimeToPackaged
bool Build_NonValtanGameplayRevision(const std::filesystem::path& path, GameplayDataRevision& revision, string& status)
{
	vector<uint8_t> bytes;

	if (!Read_BoundedFile(path, LostArk::Shared::GAMEPLAY_BOOTSTRAP_MAX_BYTES, bytes, status))
	{
		return false;
	}

	return Build_NonValtanGameplayRevisionBytes(
		string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()),
		revision,
		status);
}

// 호출 중 살아 있는 bytes를 파서에 차용해 JSON 트리로 읽는다.
// 반환된 트리는 문자열을 자체 소유하므로 성공 후 원본 bytes와 별개로 사용할 수 있다.
// 호출 · ServerGameplayFile::Admit_ValtanCandidateGeneration, ServerGameplayFile::ParseCanonicalRuntimeJson
bool Parse_JsonBytes(const vector<uint8_t>& bytes, JSON_VALUE& value, string& status)
{
	return CBoundedJsonParser(string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()))
		.Parse(value, status);
}

// presentation lane처럼 순서까지 계약인 문자열 배열을 예상 개수·값과 대조한다.
// 호출 · ServerGameplayFile::Admit_ValtanCandidateGeneration
bool Validate_ExactStringArray(const JSON_VALUE* value, const initializer_list<string_view> expected)
{
	if (nullptr == value || JSON_KIND::ARRAY != value->eKind || value->Elements.size() != expected.size())
	{
		return false;
	}

	size_t index = 0u;

	// 판단 1. 예상 원소와 같은 인덱스를 차례로 비교한다. 필수 표시 채널은 개수와 원소 집합이 같아도 순서가 바뀌면 해당 규격을 만족하지 않는다.
	for (const string_view item : expected)
	{
		if (!Is_String(&value->Elements[index++], item))
		{
			return false;
		}
	}

	return true;
}

// 수신 요청 또는 시작 복구가 지정한 발탄 후보를 디스크에서 검증해 불변 catalog로 준비한다.
// manifest·artifact 해시·presentation·비발탄 동일성을 모두 확인하며 런타임 활성 상태는 바꾸지 않는다.
// candidate와 두 revision 출력을 먼저 비우고, catalog는 끝까지 검증한 뒤에만 넘긴다.
// 호출 · CGameData_Manager::Load_RuntimeActiveGameplayGeneration, CGameData_Manager::Prepare_RequestedRevision(GameData_Manager_Admission.cpp)
bool Admit_ValtanCandidateGeneration(
	const LostArk::Shared::C2S_DATA_REVISION_PREPARE_REQUEST& request,
	const GameplayDataRevision& activeNonValtanGameplayRevision,
	shared_ptr<const LostArk::Server::CGameplayCatalog>& candidate,
	GameplayDataRevision& candidateBootstrapContentRevision,
	GameplayDataRevision& candidateNonValtanGameplayRevision,
	string& status)
{
	namespace fs = std::filesystem;
	candidate.reset();
	candidateBootstrapContentRevision = {};
	candidateNonValtanGameplayRevision = {};

	if (request.iRequiredPresentationLaneMask != GAMEPLAY_PRESENTATION_KNOWN_LANE_MASK ||
		!activeNonValtanGameplayRevision.Is_Valid())
	{
		status = "Candidate request or active non-Valtan identity is invalid";
		return false;
	}

	// 요청의 논리 revision을 고정 후보 폴더 이름으로 해석한다.
	// 사용자가 전달한 임의 경로를 admission의 시작점으로 사용하지 않는다.
	const string revisionHex = Format_GameplayDataRevision(request.CandidateRevision);
	const fs::path repositoryRoot = Resolve_RepositoryRoot();

	if (repositoryRoot.empty() || revisionHex.empty())
	{
		status = "Repository or candidate revision identity is unavailable";
		return false;
	}

	const fs::path expectedDirectory =
		(repositoryRoot / L"Intermediate" / L"ValtanTuningCandidates" / L"revisions" / fs::path(revisionHex))
			.lexically_normal();
	error_code error;
	const fs::file_status directoryStatus = fs::symlink_status(expectedDirectory, error);
	const fs::path candidateDirectory = fs::canonical(expectedDirectory, error);

	if (error || !fs::is_directory(directoryStatus) || fs::is_symlink(directoryStatus) ||
		candidateDirectory != expectedDirectory)
	{
		status = "Fixed candidate revision directory is unavailable or non-canonical";
		return false;
	}

	// manifest와 identity를 제한된 크기로 읽고 identity 원문 해시를 요청 revision과 대조한다.
	fs::path manifestPath;
	fs::path identityPath;
	vector<uint8_t> manifestBytes;
	vector<uint8_t> identityBytes;

	if (!Resolve_ExactRegularFile(candidateDirectory, "revision-manifest.json", manifestPath, status) ||
		!Resolve_ExactRegularFile(candidateDirectory, "revision-identity.json", identityPath, status) ||
		!Read_BoundedFile(manifestPath, 8u * 1024u * 1024u, manifestBytes, status) ||
		!Read_BoundedFile(identityPath, 8u * 1024u * 1024u, identityBytes, status))
	{
		return false;
	}

	GameplayDataRevision identityRevision{};

	if (!Hash_BytesSha256(identityBytes, identityRevision) || identityRevision != request.CandidateRevision)
	{
		status = "Raw revision identity SHA-256 does not match the request";
		return false;
	}

	// 파싱 구조와 정규 바이트를 모두 확인한다. manifest의 revisionId만 비운 복사본이
	// identity와 구조적으로 같아야 자기 참조 hash 필드와 내용 사이의 계약이 맞는다.
	JSON_VALUE manifest;
	JSON_VALUE identity;

	if (!Parse_JsonBytes(manifestBytes, manifest, status) || !Parse_JsonBytes(identityBytes, identity, status))
	{
		return false;
	}

	string canonicalIdentity;
	canonicalIdentity.reserve(identityBytes.size());
	Append_CanonicalJson(identity, canonicalIdentity);

	if (canonicalIdentity.size() != identityBytes.size() ||
		!std::equal(canonicalIdentity.begin(), canonicalIdentity.end(), identityBytes.begin()))
	{
		status = "Revision identity bytes are not canonical JSON";
		return false;
	}

	if (!Has_ExactMembers(
			manifest,
			{"schema",
			 "formatVersion",
			 "revisionId",
			 "revisionIdentity",
			 "sourceManifestId",
			 "authoringBaseRevision",
			 "artifactSetId",
			 "draftPatchOperationCount",
			 "allowedDomains",
			 "requiredPresentationLanes",
			 "clientPresentationCompatibility",
			 "serverGameplayBootstrap",
			 "applyClass",
			 "runtimeActivation",
			 "serverSubmanifestSha256",
			 "clientSubmanifestSha256",
			 "authoringSubmanifestSha256",
			 "artifacts"}))
	{
		status = "Candidate revision manifest fields are not exact";
		return false;
	}

	JSON_VALUE manifestIdentity = manifest;
	JSON_VALUE* blankRevision = Find_Member(manifestIdentity, "revisionId");

	if (nullptr == blankRevision || JSON_KIND::STRING != blankRevision->eKind)
	{
		status = "Candidate revisionId is not a string";
		return false;
	}

	blankRevision->String.clear();

	if (!Json_Equals(manifestIdentity, identity))
	{
		status = "Manifest and canonical parent identity differ";
		return false;
	}

	if (!Is_String(Find_Member(manifest, "schema"), "lostark.valtan-tuning-revision-manifest") ||
		!Is_Integer(Find_Member(manifest, "formatVersion"), 1u, 1u) ||
		!Is_String(Find_Member(manifest, "revisionId"), revisionHex) ||
		!Is_String(Find_Member(manifest, "applyClass"), "HOT_RELOAD") ||
		!Is_String(Find_Member(manifest, "runtimeActivation"), "SERVER_2PC_TICK_BOUNDARY") ||
		!Validate_ExactStringArray(Find_Member(manifest, "allowedDomains"), {"VALTAN_BOSS"}) ||
		!Validate_ExactStringArray(
			Find_Member(manifest, "requiredPresentationLanes"),
			{"ANIMATION", "EFFECT", "COMBAT_VISUAL", "CAMERA", "WORLD_EVENT_SET"}) ||
		!Is_Integer(Find_Member(manifest, "draftPatchOperationCount"), 0u, 100000u))
	{
		status = "Candidate HOT_RELOAD activation contract is invalid";
		return false;
	}

	for (const string_view field :
		 {"revisionId",
		  "sourceManifestId",
		  "authoringBaseRevision",
		  "artifactSetId",
		  "serverSubmanifestSha256",
		  "clientSubmanifestSha256",
		  "authoringSubmanifestSha256"})
	{
		if (!Is_LowerSha256(Find_Member(manifest, field)))
		{
			status = "Candidate manifest contains a malformed SHA-256 field";
			return false;
		}
	}

	const JSON_VALUE* revisionIdentity = Find_Member(manifest, "revisionIdentity");

	if (nullptr == revisionIdentity ||
		!Has_ExactMembers(
			*revisionIdentity,
			{"kind", "algorithm", "identityPayloadPath", "serverBootstrapContentRevision"}) ||
		!Is_String(Find_Member(*revisionIdentity, "kind"), "PARENT_MANIFEST") ||
		!Is_String(Find_Member(*revisionIdentity, "algorithm"), "SHA256_CANONICAL_JSON_WITH_EMPTY_REVISION_ID") ||
		!Is_String(Find_Member(*revisionIdentity, "identityPayloadPath"), "revision-identity.json") ||
		!Is_LowerSha256(Find_Member(*revisionIdentity, "serverBootstrapContentRevision")))
	{
		status = "Candidate parent revision identity contract is invalid";
		return false;
	}

	// 클라이언트 presentation은 허용한 다섯 lane의 byte-identical alias만 받아들인다.
	// 서버 gameplay 변경과 별개로 표현 세대 식별자와 lane 전체 포함 여부를 검증한다.
	const JSON_VALUE* compatibility = Find_Member(manifest, "clientPresentationCompatibility");

	if (nullptr == compatibility ||
		!Has_ExactMembers(*compatibility, {"mode", "presentationGenerationId", "requiredLanes", "artifacts"}) ||
		!Is_String(Find_Member(*compatibility, "mode"), "BYTE_IDENTICAL_TO_ACTIVE") ||
		!Is_LowerSha256(Find_Member(*compatibility, "presentationGenerationId")) ||
		!Validate_ExactStringArray(
			Find_Member(*compatibility, "requiredLanes"),
			{"ANIMATION", "EFFECT", "COMBAT_VISUAL", "CAMERA", "WORLD_EVENT_SET"}))
	{
		status = "Candidate presentation alias contract is invalid";
		return false;
	}

	const JSON_VALUE* aliasArtifacts = Find_Member(*compatibility, "artifacts");
	const string presentationGenerationId = Find_Member(*compatibility, "presentationGenerationId")->String;
	set<string> coveredLanes;

	if (nullptr == aliasArtifacts || JSON_KIND::ARRAY != aliasArtifacts->eKind)
	{
		status = "Candidate presentation alias artifact list is invalid";
		return false;
	}

	for (const JSON_VALUE& row : aliasArtifacts->Elements)
	{
		if (!Has_ExactMembers(row, {"lane", "path", "sha256", "bytes", "repositorySourceSha256"}))
		{
			status = "Candidate presentation alias row fields are invalid";
			return false;
		}

		const JSON_VALUE* lane = Find_Member(row, "lane");
		const JSON_VALUE* path = Find_Member(row, "path");
		const JSON_VALUE* hash = Find_Member(row, "sha256");
		const JSON_VALUE* sourceHash = Find_Member(row, "repositorySourceSha256");

		if (nullptr == lane || JSON_KIND::STRING != lane->eKind || nullptr == path ||
			JSON_KIND::STRING != path->eKind || !Is_SafeRelativePath(path->String) || !Is_LowerSha256(hash) ||
			!Is_LowerSha256(sourceHash) || hash->String != sourceHash->String ||
			!Is_Integer(Find_Member(row, "bytes"), 0u, (numeric_limits<uint64_t>::max)()))
		{
			status = "Candidate presentation alias identity is invalid";
			return false;
		}

		if (lane->String != "ANIMATION" && lane->String != "EFFECT" && lane->String != "COMBAT_VISUAL" &&
			lane->String != "CAMERA" && lane->String != "WORLD_EVENT_SET")
		{
			status = "Candidate presentation alias lane is unknown";
			return false;
		}

		coveredLanes.insert(lane->String);
	}

	if (coveredLanes != set<string>{"ANIMATION", "EFFECT", "COMBAT_VISUAL", "CAMERA", "WORLD_EVENT_SET"})
	{
		status = "Candidate presentation alias lane coverage is incomplete";
		return false;
	}

	// 서버 bootstrap의 버전·행 수·원문 해시가 parent identity와 같은 값을 가리키는지 확인한다.
	const JSON_VALUE* bootstrap = Find_Member(manifest, "serverGameplayBootstrap");

	// 판단 1. 서버 부트스트랩 항목이 있고 요구한 키 집합이 정확해야 경로·형식 버전을 읽는다. 경로는 게시된 Gameplay.bootstrap, 버전은 현재 서버 규격이어야 한다.
	//   기준·후보 해시가 각각 소문자 SHA-256이고 후보 해시가 위에서 검증한 리비전 신원과 같아야 한다. 실패하면 후보 활성화를 허용하지 않고 진단을 돌려준다.
	if (nullptr == bootstrap ||
		!Has_ExactMembers(
			*bootstrap,
			{"path",
			 "formatVersion",
			 "baselineRowCount",
			 "candidateRowCount",
			 "removedValtanRows",
			 "addedValtanRows",
			 "baselineSha256",
			 "candidateSha256"}) ||
		!Is_String(Find_Member(*bootstrap, "path"), "Runtime/Gameplay/Gameplay.bootstrap") ||
		!Is_Integer(
			Find_Member(*bootstrap, "formatVersion"),
			LostArk::Server::GAMEPLAY_BOOTSTRAP_VERSION,
			LostArk::Server::GAMEPLAY_BOOTSTRAP_VERSION) ||
		!Is_LowerSha256(Find_Member(*bootstrap, "baselineSha256")) ||
		!Is_LowerSha256(Find_Member(*bootstrap, "candidateSha256")) ||
		Find_Member(*bootstrap, "candidateSha256")->String !=
			Find_Member(*revisionIdentity, "serverBootstrapContentRevision")->String)
	{
		status = "Candidate Server gameplay bootstrap contract is invalid";
		return false;
	}

	for (const string_view field : {"baselineRowCount", "candidateRowCount", "removedValtanRows", "addedValtanRows"})
	{
		if (!Is_Integer(Find_Member(*bootstrap, field), 0u, 4096u))
		{
			status = "Candidate Server gameplay row count is invalid";
			return false;
		}
	}

	GameplayDataRevision manifestBaselineRevision{};

	if (!Try_Parse_GameplayDataRevision(Find_Member(*bootstrap, "baselineSha256")->String, manifestBaselineRevision))
	{
		status = "Candidate bootstrap baseline identity is malformed";
		return false;
	}

	// artifact 목록의 중복 경로를 거부하고 각각의 실제 크기·해시를 읽어 확인한다.
	// 목록 전체의 정규 JSON 해시와 세 종류 submanifest 해시도 이어서 대조한다.
	const JSON_VALUE* artifacts = Find_Member(manifest, "artifacts");

	if (nullptr == artifacts || JSON_KIND::ARRAY != artifacts->eKind || artifacts->Elements.empty())
	{
		status = "Candidate artifact manifest is empty";
		return false;
	}

	set<string> artifactPaths;
	const string presentationGenerationManifestRelative =
		"Runtime/Gameplay/ValtanPresentationGenerations/" + presentationGenerationId + ".json";
	bool hasPresentationGenerationManifest = false;

	for (const JSON_VALUE& row : artifacts->Elements)
	{
		if (!Has_ExactMembers(row, {"path", "sha256", "bytes"}))
		{
			status = "Candidate artifact row fields are invalid";
			return false;
		}

		const JSON_VALUE* relative = Find_Member(row, "path");
		const JSON_VALUE* hash = Find_Member(row, "sha256");
		const JSON_VALUE* bytes = Find_Member(row, "bytes");

		if (nullptr == relative || JSON_KIND::STRING != relative->eKind || !Is_SafeRelativePath(relative->String) ||
			relative->String == "revision-manifest.json" || relative->String == "revision-identity.json" ||
			!artifactPaths.insert(relative->String).second || !Is_LowerSha256(hash) ||
			!Is_Integer(bytes, 0u, (numeric_limits<uint64_t>::max)()))
		{
			status = "Candidate artifact identity is invalid";
			return false;
		}

		if (relative->String == presentationGenerationManifestRelative)
		{
			if (hash->String != presentationGenerationId)
			{
				status = "Candidate presentation generation manifest identity is invalid";
				return false;
			}

			hasPresentationGenerationManifest = true;
		}

		fs::path artifactPath;
		GameplayDataRevision artifactRevision{};
		error.clear();

		if (!Resolve_ExactRegularFile(candidateDirectory, relative->String, artifactPath, status) ||
			fs::file_size(artifactPath, error) != bytes->Integer || error ||
			!Hash_FileSha256(artifactPath, artifactRevision, status) ||
			Format_GameplayDataRevision(artifactRevision) != hash->String)
		{
			if (status.empty())
			{
				status = "Candidate artifact hash or byte count is invalid";
			}

			return false;
		}
	}

	if (!hasPresentationGenerationManifest)
	{
		status = "Candidate artifact set omits its presentation generation manifest";
		return false;
	}

	string canonicalArtifacts;

	Append_CanonicalJson(*artifacts, canonicalArtifacts);
	GameplayDataRevision artifactSetRevision{};

	if (!Hash_BytesSha256(
			span<const uint8_t>(reinterpret_cast<const uint8_t*>(canonicalArtifacts.data()), canonicalArtifacts.size()),
			artifactSetRevision) ||
		Format_GameplayDataRevision(artifactSetRevision) != Find_Member(manifest, "artifactSetId")->String)
	{
		status = "Candidate artifactSetId is invalid";
		return false;
	}

	for (const auto& pair :
		 {std::pair<string_view, string_view>{"serverSubmanifestSha256", "_manifest/server.json"},
		  std::pair<string_view, string_view>{"clientSubmanifestSha256", "_manifest/client.json"},
		  std::pair<string_view, string_view>{"authoringSubmanifestSha256", "_manifest/authoring.json"}})
	{
		fs::path submanifestPath;
		GameplayDataRevision submanifestRevision{};

		if (!Resolve_ExactRegularFile(candidateDirectory, string(pair.second), submanifestPath, status) ||
			!Hash_FileSha256(submanifestPath, submanifestRevision, status) ||
			Format_GameplayDataRevision(submanifestRevision) != Find_Member(manifest, pair.first)->String)
		{
			status = "Candidate submanifest SHA-256 is invalid";
			return false;
		}
	}

	const string bootstrapRelative = Find_Member(*bootstrap, "path")->String;
	fs::path bootstrapPath;
	GameplayDataRevision bootstrapRevision{};
	error.clear();

	if (!Resolve_ExactRegularFile(candidateDirectory, bootstrapRelative, bootstrapPath, status) ||
		fs::file_size(bootstrapPath, error) > LostArk::Shared::GAMEPLAY_BOOTSTRAP_MAX_BYTES || error ||
		!Hash_FileSha256(bootstrapPath, bootstrapRevision, status) ||
		Format_GameplayDataRevision(bootstrapRevision) != Find_Member(*bootstrap, "candidateSha256")->String)
	{
		status = "Candidate gameplay bootstrap raw SHA-256 is invalid";
		return false;
	}

	// 판단 2. 발탄 밖의 행이 활성 세대와 같은지 확인한 후에만 독립 catalog를 로드한다.
	// catalog가 해석한 presentation 세대까지 일치해야 최종 후보를 반환한다.
	if (!Build_NonValtanGameplayRevision(bootstrapPath, candidateNonValtanGameplayRevision, status) ||
		candidateNonValtanGameplayRevision != activeNonValtanGameplayRevision)
	{
		if (status.empty())
		{
			status = "Candidate changes gameplay outside allowedDomains VALTAN_BOSS";
		}

		return false;
	}

	auto staged = std::make_shared<LostArk::Server::CGameplayCatalog>();

	if (nullptr == staged || !staged->Load_FromBootstrap(bootstrapPath, bootstrapRevision, request.CandidateRevision))
	{
		status = nullptr == staged ? "Candidate gameplay catalog allocation failed" : staged->Get_Status();
		return false;
	}

	GameplayDataRevision presentationGenerationRevision{};

	if (!Try_Parse_GameplayDataRevision(presentationGenerationId, presentationGenerationRevision) ||
		staged->Get_ValtanPresentationGenerationId() != presentationGenerationRevision)
	{
		status = "Candidate gameplay bootstrap and presentation generation disagree";
		return false;
	}

	candidate = std::move(staged);
	candidateBootstrapContentRevision = bootstrapRevision;
	status.clear();

	return true;
}

// 디스크 포인터 교체 도중 중단됐을 때 정확히 어느 이전/다음 세대인지 판정할 기록이다.
// 메모리 포인터나 catalog를 저장하지 않고 재검증 가능한 식별자만 값으로 소유한다.
// 주요 사용처 · CGameData_Manager::Persist_RuntimeGameplayActivation, CGameData_Manager::Recover_RuntimeActiveGameplayPointer
struct RUNTIME_GAMEPLAY_ACTIVATION_JOURNAL final
{
	uint32_t iTransactionSequence = 0u;
	LostArk::Server::RUNTIME_ACTIVE_GAMEPLAY_GENERATION Base;
	LostArk::Server::RUNTIME_ACTIVE_GAMEPLAY_GENERATION Candidate;
};

// 활성 세대 포인터와 미완료 교체 저널의 고정 파일명이다. 둘은 같은 검증된 루트에 둔다.
constexpr wstring_view RUNTIME_ACTIVATION_JOURNAL_NAME = L"active-generation.journal.json";

// 논리 revision뿐 아니라 출처·bootstrap 원문·비발탄 내용까지 같아야 같은 영속 세대로 본다.
// 주요 호출 · CGameData_Manager::Persist_RuntimeGameplayActivation, CGameData_Manager::Recover_RuntimeActiveGameplayPointer
bool RuntimeGenerationEquals(
	const LostArk::Server::RUNTIME_ACTIVE_GAMEPLAY_GENERATION& left,
	const LostArk::Server::RUNTIME_ACTIVE_GAMEPLAY_GENERATION& right)
{
	return left.eSource == right.eSource && left.Revision == right.Revision &&
		   left.BootstrapContentRevision == right.BootstrapContentRevision &&
		   left.NonValtanGameplayRevision == right.NonValtanGameplayRevision;
}

// 영속 JSON의 sourceKind를 계약 문자열로 표현한다. 허용 enum 검증은 레코드의 Is_Valid가 맡는다.
// 현재 Is_Valid는 세 revision만 검사하며 eSource를 검사하지 않는다. 이 함수는 CANDIDATE 외의 값을 PACKAGED_BASELINE으로 표현한다.
// 디스크에서 읽은 출처 문자열의 허용 여부는 ParseRuntimeGenerationRecord가 확인한다.
// 호출 · ServerGameplayFile::AppendRuntimeGenerationRecord
string RuntimeSourceName(const LostArk::Server::RUNTIME_GAMEPLAY_GENERATION_SOURCE source)
{
	using SOURCE = LostArk::Server::RUNTIME_GAMEPLAY_GENERATION_SOURCE;
	return SOURCE::CANDIDATE == source ? "CANDIDATE" : "PACKAGED_BASELINE";
}

// 재시작 복구에 필요한 네 식별자를 정해진 키 순서로 output에 추가한다.
// 식별자의 유효성은 쓰기 전 호출자가 확인한다.
// 호출 · ServerGameplayFile::BuildRuntimeActivationJournalBytes, ServerGameplayFile::BuildRuntimeActivePointerBytes
void AppendRuntimeGenerationRecord(const LostArk::Server::RUNTIME_ACTIVE_GAMEPLAY_GENERATION& record, string& output)
{
	output += "{\"nonValtanGameplayRevision\":";
	Append_CanonicalString(Format_GameplayDataRevision(record.NonValtanGameplayRevision), output);
	output += ",\"revisionId\":";
	Append_CanonicalString(Format_GameplayDataRevision(record.Revision), output);
	output += ",\"serverBootstrapContentRevision\":";
	Append_CanonicalString(Format_GameplayDataRevision(record.BootstrapContentRevision), output);
	output += ",\"sourceKind\":";
	Append_CanonicalString(RuntimeSourceName(record.eSource), output);
	output.push_back('}');
}

// 활성 포인터의 schema·version과 세대 레코드를 정규 JSON 바이트로 만든다.
// 주요 호출 · CGameData_Manager::Persist_RuntimeGameplayActivation, CGameData_Manager::Reset_RuntimeGameplayActivationToPackaged
string BuildRuntimeActivePointerBytes(const LostArk::Server::RUNTIME_ACTIVE_GAMEPLAY_GENERATION& record)
{
	string output = "{\"formatVersion\":1,\"generation\":";

	AppendRuntimeGenerationRecord(record, output);
	output += ",\"schema\":\"lostark.server-runtime-active-gameplay-generation\"}";

	return output;
}

// 저널에 이전·후보 세대와 transaction sequence를 기록해 디스크 중단 상태를 구별한다.
// 호출 · CGameData_Manager::Persist_RuntimeGameplayActivation
string BuildRuntimeActivationJournalBytes(const RUNTIME_GAMEPLAY_ACTIVATION_JOURNAL& journal)
{
	string output = "{\"base\":";

	AppendRuntimeGenerationRecord(journal.Base, output);
	output += ",\"candidate\":";
	AppendRuntimeGenerationRecord(journal.Candidate, output);
	output +=
		",\"formatVersion\":1,\"schema\":\"lostark.server-runtime-gameplay-activation-journal\",\"transactionSequence\":";
	output += std::to_string(journal.iTransactionSequence);
	output.push_back('}');

	return output;
}

// 정확한 필드·출처·SHA 표현을 검사해 복구 레코드를 채운다.
// 단계별로 record를 쓰므로 실패 시 부분 값이 남을 수 있으며 호출자는 지역 후보를 사용한다.
// 호출 · ServerGameplayFile::ParseRuntimeActivationJournal, ServerGameplayFile::ParseRuntimeActivePointer
bool ParseRuntimeGenerationRecord(const JSON_VALUE* value, LostArk::Server::RUNTIME_ACTIVE_GAMEPLAY_GENERATION& record)
{
	using SOURCE = LostArk::Server::RUNTIME_GAMEPLAY_GENERATION_SOURCE;

	if (nullptr == value ||
		!Has_ExactMembers(
			*value,
			{"nonValtanGameplayRevision", "revisionId", "serverBootstrapContentRevision", "sourceKind"}) ||
		!Is_LowerSha256(Find_Member(*value, "nonValtanGameplayRevision")) ||
		!Is_LowerSha256(Find_Member(*value, "revisionId")) ||
		!Is_LowerSha256(Find_Member(*value, "serverBootstrapContentRevision")))
	{
		return false;
	}

	const JSON_VALUE* source = Find_Member(*value, "sourceKind");

	// 판단 1. 복구 시 패키지 세대인지 별도 후보인지에 따라 실제 로드 경로가 달라진다. 선언된 두 출처만 받아들이고 필드 읽기 중 실패한 지역 레코드는 사용하지 않는다.
	if (Is_String(source, "PACKAGED_BASELINE"))
	{
		record.eSource = SOURCE::PACKAGED_BASELINE;
	}
	else if (Is_String(source, "CANDIDATE"))
	{
		record.eSource = SOURCE::CANDIDATE;
	}
	else
	{
		return false;
	}

	return Try_Parse_GameplayDataRevision(Find_Member(*value, "revisionId")->String, record.Revision) &&
		   Try_Parse_GameplayDataRevision(
			   Find_Member(*value, "serverBootstrapContentRevision")->String,
			   record.BootstrapContentRevision) &&
		   Try_Parse_GameplayDataRevision(
			   Find_Member(*value, "nonValtanGameplayRevision")->String,
			   record.NonValtanGameplayRevision) &&
		   record.Is_Valid();
}

// 영속 JSON을 읽은 뒤 다시 직렬화해 원문과 비교한다. 공백·키 순서까지 일치해야
// 디스크 레코드의 단일 표현으로 인정하며 실패 시 파싱된 value는 사용하지 않는다.
// 호출 · ServerGameplayFile::ParseRuntimeActivationJournal, ServerGameplayFile::ParseRuntimeActivePointer
bool ParseCanonicalRuntimeJson(const vector<uint8_t>& bytes, JSON_VALUE& value, string& status)
{
	if (!Parse_JsonBytes(bytes, value, status))
	{
		return false;
	}

	string canonical;
	canonical.reserve(bytes.size());
	Append_CanonicalJson(value, canonical);

	if (canonical.size() != bytes.size() || !std::equal(canonical.begin(), canonical.end(), bytes.begin()))
	{
		status = "Runtime gameplay activation JSON is not canonical";
		return false;
	}

	return true;
}

// 활성 포인터의 schema/version과 세대를 검사한다. 성공 시 status를 비우고,
// 실패 시 호출자가 전달한 record의 부분 변경을 확정하지 않도록 false를 돌려준다.
// 주요 호출 · CGameData_Manager::Persist_RuntimeGameplayActivation, CGameData_Manager::Recover_RuntimeActiveGameplayPointer
bool ParseRuntimeActivePointer(
	const vector<uint8_t>& bytes, LostArk::Server::RUNTIME_ACTIVE_GAMEPLAY_GENERATION& record, string& status)
{
	JSON_VALUE root;

	if (!ParseCanonicalRuntimeJson(bytes, root, status) ||
		!Has_ExactMembers(root, {"formatVersion", "generation", "schema"}) ||
		!Is_Integer(Find_Member(root, "formatVersion"), 1u, 1u) ||
		!Is_String(Find_Member(root, "schema"), "lostark.server-runtime-active-gameplay-generation") ||
		!ParseRuntimeGenerationRecord(Find_Member(root, "generation"), record))
	{
		if (status.empty())
		{
			status = "Runtime active gameplay pointer is invalid";
		}

		return false;
	}

	status.clear();

	return true;
}

// 이전·후보 세대가 서로 다르고 후보 출처와 양의 transaction sequence가 맞는지 검사한다.
// 복구 시 이 레코드의 정확한 이전 또는 다음 세대만 선택할 수 있다.
// 호출 · CGameData_Manager::Recover_RuntimeActiveGameplayPointer
bool ParseRuntimeActivationJournal(
	const vector<uint8_t>& bytes, RUNTIME_GAMEPLAY_ACTIVATION_JOURNAL& journal, string& status)
{
	JSON_VALUE root;

	if (!ParseCanonicalRuntimeJson(bytes, root, status) ||
		!Has_ExactMembers(root, {"base", "candidate", "formatVersion", "schema", "transactionSequence"}) ||
		!Is_Integer(Find_Member(root, "formatVersion"), 1u, 1u) ||
		!Is_Integer(Find_Member(root, "transactionSequence"), 1u, (numeric_limits<uint32_t>::max)()) ||
		!Is_String(Find_Member(root, "schema"), "lostark.server-runtime-gameplay-activation-journal") ||
		!ParseRuntimeGenerationRecord(Find_Member(root, "base"), journal.Base) ||
		!ParseRuntimeGenerationRecord(Find_Member(root, "candidate"), journal.Candidate) ||
		LostArk::Server::RUNTIME_GAMEPLAY_GENERATION_SOURCE::CANDIDATE != journal.Candidate.eSource ||
		RuntimeGenerationEquals(journal.Base, journal.Candidate))
	{
		if (status.empty())
		{
			status = "Runtime gameplay activation journal is invalid";
		}

		return false;
	}

	journal.iTransactionSequence = static_cast<uint32_t>(Find_Member(root, "transactionSequence")->Integer);
	status.clear();

	return true;
}

// 영속화 루트의 절대·정규 경로와 재분석 지점 여부를 검사한다. create가 참이면
// 폴더를 만들 수 있으나 성공한 root 출력만 확정한다.
// 주요 호출 · CGameData_Manager::Complete_RuntimeGameplayActivation, CGameData_Manager::Persist_RuntimeGameplayActivation
bool PrepareRuntimeGameplayRoot(
	const std::filesystem::path& requested, const bool create, std::filesystem::path& root, string& status)
{
	namespace fs = std::filesystem;

	if (requested.empty() || !requested.is_absolute())
	{
		status = "Runtime gameplay activation root is not absolute";
		return false;
	}

	error_code error;
	const fs::path expected = requested.lexically_normal();

	// 판단 1. 생성 요청이 있을 때만 폴더 생성을 시도한다. 이미 존재하는 폴더도 이후 정규 경로·재분석 지점 검사를 통과해야 활성 상태 저장 위치가 된다.
	if (create && !fs::create_directories(expected, error) && error)
	{
		status = "Runtime gameplay activation root cannot be created";
		return false;
	}

	if (!fs::exists(expected, error) || error)
	{
		status =
			create ? "Runtime gameplay activation root is unavailable" : "Runtime gameplay activation root is absent";
		return false;
	}

	const fs::file_status linkStatus = fs::symlink_status(expected, error);
	const fs::path canonical = fs::canonical(expected, error);
	const DWORD attributes = ::GetFileAttributesW(expected.c_str());

	if (error || !fs::is_directory(linkStatus) || fs::is_symlink(linkStatus) || INVALID_FILE_ATTRIBUTES == attributes ||
		0u != (attributes & FILE_ATTRIBUTE_REPARSE_POINT) || canonical != expected)
	{
		status = "Runtime gameplay activation root is non-canonical or reparsed";
		return false;
	}

	root = canonical;
	status.clear();

	return true;
}

// 루트 바로 아래 파일인지와 일반 파일·재분석 지점 조건을 확인한다.
// 파일 부재는 오류와 구분해 exists=false로 반환하며 path는 검사 과정에서 먼저 설정된다.
// 주요 호출 · ServerGameplayFile::AtomicWriteRuntimeGameplayFile, ServerGameplayFile::DeleteRuntimeGameplayJournal
bool InspectRuntimeGameplayFile(
	const std::filesystem::path& root,
	const wstring_view name,
	std::filesystem::path& path,
	bool& exists,
	string& status)
{
	namespace fs = std::filesystem;
	path = (root / fs::path(name)).lexically_normal();

	if (path.parent_path() != root)
	{
		status = "Runtime gameplay activation file escaped its root";
		return false;
	}

	error_code error;
	const fs::file_status linkStatus = fs::symlink_status(path, error);

	// 판단 1. 이전 실행이 남긴 파일이 없는 경우는 정상적인 부재다. 존재 여부를 false로 돌려주고 파일 상태 자체를 읽을 수 없는 오류와 구별한다.
	if (error == std::errc::no_such_file_or_directory)
	{
		exists = false;
		status.clear();
		return true;
	}

	if (error)
	{
		status = "Runtime gameplay activation file status failed";
		return false;
	}

	exists = fs::exists(linkStatus);

	if (!exists)
	{
		status.clear();
		return true;
	}

	const DWORD attributes = ::GetFileAttributesW(path.c_str());

	if (!fs::is_regular_file(linkStatus) || fs::is_symlink(linkStatus) || INVALID_FILE_ATTRIBUTES == attributes ||
		0u != (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
	{
		status = "Runtime gameplay activation file is not an exact regular file";
		return false;
	}

	status.clear();

	return true;
}

// 포인터·저널의 부재를 정상 상태로 구분하고, 존재하면 64 KiB 이내로 읽는다.
// 존재 검사가 성공하면 bytes를 먼저 비우므로 실패 시 이전 내용 보존을 보장하지 않는다.
// 주요 호출 · CGameData_Manager::Persist_RuntimeGameplayActivation, CGameData_Manager::Recover_RuntimeActiveGameplayPointer
bool ReadOptionalRuntimeGameplayFile(
	const std::filesystem::path& root, const wstring_view name, bool& exists, vector<uint8_t>& bytes, string& status)
{
	std::filesystem::path path;

	if (!InspectRuntimeGameplayFile(root, name, path, exists, status))
	{
		return false;
	}

	bytes.clear();

	return !exists || Read_BoundedFile(path, 64u * 1024u, bytes, status);
}

// 같은 폴더의 고유 stage 파일을 CREATE_NEW로 열어 전체 쓰기·flush·close 후
// MoveFileEx로 최종 파일을 교체한다. 실패하면 자기 stage 삭제를 시도하고 이유를 돌려준다.
// 이 함수는 한 파일을 교체하며 포인터와 저널의 순서는 상위 트랜잭션이 관리한다.
// 주요 호출 · CGameData_Manager::Persist_RuntimeGameplayActivation, CGameData_Manager::Reset_RuntimeGameplayActivationToPackaged
bool AtomicWriteRuntimeGameplayFile(
	const std::filesystem::path& root, const wstring_view name, const string_view bytes, string& status)
{
	std::filesystem::path finalPath;
	bool finalExists = false;

	if (!InspectRuntimeGameplayFile(root, name, finalPath, finalExists, status))
	{
		return false;
	}

	const std::filesystem::path stagePath = finalPath.wstring() + L".stage." +
											std::to_wstring(::GetCurrentProcessId()) + L"." +
											std::to_wstring(::GetTickCount64());
	HANDLE file = ::CreateFileW(
		stagePath.c_str(),
		GENERIC_WRITE,
		0,
		nullptr,
		CREATE_NEW,
		FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH,
		nullptr);

	if (INVALID_HANDLE_VALUE == file)
	{
		status = "Runtime gameplay activation stage file cannot be created";
		return false;
	}

	bool succeeded = true;
	size_t written = 0u;

	// 판단 1. 임시 파일에 전체 바이트가 기록될 때까지 실제 기록량만 전진시킨다. 일부만 기록된 활성 포인터를 최종 파일과 바꾸지 않는다.
	while (written < bytes.size())
	{
		const DWORD requestBytes =
			static_cast<DWORD>((std::min)(bytes.size() - written, static_cast<size_t>((numeric_limits<DWORD>::max)())));
		DWORD chunkBytes = 0u;

		if (!::WriteFile(file, bytes.data() + written, requestBytes, &chunkBytes, nullptr) ||
			chunkBytes != requestBytes)
		{
			succeeded = false;
			break;
		}

		written += chunkBytes;
	}

	if (succeeded)
	{
		succeeded = FALSE != ::FlushFileBuffers(file);
	}

	if (!::CloseHandle(file))
	{
		succeeded = false;
	}

	if (succeeded)
	{
		succeeded =
			FALSE !=
			::MoveFileExW(stagePath.c_str(), finalPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
	}

	if (!succeeded)
	{
		(void)::DeleteFileW(stagePath.c_str());
		status = "Runtime gameplay activation atomic write failed";
		return false;
	}

	status.clear();

	return true;
}

// 활성화가 끝난 뒤 저널 정리를 시도하는 경로다. 삭제 실패를 결과로 보고하지 않으므로
// 오프라인 reset처럼 부재 확정이 필요한 경로는 아래 Exact 함수를 사용한다.
// 주요 호출 · CGameData_Manager::Complete_RuntimeGameplayActivation, CGameData_Manager::Persist_RuntimeGameplayActivation
void DeleteRuntimeGameplayJournal(const std::filesystem::path& root) noexcept
{
	std::filesystem::path path;
	bool exists = false;
	string ignored;

	if (InspectRuntimeGameplayFile(root, RUNTIME_ACTIVATION_JOURNAL_NAME, path, exists, ignored) && exists)
	{
		(void)::DeleteFileW(path.c_str());
	}
}

// 오프라인 reset이 포인터를 다시 바꾸기 전에 저널을 지우고 부재를 재검사한다.
// 삭제 실패·재등장을 성공으로 취급하지 않고 status로 돌려준다.
// 호출 · CGameData_Manager::Reset_RuntimeGameplayActivationToPackaged
bool DeleteRuntimeGameplayJournalExact(const std::filesystem::path& root, string& status)
{
	std::filesystem::path path;
	bool exists = false;

	if (!InspectRuntimeGameplayFile(root, RUNTIME_ACTIVATION_JOURNAL_NAME, path, exists, status))
	{
		return false;
	}

	if (exists && !::DeleteFileW(path.c_str()))
	{
		status = "Runtime gameplay activation journal cannot be removed";
		return false;
	}

	// 판단 1. 삭제 호출이 끝나도 같은 위치를 다시 조회한다. 저널이 다시 나타나거나 확인이 실패하면 포인터를 바꾸는 다음 복구 단계를 진행할 수 없다.
	if (!InspectRuntimeGameplayFile(root, RUNTIME_ACTIVATION_JOURNAL_NAME, path, exists, status) || exists)
	{
		if (status.empty())
		{
			status = "Runtime gameplay activation journal removal was not durable";
		}

		return false;
	}

	status.clear();

	return true;
}

NS_END

using namespace LostArk::Server::ServerGameplayFile;

NS_BEGIN(LostArk::Server)

// Run과 오프라인 reset이 빌드 구성별 named mutex를 공유해 같은 활성 포인터의 동시 변경을 막는다.
// 성공 시 handle 소유권을 호출자에게 넘기며 같은 소유 스레드가 Release를 호출해야 한다.
// 호출 · CGameData_Manager::Reset_ValtanRuntimeToPackaged, CGameData_Manager::Initialize_Gameplay(GameData_Manager_Startup.cpp)
bool CGameData_Manager::Acquire_RuntimeGameplayProcessMutex(void*& handle, string& status)
{
#ifdef _DEBUG
	constexpr const wchar_t* MUTEX_NAME = L"Local\\LostArk.Server.ValtanRuntimeActivation.Debug";
#else
	constexpr const wchar_t* MUTEX_NAME = L"Local\\LostArk.Server.ValtanRuntimeActivation.Release";
#endif
	return Acquire_NamedRuntimeGameplayProcessMutex(MUTEX_NAME, handle, status);
}

// 실제 named mutex 생성·즉시 획득 경로이며 검증 코드도 별도 이름으로 사용할 수 있다.
// 다른 프로세스 소유면 대기하지 않고 실패한다. abandoned 획득도 허용하고 디스크 복구가 상태를 검증한다.
// 호출 · CGameData_Manager::Acquire_RuntimeGameplayProcessMutex
bool CGameData_Manager::Acquire_NamedRuntimeGameplayProcessMutex(const wchar_t* name, void*& handle, string& status)
{
	handle = nullptr;

	if (nullptr == name || L'\0' == name[0])
	{
		status = "Runtime gameplay process mutex name is missing";
		return false;
	}

	HANDLE mutex = ::CreateMutexW(nullptr, FALSE, name);

	if (nullptr == mutex)
	{
		status = "Runtime gameplay process mutex cannot be created";
		return false;
	}

	const DWORD wait = ::WaitForSingleObject(mutex, 0u);

	// 판단 1. 즉시 획득과 이전 소유자 종료로 인한 획득만 허용한다. 다른 프로세스가 계속 쥔 경우에는 기다리지 않고 방금 만든 핸들을 닫는다.
	if (WAIT_OBJECT_0 != wait && WAIT_ABANDONED != wait)
	{
		::CloseHandle(mutex);
		status = WAIT_TIMEOUT == wait ? "Another Server process owns the runtime gameplay activation lock"
									  : "Runtime gameplay process mutex wait failed";
		return false;
	}

	handle = mutex;
	status.clear();

	return true;
}

// 획득한 mutex 소유권과 handle을 정리하고 nullptr로 만든다.
// 이미 비어 있으면 아무 작업 없이 끝나며 Win32 정리 오류를 반환하지 않는다.
// 호출 · CGameData_Manager::Reset_ValtanRuntimeToPackaged, CGameData_Manager::Release_ProcessLock(GameData_Manager_Startup.cpp)
void CGameData_Manager::Release_RuntimeGameplayProcessMutex(void*& handle) noexcept
{
	if (nullptr == handle)
	{
		return;
	}

	HANDLE mutex = static_cast<HANDLE>(handle);
	(void)::ReleaseMutex(mutex);
	(void)::CloseHandle(mutex);
	handle = nullptr;
}

// 룸 세대 확정 전에 디스크의 기존 포인터가 base와 같은지 검사하고 저널 → 후보 포인터 순으로 쓴다.
// 포인터 쓰기 실패 시 base 복구를 시도하며, 복구도 실패하면 저널을 남기고 실패 이유를 합친다.
// 메모리 룸은 이 함수에서 바꾸지 않는다. 호출자는 프로세스/트랜잭션 직렬화를 유지해야 한다.
// 호출 · CGameData_Manager::Commit_DataRevisionTransaction(GameData_Manager.cpp)
bool CGameData_Manager::Persist_RuntimeGameplayActivation(
	const std::filesystem::path& runtimeRoot,
	const uint32_t transactionSequence,
	const RUNTIME_ACTIVE_GAMEPLAY_GENERATION& base,
	const RUNTIME_ACTIVE_GAMEPLAY_GENERATION& candidate,
	string& status)
{
	if (0u == transactionSequence || !base.Is_Valid() || !candidate.Is_Valid() ||
		RUNTIME_GAMEPLAY_GENERATION_SOURCE::CANDIDATE != candidate.eSource || RuntimeGenerationEquals(base, candidate))
	{
		status = "Runtime gameplay activation identity is invalid";
		return false;
	}

	std::filesystem::path root;

	if (!PrepareRuntimeGameplayRoot(runtimeRoot, true, root, status))
	{
		return false;
	}

	bool journalExists = false;
	vector<uint8_t> journalBytes;

	if (!ReadOptionalRuntimeGameplayFile(root, RUNTIME_ACTIVATION_JOURNAL_NAME, journalExists, journalBytes, status) ||
		journalExists)
	{
		if (status.empty())
		{
			status = "An unfinished runtime gameplay activation journal exists";
		}

		return false;
	}

	bool pointerExists = false;
	vector<uint8_t> pointerBytes;

	if (!ReadOptionalRuntimeGameplayFile(root, RUNTIME_ACTIVE_POINTER_NAME, pointerExists, pointerBytes, status))
	{
		return false;
	}

	if (pointerExists)
	{
		RUNTIME_ACTIVE_GAMEPLAY_GENERATION diskBase{};

		// 판단 1. 기존 활성 포인터가 이번 거래의 시작 리비전과 같은지 디스크에서 다시 비교한다. 다른 저장이 먼저 바꾼 포인터 위에 새 거래를 덮지 않는다.
		if (!ParseRuntimeActivePointer(pointerBytes, diskBase, status) || !RuntimeGenerationEquals(diskBase, base))
		{
			if (status.empty())
			{
				status = "Runtime active pointer does not match process active generation";
			}

			return false;
		}
	}
	else if (RUNTIME_GAMEPLAY_GENERATION_SOURCE::CANDIDATE == base.eSource)
	{
		status = "Candidate process active generation has no durable pointer";
		return false;
	}

	// 저널이 먼저 기록되어야 포인터 교체 중 프로세스가 멈춰도 이전/다음 세대의 의미를 복구할 수 있다.
	RUNTIME_GAMEPLAY_ACTIVATION_JOURNAL journal{};
	journal.iTransactionSequence = transactionSequence;
	journal.Base = base;
	journal.Candidate = candidate;

	// 판단 2. 시작·후보 리비전을 담은 저널을 먼저 보존해야 활성 포인터 교체 도중 중단돼도 어느 거래를 복구할지 알 수 있다.
	if (!AtomicWriteRuntimeGameplayFile(
			root,
			RUNTIME_ACTIVATION_JOURNAL_NAME,
			BuildRuntimeActivationJournalBytes(journal),
			status))
	{
		return false;
	}

	// 판단 3. 새 활성 포인터 쓰기가 실패하면 기본 세대 포인터를 다시 쓰는 복구를 시도한다. 복구 실패는 원래 쓰기 실패와 구별해 저널의 후속 처리를 결정한다.
	if (!AtomicWriteRuntimeGameplayFile(
			root,
			RUNTIME_ACTIVE_POINTER_NAME,
			BuildRuntimeActivePointerBytes(candidate),
			status))
	{
		string rollbackStatus;

		if (!AtomicWriteRuntimeGameplayFile(
				root,
				RUNTIME_ACTIVE_POINTER_NAME,
				BuildRuntimeActivePointerBytes(base),
				rollbackStatus))
		{
			status += "; durable base-pointer rollback also failed: " + rollbackStatus;
			return false;
		}

		DeleteRuntimeGameplayJournal(root);
		return false;
	}

	status.clear();

	return true;
}

// 디스크 후보를 쓴 뒤 참여자 재검사가 실패했을 때 base 포인터로 되돌린다.
// 포인터 교체가 성공하면 저널 삭제를 시도한다. 이 복구 자체가 실패하면 호출자가 실행을 중단한다.
// 호출 · CGameData_Manager::Commit_DataRevisionTransaction(GameData_Manager.cpp)
bool CGameData_Manager::Rollback_RuntimeGameplayActivation(
	const std::filesystem::path& runtimeRoot, const RUNTIME_ACTIVE_GAMEPLAY_GENERATION& base, string& status)
{
	if (!base.Is_Valid())
	{
		status = "Runtime gameplay rollback base is invalid";
		return false;
	}

	std::filesystem::path root;

	if (!PrepareRuntimeGameplayRoot(runtimeRoot, false, root, status) || !AtomicWriteRuntimeGameplayFile(
																			 root,
																			 RUNTIME_ACTIVE_POINTER_NAME,
																			 BuildRuntimeActivePointerBytes(base),
																			 status))
	{
		return false;
	}

	DeleteRuntimeGameplayJournal(root);
	status.clear();

	return true;
}

// 시작 복구 또는 메모리 확정이 끝난 뒤 저널 정리를 시도한다.
// 활성 포인터는 보존하며 삭제 성공을 반환하는 API는 아니다.
// 호출 · CGameData_Manager::Load_RuntimeActiveGameplayGeneration, CGameData_Manager::Commit_DataRevisionTransaction(GameData_Manager.cpp)
void CGameData_Manager::Complete_RuntimeGameplayActivation(const std::filesystem::path& runtimeRoot) noexcept
{
	std::filesystem::path root;
	string ignored;

	if (PrepareRuntimeGameplayRoot(runtimeRoot, false, root, ignored))
	{
		DeleteRuntimeGameplayJournal(root);
	}
}

// Run의 세대 로드와 오프라인 reset이 디스크 포인터·저널을 읽어 정확한 이전/후보 세대를 고른다.
// 파일을 쓰지 않으며 active를 packaged로 초기화한 뒤 결과를 채운다. 실패 시 출력은 확정값이 아니다.
// packaged 식별자 차이 허용은 명시적 reset 경로에만 전달된다.
// 호출 · CGameData_Manager::Load_RuntimeActiveGameplayGeneration, CGameData_Manager::Reset_RuntimeGameplayActivationToPackaged
bool CGameData_Manager::Recover_RuntimeActiveGameplayPointer(
	const std::filesystem::path& runtimeRoot,
	const RUNTIME_ACTIVE_GAMEPLAY_GENERATION& packaged,
	RUNTIME_ACTIVE_GAMEPLAY_GENERATION& active,
	bool& hasPersistedPointer,
	string& status,
	const bool allowPackagedIdentityDrift)
{
	active = packaged;
	hasPersistedPointer = false;

	if (!packaged.Is_Valid() || RUNTIME_GAMEPLAY_GENERATION_SOURCE::PACKAGED_BASELINE != packaged.eSource)
	{
		status = "Packaged runtime gameplay identity is invalid";
		return false;
	}

	error_code existsError;

	if (!std::filesystem::exists(runtimeRoot, existsError))
	{
		if (existsError)
		{
			status = "Runtime gameplay activation root status failed";
			return false;
		}

		status.clear();
		return true;
	}

	std::filesystem::path root;

	if (!PrepareRuntimeGameplayRoot(runtimeRoot, false, root, status))
	{
		return false;
	}

	bool pointerExists = false;
	bool journalExists = false;
	vector<uint8_t> pointerBytes;
	vector<uint8_t> journalBytes;

	if (!ReadOptionalRuntimeGameplayFile(root, RUNTIME_ACTIVE_POINTER_NAME, pointerExists, pointerBytes, status) ||
		!ReadOptionalRuntimeGameplayFile(root, RUNTIME_ACTIVATION_JOURNAL_NAME, journalExists, journalBytes, status))
	{
		return false;
	}

	RUNTIME_ACTIVE_GAMEPLAY_GENERATION pointer{};

	if (pointerExists && !ParseRuntimeActivePointer(pointerBytes, pointer, status))
	{
		return false;
	}

	// 판단 1. 저널이 없으면 중간에 끊긴 교체가 없다. 저장된 활성 포인터 또는 패키지 기준을 선택하고 미완료 거래 복구는 건너뛴다.
	if (!journalExists)
	{
		if (pointerExists)
		{
			active = pointer;
		}

		hasPersistedPointer = pointerExists;

		if (RUNTIME_GAMEPLAY_GENERATION_SOURCE::PACKAGED_BASELINE == active.eSource && !allowPackagedIdentityDrift &&
			!RuntimeGenerationEquals(active, packaged))
		{
			status = "Durable packaged pointer does not match packaged gameplay";
			return false;
		}

		status.clear();
		return true;
	}

	// 저널이 있으면 포인터가 가리킨 값이 정확히 base 또는 candidate여야 한다.
	// 제3의 식별자나 설명할 수 없는 부재는 추측으로 복구하지 않는다.
	RUNTIME_GAMEPLAY_ACTIVATION_JOURNAL journal{};

	if (!ParseRuntimeActivationJournal(journalBytes, journal, status))
	{
		return false;
	}

	// 판단 2. 저널의 후보와 활성 포인터가 이미 같으면 교체가 끝난 뒤 정리 전에 중단된 것이다. 디스크에서 확인한 상태에 맞춰 복구한다.
	if (pointerExists && RuntimeGenerationEquals(pointer, journal.Candidate))
	{
		active = journal.Candidate;
	}
	else if (pointerExists && RuntimeGenerationEquals(pointer, journal.Base))
	{
		active = journal.Base;
	}
	else if (
		!pointerExists && RUNTIME_GAMEPLAY_GENERATION_SOURCE::PACKAGED_BASELINE == journal.Base.eSource &&
		(allowPackagedIdentityDrift || RuntimeGenerationEquals(journal.Base, packaged)))
	{
		active = journal.Base;
	}
	else
	{
		status = "Activation journal cannot recover to an exact old or new generation";
		return false;
	}

	hasPersistedPointer = pointerExists;

	if (RUNTIME_GAMEPLAY_GENERATION_SOURCE::PACKAGED_BASELINE == active.eSource && !allowPackagedIdentityDrift &&
		!RuntimeGenerationEquals(active, packaged))
	{
		status = "Recovered packaged generation does not match packaged gameplay";
		return false;
	}

	status.clear();

	return true;
}

// 오프라인 reset이 검증한 packaged 세대로 디스크 포인터를 교체한다.
// 먼저 기존 저널의 정확한 세대를 확정하고 저널 부재를 확인하므로 중단 후 모호한 세대를 남기지 않는다.
// 호출 · CGameData_Manager::Reset_ValtanRuntimeToPackaged
bool CGameData_Manager::Reset_RuntimeGameplayActivationToPackaged(
	const std::filesystem::path& runtimeRoot, const RUNTIME_ACTIVE_GAMEPLAY_GENERATION& packaged, string& status)
{
	if (!packaged.Is_Valid() || RUNTIME_GAMEPLAY_GENERATION_SOURCE::PACKAGED_BASELINE != packaged.eSource)
	{
		status = "Packaged runtime gameplay identity is invalid for reset";
		return false;
	}

	RUNTIME_ACTIVE_GAMEPLAY_GENERATION recovered{};
	bool hadPointer = false;

	if (!Recover_RuntimeActiveGameplayPointer(runtimeRoot, packaged, recovered, hadPointer, status, true))
	{
		return false;
	}

	(void)hadPointer;

	// 오프라인 schema 갱신용 reset 경로다. 앞선 복구는 디스크 포인터/저널의 구조와
	// 정확한 이전/다음 식별자를 검증했다. 버릴 후보 artifact는 없거나 손상됐거나 폐기한
	// bootstrap schema일 수 있으므로 다시 admission하지 않는다. 아래에서는 새로 검증한
	// packaged 세대만 선택한다. 잘못되거나 모호한 포인터/저널은 쓰기 전에 거부한다.

	std::filesystem::path root;

	if (!PrepareRuntimeGameplayRoot(runtimeRoot, true, root, status))
	{
		return false;
	}

	// 판단 1. 먼저 저널의 정확한 이전/다음 세대를 포인터에 확정한다. 이 쓰기 전후에 중단돼도
	// 완전한 세대 하나를 가리키게 한 뒤, packaged 포인터를 한 번의 원자적 교체로 선택한다.
	if (!AtomicWriteRuntimeGameplayFile(
			root,
			RUNTIME_ACTIVE_POINTER_NAME,
			BuildRuntimeActivePointerBytes(recovered),
			status) ||
		!DeleteRuntimeGameplayJournalExact(root, status))
	{
		return false;
	}

	if (!RuntimeGenerationEquals(recovered, packaged) && !AtomicWriteRuntimeGameplayFile(
															 root,
															 RUNTIME_ACTIVE_POINTER_NAME,
															 BuildRuntimeActivePointerBytes(packaged),
															 status))
	{
		return false;
	}

	status.clear();

	return true;
}

// Run 시작 때 복구한 포인터가 packaged이면 전달된 catalog를 공유하고, 후보이면 artifact를 다시 검증한다.
// 후보 raw/비발탄 해시와 HOT_RELOAD base profile까지 일치해야 activeGeneration을 넘긴다.
// 실패하면 activeGeneration은 비어 있고 아직 listener나 룸 worker를 시작하지 않는다.
// 호출 · CGameData_Manager::Initialize_Gameplay(GameData_Manager_Startup.cpp)
bool CGameData_Manager::Load_RuntimeActiveGameplayGeneration(
	const std::filesystem::path& runtimeRoot,
	const shared_ptr<const CGameplayCatalog>& packagedGeneration,
	const RUNTIME_ACTIVE_GAMEPLAY_GENERATION& packaged,
	shared_ptr<const CGameplayCatalog>& activeGeneration,
	RUNTIME_ACTIVE_GAMEPLAY_GENERATION& active,
	bool& isCandidate,
	string& status)
{
	activeGeneration.reset();
	isCandidate = false;
	bool hasPersistedPointer = false;

	if (nullptr == packagedGeneration ||
		!Recover_RuntimeActiveGameplayPointer(runtimeRoot, packaged, active, hasPersistedPointer, status))
	{
		return false;
	}

	// 판단 1. 복구한 포인터가 패키지를 가리키면 이미 로드한 카탈로그를 공유한다. 저장된 후보를 가리킬 때만 게시물과 revision을 다시 검증해 활성 세대를 고른다.
	if (RUNTIME_GAMEPLAY_GENERATION_SOURCE::PACKAGED_BASELINE == active.eSource)
	{
		activeGeneration = packagedGeneration;
		Complete_RuntimeGameplayActivation(runtimeRoot);
		status.clear();
		return true;
	}

	LostArk::Shared::C2S_DATA_REVISION_PREPARE_REQUEST request{};
	request.iTransactionSequence = 1u;
	request.BaseRevision = packaged.Revision;
	request.CandidateRevision = active.Revision;
	request.iRequiredPresentationLaneMask = LostArk::Shared::GAMEPLAY_PRESENTATION_KNOWN_LANE_MASK;
	shared_ptr<const CGameplayCatalog> candidateGeneration;
	LostArk::Shared::GameplayDataRevision bootstrapRevision{};
	LostArk::Shared::GameplayDataRevision nonValtanRevision{};

	if (!Admit_ValtanCandidateGeneration(
			request,
			packaged.NonValtanGameplayRevision,
			candidateGeneration,
			bootstrapRevision,
			nonValtanRevision,
			status) ||
		bootstrapRevision != active.BootstrapContentRevision || nonValtanRevision != active.NonValtanGameplayRevision ||
		!Validate_ValtanHotReloadBaseProfile(
			packagedGeneration->Find_Boss("BOSS_VALTAN"),
			nullptr == candidateGeneration ? nullptr : candidateGeneration->Find_Boss("BOSS_VALTAN"),
			status))
	{
		if (status.empty())
		{
			status = "Durable runtime candidate failed startup admission";
		}

		return false;
	}

	activeGeneration = std::move(candidateGeneration);
	isCandidate = true;
	Complete_RuntimeGameplayActivation(runtimeRoot);
	status.clear();

	return true;
}

int CGameData_Manager::Finish_ValtanRuntimeToPackaged(void*& processMutex, const int code)
{
	CGameData_Manager::Release_RuntimeGameplayProcessMutex(processMutex);
	return code;
}

// Main의 명시적 reset 옵션이 사용하는 Debug 전용 오프라인 작업이다.
// 프로세스 mutex를 획득하고 packaged bootstrap을 검증한 뒤 포인터만 교체하며 네트워크를 시작하지 않는다.
// 각 반환 경로는 finish로 mutex를 정리하고 실패 종류에 맞는 종료 코드를 돌려준다.
// 검사 호출 · main(Main.cpp)
int CGameData_Manager::Reset_ValtanRuntimeToPackaged()
{
#ifndef _DEBUG
	std::cerr << "Valtan runtime reset is unavailable in Release builds.\n";
	return 2;
#else
	void* processMutex = nullptr;
	string status;
	// 판단 1. 실행 중 서버와 같은 포인터를 두 프로세스가 동시에 바꾸지 않도록 먼저 프로세스 잠금을 얻는다. 획득 실패 시 디스크의 세대 정보를 읽고 교체하는 절차에 들어가지 않는다.
	if (!CGameData_Manager::Acquire_RuntimeGameplayProcessMutex(processMutex, status))
	{
		std::cerr << "Valtan runtime reset refused. Status=" << status << '\n';
		return 3;
	}

	auto packagedCatalog = std::make_shared<CGameplayCatalog>();
	if (nullptr == packagedCatalog || !packagedCatalog->Load())
	{
		std::cerr << "Packaged gameplay failed to load for Valtan reset. Status="
				  << (nullptr == packagedCatalog ? "allocation failed" : packagedCatalog->Get_Status()) << '\n';
		return Finish_ValtanRuntimeToPackaged(processMutex, 1);
	}
	const std::filesystem::path bootstrapPath = Resolve_RuntimeGameplayBootstrap();
	GameplayDataRevision nonValtanRevision{};
	if (bootstrapPath.empty() || !Build_NonValtanGameplayRevision(bootstrapPath, nonValtanRevision, status))
	{
		std::cerr << "Packaged gameplay identity failed for Valtan reset. Status=" << status << '\n';
		return Finish_ValtanRuntimeToPackaged(processMutex, 1);
	}
	RUNTIME_ACTIVE_GAMEPLAY_GENERATION packaged{};
	packaged.eSource = RUNTIME_GAMEPLAY_GENERATION_SOURCE::PACKAGED_BASELINE;
	packaged.Revision = packagedCatalog->Get_ActiveRevision();
	packaged.BootstrapContentRevision = packaged.Revision;
	packaged.NonValtanGameplayRevision = nonValtanRevision;
	const std::filesystem::path repositoryRoot = Resolve_RepositoryRoot();
	const std::filesystem::path runtimeRoot =
		repositoryRoot.empty()
			? std::filesystem::path{}
			: (repositoryRoot / L"Intermediate" / L"ValtanTuningRuntime" / L"Server" / L"Debug").lexically_normal();
	if (runtimeRoot.empty() ||
		!CGameData_Manager::Reset_RuntimeGameplayActivationToPackaged(runtimeRoot, packaged, status))
	{
		std::cerr << "Valtan runtime reset failed closed. Status="
				  << (status.empty() ? "runtime root unavailable" : status) << '\n';
		return Finish_ValtanRuntimeToPackaged(processMutex, 1);
	}
	std::cout << "Valtan runtime reset selected packaged gameplay revision "
			  << LostArk::Shared::Format_GameplayDataRevision(packaged.Revision) << ". Restart Server normally.\n";
	return Finish_ValtanRuntimeToPackaged(processMutex, 0);
#endif
}

static const ServerGameplayFile::JSON_VALUE* Find_DiagnosticMember(
	ServerGameplayFile::JSON_VALUE& root, const string_view name)
{
	for (size_t index = 0u; index < root.MemberNames.size(); ++index)
	{
		if (root.MemberNames[index] == name)
		{
			return &root.MemberValues[index];
		}
	}

	return nullptr;
}

// On_SessionClosed가 만든 JSON의 기본 schema/version/protocol/reason/outbound를 검사한다.
// 모든 outbound 수치 필드까지 검증하는 전체 schema validator는 아니며 실패 이유를 status로 알린다.
// 호출 · CSession_Manager::Handle_SessionClosed(Session_Manager.cpp)
bool CSession_Manager::Validate_ServerSessionDiagnosticJson(const string_view json, string& status)
{
	JSON_VALUE root{};
	CBoundedJsonParser parser{json};

	// 판단 1. 문법 오류이면 파서의 진단을 보존한다. 파싱은 됐지만 루트가 객체가 아닌 경우에만 세션 진단용 오류 문구를 채운다.
	if (!parser.Parse(root, status) || JSON_KIND::OBJECT != root.eKind)
	{
		if (status.empty())
		{
			status = "Session diagnostic root must be a JSON object";
		}

		return false;
	}

	const JSON_VALUE* schema = Find_DiagnosticMember(root, "schema");
	const JSON_VALUE* formatVersion = Find_DiagnosticMember(root, "formatVersion");
	const JSON_VALUE* protocolVersion = Find_DiagnosticMember(root, "networkProtocolVersion");
	const JSON_VALUE* reason = Find_DiagnosticMember(root, "reason");
	const JSON_VALUE* outbound = Find_DiagnosticMember(root, "outbound");

	if (nullptr == schema || JSON_KIND::STRING != schema->eKind ||
		"lostark.server-session-diagnostic" != schema->String || nullptr == formatVersion ||
		JSON_KIND::INTEGER != formatVersion->eKind || formatVersion->isNegative || 1u != formatVersion->Integer ||
		nullptr == protocolVersion || JSON_KIND::INTEGER != protocolVersion->eKind || protocolVersion->isNegative ||
		LostArk::Shared::NETWORK_PROTOCOL_VERSION != protocolVersion->Integer || nullptr == reason ||
		JSON_KIND::STRING != reason->eKind || reason->String.empty() || nullptr == outbound ||
		JSON_KIND::OBJECT != outbound->eKind)
	{
		status = "Session diagnostic schema/format/protocol/reason/outbound contract invalid";
		return false;
	}

	status.clear();

	return true;
}

// 검증 코드도 실제 후보 경로 admission과 같은 정규 파일 검사를 사용하도록 공개한 얇은 진입점이다.
// 선언은 private이며 friend인 CServerGameplayContractRunner가 접근한다. 제품 외부에 노출한 public API는 아니다.
// 검사 호출 · CServerGameplayContractRunner::Run_RevisionProtocol(ServerGameplayContractTests_RevisionProtocol.cpp)
bool CGameData_Manager::Resolve_CandidateArtifactForAdmission(
	const std::filesystem::path& candidateDirectory,
	const string& relativePath,
	std::filesystem::path& resolvedPath,
	string& status)
{
	return Resolve_ExactRegularFile(candidateDirectory, relativePath, resolvedPath, status);
}

// 후보 검증과 계약 검사에서 동일한 비발탄 bootstrap 행 해시를 계산한다. 파일 내용은 변경하지 않는다.
// 검사 호출 · CServerGameplayContractRunner::Run_RevisionProtocol(ServerGameplayContractTests_RevisionProtocol.cpp)
bool CGameData_Manager::Build_NonValtanGameplayRevisionForAdmission(
	const std::filesystem::path& bootstrapPath, LostArk::Shared::GameplayDataRevision& revision, string& status)
{
	return Build_NonValtanGameplayRevision(bootstrapPath, revision, status);
}

// 계약 검사가 실제 artifact와 같은 SHA-256 계산을 사용하도록 연결한다. 성공 시에만 revision을 갱신한다.
// 검사 호출 · Run_ServerBingoContractTests(ServerGameplayContractTests_Bingo.cpp), CServerGameplayContractRunner::Run_KoukuBundles(ServerGameplayContractTests_KoukuBundles.cpp)
bool CGameData_Manager::Hash_GameplayFileForAdmission(
	const std::filesystem::path& path, LostArk::Shared::GameplayDataRevision& revision, string& status)
{
	return Hash_FileSha256(path, revision, status);
}

// 후보 admission과 시작 복구가 현재 엔티티 상태에 복사된 발탄 기본값 변경을 차단한다.
// 허용되지 않는 값 차이는 status로 ENCOUNTER_RESET 필요를 알리고 profile을 수정하지 않는다.
// 호출 · CGameData_Manager::Load_RuntimeActiveGameplayGeneration, CGameData_Manager::Prepare_RequestedRevision(GameData_Manager_Admission.cpp)
bool CGameData_Manager::Validate_ValtanHotReloadBaseProfile(
	const BOSS_RUNTIME_PROFILE* activeProfile, const BOSS_RUNTIME_PROFILE* candidateProfile, string& status)
{
	// 판단 1. 이 값들은 spawn 때 엔티티의 체력·전투·이동 상태에 복사된다.
	// 불변 정의만 교체해서는 이미 생성된 엔티티에 적용되지 않으므로 변경을 거부한다.
	if (nullptr == activeProfile || nullptr == candidateProfile)
	{
		status = "Valtan HOT_RELOAD base profile is unavailable; "
				 "ENCOUNTER_RESET required";
		return false;
	}

	if (activeProfile->iMaximumHp != candidateProfile->iMaximumHp ||
		activeProfile->iDamageReferenceHp != candidateProfile->iDamageReferenceHp ||
		activeProfile->iMaximumHealthBars != candidateProfile->iMaximumHealthBars ||
		activeProfile->iAttackPower != candidateProfile->iAttackPower ||
		activeProfile->fCollisionRadius != candidateProfile->fCollisionRadius ||
		activeProfile->fEngageDistance != candidateProfile->fEngageDistance ||
		activeProfile->fMoveSpeed != candidateProfile->fMoveSpeed)
	{
		status = "Candidate changes live Valtan base fields; "
				 "ENCOUNTER_RESET required";
		return false;
	}

	status.clear();

	return true;
}

NS_END
