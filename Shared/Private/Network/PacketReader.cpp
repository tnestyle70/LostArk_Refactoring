#include "Network/PacketReader.h"
#include "Shared_Defines.h"

NS_BEGIN(LostArk::Shared)

// 입력 범위만 차용하고 원본 프레임의 소유권은 수신 측에 둔다.
CPacketReader::CPacketReader(span<const uint8_t> buffer) : m_Buffer{buffer}
{
}

bool CPacketReader::Read_U8(uint8_t& value)
{
	// 판단 1. 남은 바이트가 없을 때에는 출력과 읽기 위치를 유지한다. 한 바이트를 확보하면 그 값만 전달하고 위치를 한 칸 민다.
	if (!Can_Read(1))
	{
		return false;
	}

	value = m_Buffer[m_iOffset];
	++m_iOffset;

	return true;
}

// Writer가 낮은 바이트부터 기록한 순서에 맞춰 값을 복원한다.
bool CPacketReader::Read_U16(uint16_t& value)
{
	// 판단 1. 두 바이트를 모두 확보해야 낮은 바이트부터 16비트 값으로 조합할 수 있다. 첫 바이트만 소비한 상태를 남기지 않는다.
	if (!Can_Read(2))
	{
		return false;
	}

	value = static_cast<uint16_t>(m_Buffer[m_iOffset]) | (static_cast<uint16_t>(m_Buffer[m_iOffset + 1]) << 8);

	m_iOffset += 2;

	return true;
}

bool CPacketReader::Read_U32(uint32_t& value)
{
	// 판단 1. 상위 바이트까지 네 칸을 읽을 수 있을 때만 32비트 값을 조립한다. 잘린 입력은 호출자가 들고 있는 값을 바꾸지 않는다.
	if (!Can_Read(4))
	{
		return false;
	}

	// 시프트 전에 각 바이트를 U32로 확장해 최상위 비트까지 복원한다.
	value = static_cast<uint32_t>(m_Buffer[m_iOffset]) | (static_cast<uint32_t>(m_Buffer[m_iOffset + 1]) << 8) |
			(static_cast<uint32_t>(m_Buffer[m_iOffset + 2]) << 16) |
			(static_cast<uint32_t>(m_Buffer[m_iOffset + 3]) << 24);

	m_iOffset += 4;

	return true;
}

bool CPacketReader::Read_U64(uint64_t& value)
{
	// 판단 1. 하위 32비트만 읽은 상태로 실패하지 않도록 8바이트 전체를 먼저 확인한다.
	if (!Can_Read(8u))
	{
		return false;
	}

	uint32_t low = 0u, high = 0u;

	Read_U32(low);
	Read_U32(high);
	value = static_cast<uint64_t>(low) | (static_cast<uint64_t>(high) << 32u);

	return true;
}

bool CPacketReader::Read_F32(float& value)
{
	uint32_t rawBits = 0;

	// 판단 1. 실수는 패킷의 32비트 표현을 그대로 해석한다. 원시 비트 전체를 읽을 수 없으면 부동소수점 출력에 대입하지 않는다.
	if (!Read_U32(rawBits))
	{
		return false;
	}

	// 비트열을 그대로 해석해 실수의 부호와 지수, 가수를 보존한다.
	value = bit_cast<float>(rawBits);

	return true;
}

// 길이는 문자 수가 아닌 바이트 수다. 길이를 먼저 읽고 상한과 남은 범위를 검증한 뒤에만 복사한다.
bool CPacketReader::Read_String(string& value, size_t maxByteLength)
{
	uint16_t stringByteLength = {};

	// 판단 1. 문자열의 바이트 수를 읽지 못하면 본문의 끝을 정할 수 없어 호출자의 문자열을 보존한다.
	if (!Read_U16(stringByteLength))
	{
		return false;
	}

	// 판단 2. 길이 필드는 이미 소비했다. 선언 길이가 호출자가 정한 상한을 넘으면 문자열 메모리를 할당하거나 본문을 복사하지 않는다.
	if (stringByteLength > maxByteLength)
	{
		return false;
	}

	// 판단 3. 상한에 맞아도 선언한 본문 바이트가 남아 있어야 복사할 수 있다. 잘린 문자열을 완성된 값으로 넘기지 않는다.
	if (!Can_Read(stringByteLength))
	{
		return false;
	}

	// 종료 문자가 없는 본문이므로 시작 주소와 정확한 길이를 함께 지정한다.
	const char* stringBegin = reinterpret_cast<const char*>(m_Buffer.data() + m_iOffset);
	value.assign(stringBegin, stringByteLength);
	m_iOffset += stringByteLength;

	return true;
}

size_t CPacketReader::Get_RemainingSize() const
{
	return m_Buffer.size() - m_iOffset;
}

bool CPacketReader::Can_Read(size_t byteCount) const
{
	// 판단 1. 잘못된 위치에서 부호 없는 뺄셈이 큰 양수로 바뀌지 않도록 먼저 범위를 검사한다.
	if (m_iOffset > m_Buffer.size())
	{
		return false;
	}

	return byteCount <= m_Buffer.size() - m_iOffset;
}

NS_END
