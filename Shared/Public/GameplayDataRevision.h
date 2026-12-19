#pragma once

#include "Shared_Defines.h"

NS_BEGIN(LostArk::Shared)

class CPacketReader;
class CPacketWriter;

// 게시 도구와 로더가 합의한 bootstrap 파일 형식이다. 행의 구조나 해석을 바꾸면 양쪽 버전을 함께 갱신한다.
inline constexpr uint32_t GAMEPLAY_BOOTSTRAP_FORMAT_VERSION = 38u;
inline constexpr uint32_t GAMEPLAY_BOOTSTRAP_MAX_ROWS = 131072u;
inline constexpr uint32_t GAMEPLAY_BOOTSTRAP_MAX_BYTES = 67108864u;

// 같은 SHA-256 값을 패킷에는 32바이트로, 게시 문서에는 64자리 16진수로 기록한다.
inline constexpr size_t GAMEPLAY_DATA_REVISION_BYTES = 32u;
inline constexpr size_t GAMEPLAY_DATA_REVISION_HEX_BYTES = GAMEPLAY_DATA_REVISION_BYTES * 2u;

// Client와 Server가 어느 게시 데이터를 사용하는지 비교할 때 전달하는 값이다.
struct GameplayDataRevision final
{
	// 전부 0이면 식별값이 아직 없다. 파일 내용의 SHA-256 계산은 호출자가 맡는다.
	bool Is_Valid() const noexcept;
	array<uint8_t, GAMEPLAY_DATA_REVISION_BYTES> Bytes{};
	friend bool operator==(const GameplayDataRevision&, const GameplayDataRevision&) = default;
};

// 문서와 로그. 파싱은 64자리 16진수의 대소문자를 허용하며 실패하면 기존 revision을 보존한다.
bool Try_Parse_GameplayDataRevision(string_view hex, GameplayDataRevision& revision) noexcept;
// 유효한 값은 소문자 64자리로, 비어 있는 값은 빈 문자열로 돌려준다.
string Format_GameplayDataRevision(const GameplayDataRevision& revision);

// 패킷. 유효한 식별값만 길이 필드 없이 32바이트로 쓴다.
bool Write_GameplayDataRevision(CPacketWriter& writer, const GameplayDataRevision& revision);
// 읽기가 실패하면 기존 revision을 보존한다. reader는 실패 전까지 읽은 위치에 남는다.
bool Read_GameplayDataRevision(CPacketReader& reader, GameplayDataRevision& revision);

NS_END
