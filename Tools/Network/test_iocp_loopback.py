"""제품 Server.exe에서 TCP 입장과 UDP 순번을 확인한다. 창과 기존 플레이 데이터는 사용하지 않는다."""
import argparse
from contextlib import ExitStack
import os
from pathlib import Path
import re
import shutil
import socket
import struct
import subprocess
import tempfile
import time

from test_iocp_udp_probe import verify as verify_udp_listener


ROOT = Path(__file__).resolve().parents[2]
LOOPBACK = "127.0.0.1"


def receive_exact(peer, size):
    received = bytearray()
    while len(received) < size:
        part = peer.recv(size - len(received))
        if not part:
            raise RuntimeError("TCP 응답이 완성되기 전에 연결이 끝났습니다.")
        received.extend(part)
    return received


def enter_world(peer, nickname, version):
    # Shared의 U32 길이 + U16 타입과 작은 바이트 우선 규약을 사용한다.
    name = nickname.encode("utf-8")
    payload = struct.pack("<HHBH", version, 4, 0, len(name)) + name + struct.pack("<BH", 1, 0)
    frame = struct.pack("<IH", 6 + len(payload), 1) + payload
    peer.sendall(frame[:3])
    peer.sendall(frame[3:])
    size, packet_type = struct.unpack("<IH", receive_exact(peer, 6))
    if not 6 <= size <= 1024 * 1024:
        raise AssertionError(("TCP frame length", size))
    body = receive_exact(peer, size - 6)
    if packet_type != 2 or struct.unpack_from("<HH", body) != (version, 4):
        raise AssertionError(("ENTER_ACCEPTED", packet_type, body[:12]))


def ping_udp(peer, port, sequence):
    request = struct.pack("!4sBBHI", b"LAUP", 1, 1, 0, sequence)
    peer.sendto(request, (LOOPBACK, port))
    ack, address = peer.recvfrom(64)
    if address != (LOOPBACK, port) or ack != request[:5] + b"\x02" + request[6:]:
        raise AssertionError(("UDP 응답", address, ack))


def check_startup_failures(exe, data_root, work):
    """인자 거절과 bind 실패가 다른 실행의 게임 파일·포트 소유권에 영향을 주지 않는지 본다."""
    env = dict(os.environ, LOSTARK_SERVER_DATA_ROOT=str(data_root))
    flags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
    for invalid in (
        ["--transport", "other"],
        ["--transport", "iocp", "--transport", "select"],
        ["--udp-port", "0"],
        ["--transport", "iocp", "--udp-port", "65536"],
        ["--transport", "iocp", "--udp-port", "0", "--udp-port", "0"],
    ):
        result = subprocess.run([exe, *invalid], cwd=work, env=env, capture_output=True,
                                creationflags=flags, timeout=10)
        if result.returncode != 2:
            raise AssertionError(("명령행 오류", invalid, result.returncode))

    with socket.socket() as occupied_tcp, socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
        occupied_tcp.bind((LOOPBACK, 0))
        occupied_tcp.listen()
        udp.bind((LOOPBACK, 0))
        tcp_port = occupied_tcp.getsockname()[1]
        udp_port = udp.getsockname()[1]
        args = [exe, "--bind-address", LOOPBACK, "--port", str(tcp_port),
                "--transport", "iocp", "--udp-port", str(udp_port), "--smoke-timeout-ms", "100"]
        # UDP bind에서 먼저 실패한다. UDP를 비우고 다시 시작하면 이번에는 TCP bind에서 실패한다.
        for label in (b"UDP listener failed", b"Failed to open TCP listener"):
            result = subprocess.run(args, cwd=work, env=env, capture_output=True,
                                    creationflags=flags, timeout=120)
            if result.returncode != 1 or label not in result.stderr:
                raise AssertionError((label, result.returncode, result.stderr[-500:]))
            metrics = re.search(rb"iocp_shutdown posted=(\d+) completed=(\d+) pending=(\d+)", result.stdout)
            if not metrics or metrics[1] != metrics[2] or int(metrics[3]) != 0:
                raise AssertionError(("부분 초기화의 종료", result.stdout[-500:]))
            if label.startswith(b"UDP"):
                udp.close()
            elif int(metrics[1]) == 0:
                raise AssertionError("TCP bind 실패 시 기존 UDP 수신 작업의 회수가 필요합니다.")
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as reopened:
            reopened.bind((LOOPBACK, udp_port))
    print("PASS 5 invalid options, UDP/TCP bind failures, canceled UDP receive and port release")


