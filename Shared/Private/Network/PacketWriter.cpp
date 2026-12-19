#include "Network/PacketWriter.h"
#include "Shared_Defines.h"

NS_BEGIN(LostArk::Shared)

void CPacketWriter::Write_U8(uint8_t value)
{
	m_Buffer.push_back(value);
}

// 정수는 낮은 바이트부터 기록해 CPU의 메모리 배치와 관계없이 같은 순서로 전송한다.
void CPacketWriter::Write_U16(uint16_t value)
{
	m_Buffer.push_back(static_cast<uint8_t>(value & 0xFF));
	m_Buffer.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
}

void CPacketWriter::Write_U32(uint32_t value)
{
	m_Buffer.push_back(static_cast<uint8_t>(value & 0xFF));
	m_Buffer.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
	m_Buffer.push_back(static_cast<uint8_t>((value >> 16) & 0xFF));
	m_Buffer.push_back(static_cast<uint8_t>((value >> 24) & 0xFF));
}

// Reader도 같은 순서로 하위 32비트와 상위 32비트를 결합한다.
void CPacketWriter::Write_U64(uint64_t value)
{
	Write_U32(static_cast<uint32_t>(value));
	Write_U32(static_cast<uint32_t>(value >> 32u));
}

// 실수를 정수로 반올림하지 않고 32비트 표현을 그대로 기록한다.
void CPacketWriter::Write_F32(float value)
{
	static_assert(sizeof(float) == sizeof(uint32_t));

	const uint32_t rawBits = bit_cast<uint32_t>(value);

	Write_U32(rawBits);
}

// 길이를 헤더나 필드 규약에서 이미 정한 본문에는 길이를 추가하지 않는다.
void CPacketWriter::Write_Bytes(span<const uint8_t> bytes)
{
	m_Buffer.insert(m_Buffer.end(), bytes.begin(), bytes.end());
}

// 필드 상한과 U16 표현 범위를 먼저 검사한다. 어느 쪽을 넘어도 길이와 본문을 모두 기록하지 않는다.
bool CPacketWriter::Write_String(string_view value, size_t maxByteLength)
{
	// 판단 1. 필드별 허용 바이트를 넘으면 길이 접두부조차 쓰지 않아 호출자가 이전까지 완성한 출력만 남는다.
	if (value.size() > maxByteLength)
	{
		return false;
	}

	// 판단 2. 필드 상한이 넉넉해도 길이 접두부는 16비트다. 실제 바이트 수가 이 범위를 넘으면 잘린 길이를 쓰는 대신 실패한다.
	if (value.size() > (numeric_limits<uint16_t>::max)())
	{
		return false;
	}

	// 수신자는 길이만큼 읽으므로 문자열 끝에 종료 문자를 붙이지 않는다.
	Write_U16(static_cast<uint16_t>(value.size()));

	for (const char character : value)
	{
		m_Buffer.push_back(static_cast<uint8_t>(character));
	}

	return true;
}

NS_END
