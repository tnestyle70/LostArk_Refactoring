#pragma once

#include "Shared_Defines.h"
#include "Network/PacketFrame.h"

NS_BEGIN(LostArk::Shared)

// 한 번의 수신에 프레임 일부 또는 여러 개가 올 수 있다. 잘못된 헤더는 누적 데이터를 비우고 수신 루프에 알린다.
enum class PACKET_PARSE_RESULT
{
	NEED_MORE_DATA,
	FRAME_READY,
	INVALID_FRAME
};

// Client와 Server의 수신 루프가 연결마다 하나씩 소유하며, 같은 연결의 입력은 순서대로 처리한다.
class CPacketStreamParser final
{
public:
	// 미소비 데이터와 새 입력의 합이 상한을 넘으면 기존 미소비 데이터만 유지한다.
	bool Append(span<const uint8_t> bytes);

	// 완성된 프레임을 하나만 꺼낸다. 미완성 또는 잘못된 입력은 호출자의 frame을 변경하지 않는다.
	PACKET_PARSE_RESULT Try_Pop(PACKET_FRAME& frame);

	// 연결을 닫거나 잘못된 헤더를 발견하면 누적 바이트와 읽기 위치를 초기화한다.
	void Reset();

	// 프레임으로 꺼내지 않은 바이트 수다.
	size_t Get_BufferedByteCount() const;

private:
	// 새 입력을 붙이기 전에 이미 소비한 앞부분만 버린다.
	void Compact();

private:
	// 다음 헤더는 m_iReadOffset에서 시작한다. 뒤에 남은 바이트는 다음 수신까지 보존한다.
	// 여러 번 받은 TCP 조각을 연속된 한 구간으로 읽기 위해 소유한다. 프레임이 나오지 않을 때에는 size에서 읽기 위치를 뺀 값과 헤더의 전체 길이를 비교한다.
	vector<uint8_t> m_Buffer;
	size_t m_iReadOffset = {};
};

NS_END
