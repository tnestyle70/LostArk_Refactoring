#pragma once

#include "Shared_Defines.h"

NS_BEGIN(LostArk::Shared)

// 송신할 메시지마다 별도 Writer가 직렬화한 바이트를 소유한다. 할당 예외는 호출자에게 전파한다.
class CPacketWriter final
{
public:
	// 정수는 낮은 바이트부터 기록한다. U64는 보스 HP와 피해량의 상위 32비트까지 보존한다.
	void Write_U8(uint8_t value);
	void Write_U16(uint16_t value);
	void Write_U32(uint32_t value);
	void Write_U64(uint64_t value);

	// 위치와 회전 등의 float 값은 비트열을 보존해 전송한다.
	void Write_F32(float value);

	// 길이 없이 바이트만 복사한다. 입력은 이 Writer의 저장 공간과 겹치지 않아야 한다.
	void Write_Bytes(span<const uint8_t> bytes);

	// 길이를 U16과 필드별 한도로 검사한 뒤 길이와 본문을 붙인다. 실패하면 앞서 기록한 내용은 유지한다.
	// 입력 문자열이 기록 중 재할당될 수 있는 이 Writer의 버퍼를 참조하지 않도록 한다.
	bool Write_String(string_view value, size_t maxByteLength);

	// 반환된 참조는 Writer가 살아 있는 동안만 유효하다. 추가 기록 시 내부 데이터 주소는 바뀔 수 있다.
	const vector<uint8_t>& Get_Buffer() const
	{
		return m_Buffer;
	}

private:
	// 패킷 전체의 크기 제한은 헤더를 붙이는 Build_Packet_Frame에서 검사한다.
	// 기록한 순서대로 붙은 연속 바이트가 프레임의 본문이 된다. 필드 쓰기가 실패한 지점을 조사하려면 앞서 성공한 필드까지의 길이를 기준으로 본다.
	vector<uint8_t> m_Buffer;
};

NS_END
