// 32 byte revision의 검사·텍스트 변환·wire 읽기/쓰기를 구현한다.
#include "GameplayDataRevision.h"
#include "Network/PacketReader.h"
#include "Network/PacketWriter.h"

NS_BEGIN(LostArk::Shared)

// 한 문자를 4비트 값으로 변환한다. 허용하지 않는 문자는 -1이며 로케일에 의존하지 않는다.
// 호출 · Try_Parse_GameplayDataRevision
static int Hex_Nibble(const char value) noexcept
{
	// 판단 1. 숫자·소문자·대문자 16진 표기를 같은 4비트 값으로 접는다. 세 범위에 들지 않는 문자는 호출자가 실패로 구별할 수 있도록 남긴다.
	if ('0' <= value && value <= '9')
	{
		return value - '0';
	}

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

// 문서와 패킷에서는 전부 0인 값을 미지정 revision으로 취급한다.
bool GameplayDataRevision::Is_Valid() const noexcept
{
	// 판단 1. 전부 0인 32바이트 값은 세대가 미지정됐다는 뜻이므로 실제 리비전인지 전체 배열에서 확인한다.
	for (const uint8_t byte : Bytes)
	{
		// 판단 1-1. 0이 아닌 바이트 하나를 만나면 미지정 값과 구별됐다. 남은 바이트를 검사할 필요가 없다.
		if (byte != 0u)
		{
			return true;
		}
	}

	return false;
}

// loader의 텍스트 입력을 지역 decoded에 모은 뒤 성공할 때만 호출자의 revision에 대입한다.
// 주요 호출 · CNetworkManager::Send_KoukuSaydonPatternTestDraft(NetworkManager_Boss.cpp), CNetworkManager::Compute_KoukuDraftRowsRevision(NetworkManager_Revision.cpp)
bool Try_Parse_GameplayDataRevision(const string_view hex, GameplayDataRevision& revision) noexcept
{
	// 판단 1. 32바이트 세대 값에는 16진 문자 64개가 정확히 필요하다. 길이가 맞지 않으면 기존 리비전을 보존한다.
	if (GAMEPLAY_DATA_REVISION_HEX_BYTES != hex.size())
	{
		return false;
	}

	GameplayDataRevision decoded{};

	// 판단 2. 두 문자씩 해석해 지역 배열의 한 바이트를 채운다. 마지막 쌍까지 유효해야 호출자에게 값을 넘긴다.
	for (size_t index = 0; index < decoded.Bytes.size(); ++index)
	{
		const int high = Hex_Nibble(hex[index * 2u]);
		const int low = Hex_Nibble(hex[index * 2u + 1u]);

		// 판단 2-1. 한 쌍에서 어느 쪽이든 16진 숫자가 아니면 지금까지 읽은 바이트를 공개하지 않고 실패한다.
		if (0 > high || 0 > low)
		{
			return false;
		}

		// 앞 문자는 상위 4비트, 뒤 문자는 하위 4비트다. 두 문자가 한 바이트가 된다.
		decoded.Bytes[index] = static_cast<uint8_t>((high << 4) | low);
	}

	// 판단 3. 문법에 맞는 64자리라도 모두 0이면 미지정 값이다. 유효한 세대로 등록하지 않는다.
	if (!decoded.Is_Valid())
	{
		return false;
	}

	revision = decoded;

	return true;
}

// 값의 소유 복사본인 문자열을 반환한다. 호출자가 보관해도 입력 revision의 수명에 묶이지 않는다.
// 주요 호출 · Client::CAnimation_Tool::Is_ValtanCompositionPatternSoundRuntimeReady(Animation_Tool_CompositionSounds.cpp), Client::CAnimation_Tool::Retry_ValtanCompositionPatternSoundRuntimeApply(Animation_Tool_CompositionSounds.cpp)
string Format_GameplayDataRevision(const GameplayDataRevision& revision)
{
	// 판단 1. 미지정 리비전은 빈 문자열로 돌려보내 유효한 64자리 해시와 구별한다.
	if (!revision.Is_Valid())
	{
		return {};
	}

	// 각 byte의 상위/하위 4비트를 두 문자로 풀어 원래 순서를 유지한다. 문자열 할당 예외는 이 함수 밖으로 전달된다.
	static constexpr char DIGITS[] = "0123456789abcdef";
	string result(GAMEPLAY_DATA_REVISION_HEX_BYTES, '0');

	// 판단 2. 바이트마다 상위·하위 네 비트를 같은 순서로 두 글자에 옮겨 문서와 로그가 동일한 해시를 표시하게 한다.
	for (size_t index = 0; index < revision.Bytes.size(); ++index)
	{
		result[index * 2u] = DIGITS[revision.Bytes[index] >> 4u];
		result[index * 2u + 1u] = DIGITS[revision.Bytes[index] & 0x0fu];
	}

	return result;
}

// 메시지 serializer가 유효한 revision의 원시 32바이트를 writer 소유 버퍼에 추가한다.
// 주요 호출 · PacketFields::Write_RequiredPinnedRevisions(PacketMessages.cpp), PacketFields::Write_TestIdentity(PacketMessages_Boss.cpp)
bool Write_GameplayDataRevision(CPacketWriter& writer, const GameplayDataRevision& revision)
{
	// 판단 1. 미지정 값은 송신할 세대로 쓸 수 없다. 패킷에 바이트를 추가하기 전에 거절한다.
	if (!revision.Is_Valid())
	{
		return false;
	}

	writer.Write_Bytes(span<const uint8_t>{revision.Bytes});

	return true;
}

// 메시지 parser가 사용하는 고정 길이 reader다. 출력 보존과 reader 위치 복원은 서로 다른 계약이다.
// Read_U8 실패나 all-zero 검사 실패 전에 소비한 바이트를 되감지 않으므로 호출자는 실패한 메시지를 버린다.
// 주요 호출 · PacketFields::Read_RequiredPinnedRevisions(PacketMessages.cpp), PacketFields::Read_TestIdentity(PacketMessages_Boss.cpp)
bool Read_GameplayDataRevision(CPacketReader& reader, GameplayDataRevision& revision)
{
	GameplayDataRevision decoded{};

	// 판단 1. 수신한 32바이트는 지역 값에 채운다. 패킷이 잘려도 호출자의 마지막 유효 세대를 덮지 않는다.
	for (uint8_t& value : decoded.Bytes)
	{
		// 판단 1-1. 한 바이트라도 읽지 못하면 입력을 끝까지 받지 못한 것이다. 앞에서 읽은 조각을 세대로 채택하지 않는다.
		if (!reader.Read_U8(value))
		{
			return false;
		}
	}

	// 판단 2. 바이트 수가 맞아도 모두 0이면 미지정 값이므로 출력 세대를 교체하지 않는다.
	if (!decoded.Is_Valid())
	{
		return false;
	}

	revision = decoded;

	return true;
}

NS_END
