"""실행 중인 LostArk --transport iocp 서버의 로컬 UDP 진단 포트를 검사한다."""
import argparse
import socket
import struct


def request(sequence):
    return struct.pack("!4sBBHI", b"LAUP", 1, 1, 0, sequence)


def roundtrip(client, sequence):
    query = request(sequence)
    client.send(query)
    received = client.recv(64)
    expected = struct.pack("!4sBBHI", b"LAUP", 1, 2, 0, sequence)
    if received != expected:
        raise RuntimeError(f"UDP 응답/순번 불일치: {received!r}")


def verify(port):
    endpoint = ("127.0.0.1", port)
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as first, \
         socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as second:
        first.connect(endpoint)
        second.connect(endpoint)
        first.settimeout(2)
        second.settimeout(2)
        roundtrip(first, 0)
        # 길이·버전·종류·예약 값이 틀리면 그 요청은 무시하고 다음 수신을 이어야 한다.
        for ignored in (b"", b"x" * 4096, request(3)[:-1], b"LANO"+request(3)[4:],
                        b"LAUP\x02"+request(3)[5:], b"LAUP\x01\x02"+request(3)[6:],
                        b"LAUP\x01\x01\x00\x01"+request(3)[8:]):
            first.send(ignored)
        # 다른 소스 포트의 응답을 뒤바꾸지 않는지 먼저 두 번째 참가자, 이어 첫 참가자로 검사한다.
        roundtrip(second, 0x11223344)
        roundtrip(first, 0xFFFFFFFF)
        first.settimeout(.15)
        try:
            extra = first.recv(64)
        except socket.timeout:
            return
        raise RuntimeError(f"잘못된 요청에 잉여 응답이 왔습니다: {extra!r}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", type=int, help="서버가 출력한 실제 UDP 포트")
    options = parser.parse_args()
    verify(options.port)
    print("PASS UDP IOCP loopback: two peers, big-endian sequence, ignored datagrams, receive recovery")
