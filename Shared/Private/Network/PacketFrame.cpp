#include "Network/PacketFrame.h"
#include "Network/PacketReader.h"
#include "Network/PacketWriter.h"

NS_BEGIN(LostArk::Shared)

// 메시지별 Write_Message가 만든 본문에 고정 길이 헤더를 붙인다. 실제 전송은 호출자가 담당한다.
bool Build_Packet_Frame(PACKET_TYPE packetType, span<const uint8_t> payload, vector<uint8_t>& frameBytes)
{
	// 판단 1. 등록한 패킷 종류만 상대가 같은 본문으로 해석할 수 있다. 번호가 낯설면 전송 버퍼를 교체하기 전에 거절한다.
	if (!Is_Known_Packet_Type(packetType))
	{
		return false;
	}

	// 헤더까지 합한 크기가 제한을 넘지 않도록 더하기 전에 본문의 상한을 검사한다.
	const size_t maxPayloadSize = MAX_PACKET_BYTES - PACKET_HEADER_BYTES;

	// 판단 2. 본문 길이에 고정 헤더를 더한 값이 프레임 상한 안에 들어야 송신 길이를 기록할 수 있다. 초과하면 기존 출력을 유지한다.
	if (payload.size() > maxPayloadSize)
	{
		return false;
	}

	const uint32_t totalSize = static_cast<uint32_t>(PACKET_HEADER_BYTES + payload.size());
	CPacketWriter writer;

	// 구조체 패딩과 무관하게 전체 길이 4바이트와 타입 2바이트를 이 순서로 쓴다.
	writer.Write_U32(totalSize);
	writer.Write_U16(static_cast<uint16_t>(packetType));
	writer.Write_Bytes(payload);

	// 완성한 프레임으로 한 번만 교체해 유효하지 않은 입력이 기존 출력을 덮지 않게 한다.
	frameBytes = writer.Get_Buffer();

	return true;
}

// 수신 버퍼의 앞 6바이트만 해석한다. 헤더 뒤 본문까지 도착했는지는 Try_Pop에서 확인한다.
bool Read_Packet_Header(span<const uint8_t> bytes, PACKET_HEADER& header)
{
	// 판단 1. 4바이트 길이와 2바이트 종류를 모두 읽을 수 있을 때만 헤더 해석을 시작한다.
	if (bytes.size() < PACKET_HEADER_BYTES)
	{
		return false;
	}

	CPacketReader reader{bytes};

	uint32_t totalSize = {};
	uint16_t rawPacketType = {};

	// 판단 2. 길이 필드를 끝까지 읽지 못하면 다음 프레임의 경계를 계산할 수 없다. 호출자의 기존 헤더를 유지한다.
	if (!reader.Read_U32(totalSize))
	{
		return false;
	}

	// 판단 3. 종류 필드까지 확보하지 못하면 본문을 맡길 해석기를 고를 수 없으므로 지역 값만 버린다.
	if (!reader.Read_U16(rawPacketType))
	{
		return false;
	}

	const PACKET_TYPE packetType = static_cast<PACKET_TYPE>(rawPacketType);

	// 판단 4. 두 바이트를 읽었어도 등록되지 않은 종류면 라우팅에 사용할 헤더로 넘기지 않는다.
	if (!Is_Known_Packet_Type(packetType))
	{
		return false;
	}

	// 판단 5. 선언한 전체 길이가 헤더 자체보다 작으면 본문 시작점보다 끝점이 앞서므로 프레임을 거절한다.
	if (totalSize < PACKET_HEADER_BYTES)
	{
		return false;
	}

	// 판단 6. 허용 크기를 넘은 프레임은 수신 버퍼에 본문이 다 모일 때까지 기다리지 않도록 헤더 단계에서 거절한다.
	if (totalSize > MAX_PACKET_BYTES)
	{
		return false;
	}

	// 길이와 타입이 모두 유효할 때만 호출자의 헤더를 교체한다.
	PACKET_HEADER decoded{};
	decoded.iTotalSize = totalSize;
	decoded.ePacketType = packetType;

	header = decoded;

	return true;
}

NS_END
