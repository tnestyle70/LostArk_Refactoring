#pragma once

#include "Shared_Defines.h"

NS_BEGIN(LostArk::Shared)

// 수신한 본문을 앞에서부터 읽는다. 각 메시지의 Read_Message가 자기 Reader의 읽기 위치를 진행시킨다.
class CPacketReader final
{
public:
	// 원본 버퍼를 차용하므로 읽는 동안 원본을 해제하거나 재할당하지 않는다.
	explicit CPacketReader(span<const uint8_t> buffer);

public:
	// 수치는 낮은 바이트부터 읽는다. 필요한 바이트가 모자라면 출력값과 읽기 위치를 보존한다.
	bool Read_U8(uint8_t& value);
	bool Read_U16(uint16_t& value);
	bool Read_U32(uint32_t& value);
	bool Read_U64(uint64_t& value);

	// F32는 비트열 그대로 복원한다. 좌표 범위와 유한성은 메시지별로 검증한다.
	bool Read_F32(float& value);

	// U16 길이와 본문을 읽는다. 본문 검사 실패 시 출력 문자열은 보존하지만 길이 필드는 이미 소비했다.
	bool Read_String(string& value, size_t maxByteLength);

	// 상위 수신자가 메시지 해석 후 남은 바이트를 확인한다.
	size_t Get_RemainingSize() const;

private:
	// 현재 위치부터 요청한 바이트 수를 읽을 수 있는지 확인한다.
	bool Can_Read(size_t byteCount) const;

private:
	// 수신 프레임이 버퍼를 소유한다. m_iOffset은 다음에 읽을 바이트의 위치다.
	span<const uint8_t> m_Buffer;
	size_t m_iOffset = {};

};

NS_END