def run_server(exe, data_root, work, mode, tcp_port, udp_port, version):
    args = [str(exe), "--bind-address", LOOPBACK, "--port", str(tcp_port),
            "--headless", "--smoke-timeout-ms", "3000"]
    if mode == "iocp":
        args += ["--transport", mode]
        if udp_port is not None:
            args += ["--udp-port", str(udp_port)]
    output = work / f"{mode}-{udp_port}.log"
    env = dict(os.environ, LOSTARK_SERVER_DATA_ROOT=str(data_root))
    with output.open("wb") as log:
        process = subprocess.Popen(args, cwd=work, env=env, stdout=log, stderr=subprocess.STDOUT,
                                   creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        try:
            # 게시된 전체 게임 데이터를 읽는 시간은 디스크와 동시 빌드 부하에 따라 달라진다.
            deadline = time.monotonic() + 120
            while time.monotonic() < deadline:
                if process.poll() is not None:
                    raise RuntimeError(output.read_text(encoding="utf-8", errors="replace")[-2200:])
                if mode == "iocp":
                    ready = re.search(rb"transport=iocp tcp_port=(\d+) udp_port=(\d+) workers=(\d+)", output.read_bytes())
                    if ready:
                        assert int(ready[1]) == tcp_port and int(ready[3]) > 0
                        bound_udp = int(ready[2])
                        if udp_port is None and bound_udp != tcp_port:
                            raise AssertionError(("기본 UDP 포트", tcp_port, bound_udp))
                        udp_port = bound_udp
                        break
                else:
                    try:
                        with socket.create_connection((LOOPBACK,tcp_port),.15):
                            break
                    except OSError:
                        pass
                time.sleep(.025)
            else:
                tail = output.read_text(encoding="utf-8", errors="replace")[-2200:]
                raise TimeoutError(f"{mode} 서버 시작 대기 120초 초과\n{tail}")
            with ExitStack() as sockets:
                for name in ("IocpOne", "IocpTwo"):
                    peer = sockets.enter_context(socket.create_connection((LOOPBACK,tcp_port),2.0))
                    enter_world(peer,name,version)
                if mode == "iocp":
                    verify_udp_listener(udp_port)
                    for seq in (17, 241):
                        peer = sockets.enter_context(socket.socket(socket.AF_INET,socket.SOCK_DGRAM))
                        peer.settimeout(1.0)
                        # 소유한 루프백 리스너가 비어 있는 진단 메시지를 건너뛰고 다음 정상 순번에 응답한다.
                        peer.sendto(b"", (LOOPBACK,udp_port))
                        ping_udp(peer,udp_port,seq)
                with socket.create_connection((LOOPBACK,tcp_port),2) as partial:
                    partial.sendall(b"\x0e\x00")
                # 연결이 남아 있을 때 종료해야 취소되는 수신 작업의 수명도 검증할 수 있다.
                if process.wait(timeout=15) != 0:
                    raise RuntimeError(output.read_text(encoding="utf-8",errors="replace")[-1600:])
                if mode == "iocp":
                    metrics = re.search(rb"iocp_shutdown posted=(\d+) completed=(\d+) pending=(\d+)", output.read_bytes())
                    assert metrics and metrics[1] == metrics[2] and int(metrics[1]) > 0 and int(metrics[3]) == 0
                    print(f"IOCP completions {int(metrics[2])}/{int(metrics[1])}, pending 0")
            print(f"{mode} TCP {tcp_port}: 2 ENTER_ACCEPTED, clean shutdown",end="")
            print(f", UDP {udp_port}: 2 separate endpoints" if mode=="iocp" else "")
            return udp_port
        finally:
            if process.poll() is None:
                process.kill()
                process.wait(timeout=5)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--configuration", choices=["Debug","Release"],default="Debug")
    args = parser.parse_args()
    exe = ROOT/"Server/Bin"/args.configuration/"Server.exe"
    header = (ROOT/"Shared/Public/Network/PacketType.h").read_text(encoding="utf-8-sig")
    version = int(re.search(r"NETWORK_PROTOCOL_VERSION\s*=\s*(\d+)",header)[1])
    assert exe.is_file()
    with socket.socket() as reservation:
        reservation.bind((LOOPBACK,0))
        port = reservation.getsockname()[1]
    with tempfile.TemporaryDirectory(prefix="lostark-iocp-") as folder:
        work = Path(folder).resolve()
        assert work.parent == Path(tempfile.gettempdir()).resolve()
        data = work/"DataFiles"
        shutil.copytree(ROOT/"Server/Bin/DataFiles",data)
        run_server(exe,data,work,"select",port,0,version)
        actual_udp = run_server(exe,data,work,"iocp",port,0,version)
        run_server(exe,data,work,"iocp",port,actual_udp,version)
        if args.configuration == "Release":
            run_server(exe,data,work,"iocp",port,None,version)
            check_startup_failures(exe,data,work)
    print("PASS TCP select, TCP/UDP IOCP, shutdown and rebind")


if __name__ == "__main__":
    main()
