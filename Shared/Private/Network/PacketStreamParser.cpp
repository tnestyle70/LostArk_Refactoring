#include "Network/PacketStreamParser.h"

NS_BEGIN(LostArk::Shared)

// 수신한 조각을 연결별 버퍼에 모은다. 앞선 호출에서 남은 미완성 프레임은 이어서 읽는다.
bool CPacketStreamParser::Append(span<const uint8_t> bytes)
{
	// 앞쪽에 남아 있는 소비 영역을 제거한 후 누적 크기를 제한한다.
	Compact();

	// 판단 1. 이미 소비한 앞부분을 압축한 뒤에도 새 조각이 누적 상한을 넘으면 바이트를 덧붙이지 않고 수신 측에 실패를 알린다.
	if (bytes.size() > MAX_BUFFERED_PACKET_BYTES - m_Buffer.size())
	{
		return false;
	}

	m_Buffer.insert(m_Buffer.end(), bytes.begin(), bytes.end());

	return true;
}

// 수신 루프는 FRAME_READY인 동안 반복 호출해 한 번에 도착한 여러 프레임을 차례로 꺼낸다.
PACKET_PARSE_RESULT CPacketStreamParser::Try_Pop(PACKET_FRAME& frame)
{
	const size_t remainingSize = Get_BufferedByteCount();

	// 판단 1. 고정 헤더조차 다 도착하지 않았으면 오류 여부를 정할 수 없다. 읽기 위치를 보존하고 다음 조각을 기다린다.
	if (remainingSize < PACKET_HEADER_BYTES)
	{
		return PACKET_PARSE_RESULT::NEED_MORE_DATA;
	}

	// 앞서 꺼낸 프레임은 건너뛰고 다음 헤더부터 검사한다.
	const span<const uint8_t> unreadBytes{m_Buffer.data() + m_iReadOffset, remainingSize};

	PACKET_HEADER header{};

	// 판단 2. 헤더 길이와 패킷 종류를 검사한다. 해석할 수 없으면 이후 경계도 알 수 없어 누적분을 비우고 잘못된 프레임을 알린다.
	if (!Read_Packet_Header(unreadBytes, header))
	{
		// 잘못된 길이로는 다음 경계를 찾을 수 없으므로 해당 연결의 누적 바이트를 폐기한다.
		Reset();

		return PACKET_PARSE_RESULT::INVALID_FRAME;
	}

	// 판단 3. 본문이 덜 도착하면 읽기 위치를 그대로 두고 다음 수신을 기다린다.
	if (remainingSize < header.iTotalSize)
	{
		return PACKET_PARSE_RESULT::NEED_MORE_DATA;
	}

	const size_t payloadSize = header.iTotalSize - PACKET_HEADER_BYTES;

	// 헤더 뒤의 본문만 복사한다. 이후 버퍼를 정리해도 반환한 프레임은 유효하다.
	const auto payload = unreadBytes.subspan(PACKET_HEADER_BYTES, payloadSize);

	PACKET_FRAME decoded{};
	decoded.ePacketType = header.ePacketType;
	decoded.Payload.assign(payload.begin(), payload.end());

	frame = move(decoded);

	// 현재 프레임만 소비한다. 뒤에 붙은 바이트는 다음 Try_Pop이 검사한다.
	m_iReadOffset += header.iTotalSize;

	// 판단 4. 완료된 프레임 뒤에 바이트가 없으면 읽기 위치를 0으로 되돌린다. 다음 프레임의 일부가 붙어 있으면 그대로 남긴다.
	if (m_iReadOffset == m_Buffer.size())
	{
		Reset();
	}

	return PACKET_PARSE_RESULT::FRAME_READY;
}

void CPacketStreamParser::Reset()
{
	m_Buffer.clear();
	m_iReadOffset = 0;
}

size_t CPacketStreamParser::Get_BufferedByteCount() const
{
	// 판단 1. 읽기 위치가 버퍼 밖이면 부호 없는 길이 뺄셈이 아주 큰 값으로 바뀐다. 읽을 수 있는 바이트를 0으로 제한한다.
	if (m_iReadOffset > m_Buffer.size())
	{
		return 0;
	}

	return m_Buffer.size() - m_iReadOffset;
}

void CPacketStreamParser::Compact()
{
	// 판단 1. 앞에서 소비한 바이트가 없으면 다음 조각을 붙일 자리가 이미 연속되어 있으므로 버퍼를 움직이지 않는다.
	if (0 == m_iReadOffset)
	{
		return;
	}

	// 판단 2. 소비 위치가 끝에 닿았거나 넘었으면 보관할 꼬리가 없다. 전체 버퍼와 읽기 위치를 함께 초기화한다.
	if (m_iReadOffset >= m_Buffer.size())
	{
		Reset();
		return;
	}

	// 미소비 영역의 순서는 유지하며, 반복자 이동에는 부호가 있는 차이 타입을 사용한다.
	m_Buffer.erase(m_Buffer.begin(), m_Buffer.begin() + static_cast<ptrdiff_t>(m_iReadOffset));

	m_iReadOffset = 0;
}

NS_END
