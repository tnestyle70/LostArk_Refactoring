#pragma once

#include "Shared_Defines.h"
#include "Network/PacketType.h"

NS_BEGIN(LostArk::Shared)

// TCP 바이트 스트림에서 [U32 전체 길이][U16 타입]을 읽은 결과다. 전체 길이에는 6바이트 헤더와 본문이 모두 포함된다.
struct PACKET_HEADER
{
	uint32_t iTotalSize = {};
	PACKET_TYPE ePacketType = PACKET_TYPE::INVALID;
};

// CPacketStreamParser::Try_Pop이 분리한 패킷 하나다. Payload가 본문을 소유하므로 파서의 수신 버퍼를 정리한 뒤에도 유효하다.
struct PACKET_FRAME
{
	PACKET_TYPE ePacketType = PACKET_TYPE::INVALID;
	vector<uint8_t> Payload;
};

// 송신할 payload를 호출 동안 차용해 헤더와 함께 frameBytes에 복사한다. 타입이나 크기가 잘못되면 기존 출력을 보존한다.
bool Build_Packet_Frame(PACKET_TYPE packetType, span<const uint8_t> payload, vector<uint8_t>& frameBytes);

// 헤더의 길이와 타입을 검사한다. 실패하면 header를 보존하며, 본문 전체의 도착 여부는 Try_Pop이 확인한다.
bool Read_Packet_Header(span<const uint8_t> bytes, PACKET_HEADER& header);

NS_END
