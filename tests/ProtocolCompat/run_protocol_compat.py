#!/usr/bin/env python3
"""Live multi-version Minecraft protocol compatibility suite for Cuberite.

Zero external dependencies (Python 3 stdlib only). Boots a temporary Cuberite
server instance and verifies real wire-protocol compatibility across 5 landmark
protocol versions spanning all supported eras:
  - 1.8.9  (v47)
  - 1.9.4  (v110)
  - 1.12.2 (v340)
  - 1.13.2 (v404)
  - 1.14.4 (v498)

Scenarios verified:
  1. Status handshake + strict JSON MOTD / protocol version / ping echo (all 5 versions)
  2. Login -> SetCompression -> LoginSuccess -> JoinGame + real ChunkData wire decoding
  3. Gameplay packet compatibility (KeepAlive, PlayerPosLook, Chat, SlotSelect,
     ConfirmTransaction, and 1.13/1.14 unimplemented vanilla IDs: zero unexpected kicks!)
  4. Simultaneous cross-version 2-client session (1.8.9 + 1.14.4 in same world)
  5. Negative security checks (Handshake nextState=3 rejected, NaN PlayerPosLook kicked)
"""

import argparse
import json
import os
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
import zlib
from pathlib import Path


def encode_varint(value: int) -> bytes:
    value &= 0xFFFFFFFF
    out = bytearray()
    while True:
        b = value & 0x7F
        value >>= 7
        if value:
            out.append(b | 0x80)
        else:
            out.append(b)
            return bytes(out)


def decode_varint(buf: bytes, pos: int = 0):
    val = 0
    shift = 0
    while True:
        if pos >= len(buf) or shift >= 35:
            return None, pos
        b = buf[pos]
        pos += 1
        val |= (b & 0x7F) << shift
        if (b & 0x80) == 0:
            return val, pos
        shift += 7


def encode_string(text: str) -> bytes:
    raw = text.encode("utf-8")
    return encode_varint(len(raw)) + raw


def decode_string(buf: bytes, pos: int):
    length, pos = decode_varint(buf, pos)
    if length is None or pos + length > len(buf):
        return None, pos
    return buf[pos : pos + length].decode("utf-8", errors="strict"), pos + length


def frame_packet(packet_id: int, payload: bytes = b"", compressed: bool = False) -> bytes:
    inner = encode_varint(packet_id) + payload
    if not compressed:
        return encode_varint(len(inner)) + inner
    # Threshold-aware: send uncompressed (DataLength = 0) when small, zlib when >= 256 bytes
    if len(inner) >= 256:
        z = zlib.compress(inner)
        body = encode_varint(len(inner)) + z
    else:
        body = b"\x00" + inner
    return encode_varint(len(body)) + body


class McClient:
    def __init__(self, host: str, port: int, timeout: float = 4.0):
        self.sock = socket.create_connection((host, port), timeout=timeout)
        self.sock.settimeout(timeout)
        self.buf = bytearray()
        self.compressed = False

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass

    def send_packet(self, packet_id: int, payload: bytes = b""):
        self.sock.sendall(frame_packet(packet_id, payload, self.compressed))

    def recv_packet(self, timeout: float = 3.0):
        deadline = time.monotonic() + timeout
        while True:
            pkt_len, pos = decode_varint(self.buf, 0)
            if pkt_len is not None and len(self.buf) >= pos + pkt_len:
                raw = bytes(self.buf[pos : pos + pkt_len])
                del self.buf[: pos + pkt_len]
                if not self.compressed:
                    pkt_id, p = decode_varint(raw, 0)
                    assert pkt_id is not None, "Invalid uncompressed packet ID"
                    return pkt_id, raw[p:]
                uncomp_len, p = decode_varint(raw, 0)
                assert uncomp_len is not None, "Invalid compressed DataLength"
                if uncomp_len == 0:
                    inner = raw[p:]
                else:
                    inner = zlib.decompress(raw[p:])
                    assert len(inner) == uncomp_len, (
                        f"Decompressed size mismatch: got {len(inner)}, expected {uncomp_len}"
                    )
                pkt_id, q = decode_varint(inner, 0)
                assert pkt_id is not None, "Invalid compressed packet ID"
                return pkt_id, inner[q:]
            rem = deadline - time.monotonic()
            if rem <= 0:
                raise TimeoutError("Timed out waiting for Minecraft packet")
            self.sock.settimeout(rem)
            chunk = self.sock.recv(65536)
            if not chunk:
                raise EOFError("Server closed connection")
            self.buf.extend(chunk)


VERSIONS = [
    {
        "name": "1.8.9",
        "proto": 47,
        "c2s_keepalive": 0x00,
        "s2c_keepalive": 0x00,
        "ka_int64": False,
        "c2s_chat": 0x01,
        "c2s_poslook": 0x06,
        "c2s_slot": 0x09,
        "c2s_confirm_tx": 0x0F,
        "s2c_join": 0x01,
        "s2c_chunk": 0x21,
        "s2c_disconnect": 0x40,
        "extra_unimpl": [],
    },
    {
        "name": "1.9.4",
        "proto": 110,
        "c2s_keepalive": 0x0B,
        "s2c_keepalive": 0x1F,
        "ka_int64": False,
        "c2s_chat": 0x02,
        "c2s_poslook": 0x0D,
        "c2s_slot": 0x17,
        "c2s_confirm_tx": 0x05,
        "s2c_join": 0x23,
        "s2c_chunk": 0x20,
        "s2c_disconnect": 0x1A,
        "extra_unimpl": [],
    },
    {
        "name": "1.12.2",
        "proto": 340,
        "c2s_keepalive": 0x0B,
        "s2c_keepalive": 0x1F,
        "ka_int64": True,
        "c2s_chat": 0x02,
        "c2s_poslook": 0x0E,
        "c2s_slot": 0x1A,
        "c2s_confirm_tx": 0x05,
        "s2c_join": 0x23,
        "s2c_chunk": 0x20,
        "s2c_disconnect": 0x1A,
        "extra_unimpl": [],
    },
    {
        "name": "1.13.2",
        "proto": 404,
        "c2s_keepalive": 0x0E,
        "s2c_keepalive": 0x21,
        "ka_int64": True,
        "c2s_chat": 0x02,
        "c2s_poslook": 0x11,
        "c2s_slot": 0x21,
        "c2s_confirm_tx": 0x06,
        "s2c_join": 0x25,
        "s2c_chunk": 0x22,
        "s2c_disconnect": 0x1B,
        "extra_unimpl": [(0x1F, encode_varint(0))],  # Select Trade
    },
    {
        "name": "1.14.4",
        "proto": 498,
        "c2s_keepalive": 0x0F,
        "s2c_keepalive": 0x20,
        "ka_int64": True,
        "c2s_chat": 0x03,
        "c2s_poslook": 0x12,
        "c2s_slot": 0x23,
        "c2s_confirm_tx": 0x07,
        "s2c_join": 0x25,
        "s2c_chunk": 0x21,
        "s2c_disconnect": 0x1A,
        "extra_unimpl": [
            (0x17, encode_varint(0)),  # Pick Item
            (0x21, encode_varint(0)),  # Select Trade
        ],
    },
]


def verify_status(port: int, spec: dict):
    c = McClient("127.0.0.1", port)
    try:
        hs = encode_varint(spec["proto"]) + encode_string("127.0.0.1") + struct.pack(">H", port) + encode_varint(1)
        c.send_packet(0x00, hs)
        c.send_packet(0x00, b"")
        pkt_id, payload = c.recv_packet()
        assert pkt_id == 0x00, f"{spec['name']}: expected StatusResponse 0x00, got 0x{pkt_id:02x}"
        json_text, end = decode_string(payload, 0)
        assert json_text is not None and end == len(payload), f"{spec['name']}: trailing bytes in StatusResponse"
        obj = json.loads(json_text)
        assert "version" in obj and "players" in obj and "description" in obj, f"{spec['name']}: missing MOTD fields"
        assert obj["version"]["protocol"] == spec["proto"], (
            f"{spec['name']}: expected protocol {spec['proto']}, got {obj['version']['protocol']}"
        )
        # Ping / Pong echo:
        nonce = 0x1122334455667788
        c.send_packet(0x01, struct.pack(">q", nonce))
        pong_id, pong_payload = c.recv_packet()
        assert pong_id == 0x01 and pong_payload == struct.pack(">q", nonce), f"{spec['name']}: Ping echo mismatch"
    finally:
        c.close()


def login_client(port: int, spec: dict, username: str) -> McClient:
    c = McClient("127.0.0.1", port)
    hs = encode_varint(spec["proto"]) + encode_string("127.0.0.1") + struct.pack(">H", port) + encode_varint(2)
    c.send_packet(0x00, hs)
    c.send_packet(0x00, encode_string(username))

    # Login state: expect SetCompression (0x03) and LoginSuccess (0x02)
    logged_in = False
    for _ in range(10):
        pkt_id, payload = c.recv_packet(timeout=4.0)
        if pkt_id == 0x03:
            threshold, _ = decode_varint(payload, 0)
            assert threshold is not None
            c.compressed = threshold >= 0
        elif pkt_id == 0x02:
            uuid_str, p = decode_string(payload, 0)
            name_str, q = decode_string(payload, p)
            assert uuid_str and name_str == username and q == len(payload), (
                f"{spec['name']}: malformed LoginSuccess"
            )
            logged_in = True
            break
        elif pkt_id == 0x00:
            raise AssertionError(f"{spec['name']}: Login disconnected: {payload!r}")
    assert logged_in, f"{spec['name']}: never received LoginSuccess"
    return c


def verify_chunk_header(spec: dict, payload: bytes):
    assert len(payload) >= 12, f"{spec['name']}: truncated ChunkData ({len(payload)} bytes)"
    cx, cz, ground_up = struct.unpack(">iiB", payload[:9])
    assert ground_up == 1, f"{spec['name']}: expected GroundUp=1, got {ground_up}"
    if spec["proto"] == 47:
        mask = struct.unpack(">H", payload[9:11])[0]
        data_len, pos = decode_varint(payload, 11)
        assert data_len is not None and pos + data_len == len(payload), (
            f"{spec['name']}: ChunkData length mismatch ({pos}+{data_len} != {len(payload)})"
        )
    elif spec["proto"] >= 477:
        mask, pos = decode_varint(payload, 9)
        assert mask is not None
        # Heightmaps NBT root compound starts with TAG_Compound (0x0A):
        assert payload[pos] == 0x0A, f"{spec['name']}: invalid 1.14 Heightmaps NBT"
    else:
        mask, pos = decode_varint(payload, 9)
        data_len, pos = decode_varint(payload, pos)
        assert mask is not None and data_len is not None and pos + data_len <= len(payload), (
            f"{spec['name']}: ChunkData length overflow"
        )


def verify_play_session(port: int, spec: dict, username: str):
    c = login_client(port, spec, username)
    try:
        saw_join = False
        chunks_seen = 0
        deadline = time.monotonic() + 5.0
        while time.monotonic() < deadline and (not saw_join or chunks_seen < 2):
            pkt_id, payload = c.recv_packet(timeout=3.0)
            if pkt_id == spec["s2c_disconnect"]:
                raise AssertionError(f"{spec['name']}: unexpected Disconnect during join: {payload!r}")
            if pkt_id == spec["s2c_join"]:
                saw_join = True
            elif pkt_id == spec["s2c_chunk"]:
                verify_chunk_header(spec, payload)
                chunks_seen += 1
        assert saw_join, f"{spec['name']}: never received JoinGame"
        assert chunks_seen >= 1, f"{spec['name']}: never received ChunkData"

        # Send valid gameplay packets and assert zero disconnects:
        c.send_packet(spec["c2s_slot"], struct.pack(">h", 2))
        c.send_packet(spec["c2s_poslook"], struct.pack(">dddffB", 0.5, 70.0, 0.5, 90.0, 10.0, 1))
        c.send_packet(spec["c2s_confirm_tx"], struct.pack(">bhB", 0, 1, 1))
        c.send_packet(spec["c2s_chat"], encode_string(f"hello from {spec['name']}"))
        for extra_id, extra_payload in spec["extra_unimpl"]:
            c.send_packet(extra_id, extra_payload)

        # Drain incoming packets briefly and confirm no Disconnect is sent:
        drain_until = time.monotonic() + 0.6
        while time.monotonic() < drain_until:
            try:
                pkt_id, payload = c.recv_packet(timeout=0.2)
                if pkt_id == spec["s2c_disconnect"]:
                    raise AssertionError(f"{spec['name']}: kicked after valid gameplay packets: {payload!r}")
                if pkt_id == spec["s2c_keepalive"]:
                    c.send_packet(spec["c2s_keepalive"], payload)
            except TimeoutError:
                break
    finally:
        c.close()


def verify_cross_version_pair(port: int):
    c_old = login_client(port, VERSIONS[0], "Compat18")
    c_new = login_client(port, VERSIONS[-1], "Compat114")
    try:
        for client, spec in ((c_old, VERSIONS[0]), (c_new, VERSIONS[-1])):
            saw_join = False
            deadline = time.monotonic() + 4.0
            while time.monotonic() < deadline and not saw_join:
                pkt_id, payload = client.recv_packet(timeout=2.0)
                if pkt_id == spec["s2c_disconnect"]:
                    raise AssertionError(f"Cross-version {spec['name']} disconnected: {payload!r}")
                if pkt_id == spec["s2c_join"]:
                    saw_join = True
            assert saw_join, f"Cross-version {spec['name']} did not receive JoinGame"
        c_old.send_packet(VERSIONS[0]["c2s_chat"], encode_string("cross-version ping 1.8"))
        c_new.send_packet(VERSIONS[-1]["c2s_chat"], encode_string("cross-version ping 1.14"))
        time.sleep(0.3)
    finally:
        c_old.close()
        c_new.close()


def verify_security_rejections(port: int):
    # 1. Handshake nextState = 3 (State::Game pre-auth bypass) MUST be rejected/closed:
    c = McClient("127.0.0.1", port)
    try:
        hs = encode_varint(498) + encode_string("127.0.0.1") + struct.pack(">H", port) + encode_varint(3)
        c.send_packet(0x00, hs)
        c.send_packet(0x03, encode_string("bypass"))
        got_closed = False
        try:
            pkt_id, _ = c.recv_packet(timeout=1.5)
            if pkt_id == 0x00:
                got_closed = True
        except (EOFError, ConnectionResetError):
            got_closed = True
        assert got_closed, "Handshake nextState=3 was NOT rejected!"
    finally:
        c.close()

    # 2. NaN PlayerPosLook MUST kick the client:
    spec = VERSIONS[-1]
    c2 = login_client(port, spec, "NanAttacker")
    try:
        # Wait for JoinGame first
        deadline = time.monotonic() + 4.0
        while time.monotonic() < deadline:
            pkt_id, _ = c2.recv_packet(timeout=2.0)
            if pkt_id == spec["s2c_join"]:
                break
        c2.send_packet(spec["c2s_poslook"], struct.pack(">dddffB", float("nan"), 70.0, 0.0, 0.0, 0.0, 1))
        kicked = False
        deadline = time.monotonic() + 3.0
        while time.monotonic() < deadline:
            try:
                pkt_id, _ = c2.recv_packet(timeout=0.5)
                if pkt_id == spec["s2c_disconnect"]:
                    kicked = True
                    break
            except (EOFError, ConnectionResetError):
                kicked = True
                break
        assert kicked, "NaN PlayerPosLook did NOT kick client!"
    finally:
        c2.close()


def find_free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def main() -> int:
    repo_root = Path(__file__).resolve().parent.parent.parent
    parser = argparse.ArgumentParser(description="Live multi-version Minecraft protocol compatibility suite")
    parser.add_argument("--binary", default=str(repo_root / "build-test" / "Server" / "Cuberite"))
    parser.add_argument("--repo", default=str(repo_root))
    args = parser.parse_args()

    binary = Path(args.binary).resolve()
    if not binary.is_file():
        print(f"ERROR: Cuberite binary not found at {binary}", file=sys.stderr)
        return 1

    port = find_free_port()
    work_dir = Path(tempfile.mkdtemp(prefix="cuberite_proto_compat_"))
    proc = None
    try:
        server_src = Path(args.repo) / "Server"
        for item in ("items.ini", "monsters.ini", "crafting.txt", "furnace.txt", "brewing.txt", "Protocol", "Prefabs"):
            src_path = server_src / item
            if src_path.exists():
                os.symlink(src_path, work_dir / item)
        (work_dir / "Plugins").mkdir()

        (work_dir / "settings.ini").write_text(
            f"[Server]\nPorts={port}\nDescription=ProtocolCompat\nMaxPlayers=32\n"
            f"[Authentication]\nAuthenticate=0\n"
            f"[Worlds]\nDefaultWorld=world\n"
            f"[WorldPaths]\nworld=world\n",
            encoding="utf-8",
        )
        (work_dir / "webadmin.ini").write_text("[WebAdmin]\nEnabled=0\n", encoding="utf-8")

        env = os.environ.copy()
        env.setdefault("ASAN_OPTIONS", "detect_leaks=0:halt_on_error=1")
        env.setdefault("UBSAN_OPTIONS", "print_stacktrace=1:halt_on_error=1")

        proc = subprocess.Popen(
            [str(binary), "--no-output-buffering"],
            cwd=str(work_dir),
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            env=env,
        )

        # Wait for server to accept TCP connections:
        ready = False
        deadline = time.monotonic() + 25.0
        while time.monotonic() < deadline:
            if proc.poll() is not None:
                out = proc.stdout.read().decode("utf-8", errors="replace")
                print(f"ERROR: Cuberite exited prematurely ({proc.returncode}):\n{out}", file=sys.stderr)
                return 1
            try:
                with socket.create_connection(("127.0.0.1", port), timeout=0.5):
                    ready = True
                    break
            except OSError:
                time.sleep(0.2)
        if not ready:
            print("ERROR: Cuberite failed to bind port in time", file=sys.stderr)
            return 1

        print(f"=== [1/4] Status & Ping across 5 versions (1.8.9 - 1.14.4) on port {port} ===")
        for spec in VERSIONS:
            verify_status(port, spec)
            print(f"  PASS status/ping: {spec['name']} (v{spec['proto']})")

        print("=== [2/4] Login, Compression, ChunkData & Gameplay across 5 versions ===")
        for i, spec in enumerate(VERSIONS):
            verify_play_session(port, spec, f"Player{i}")
            print(f"  PASS play session: {spec['name']} (v{spec['proto']})")

        print("=== [3/4] Simultaneous Cross-Version 2-Client Session (1.8.9 + 1.14.4) ===")
        verify_cross_version_pair(port)
        print("  PASS cross-version 1.8.9 + 1.14.4 session")

        print("=== [4/4] Security Rejections (nextState=3, NaN movement) ===")
        verify_security_rejections(port)
        print("  PASS security rejections")

        # Graceful shutdown:
        proc.stdin.write(b"stop\n")
        proc.stdin.flush()
        try:
            rc = proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            proc.kill()
            print("ERROR: Cuberite hung during stop!", file=sys.stderr)
            return 1
        if rc != 0:
            out = proc.stdout.read().decode("utf-8", errors="replace")
            print(f"ERROR: Cuberite exited with rc={rc}:\n{out[-2000:]}", file=sys.stderr)
            return 1

        print("=== ALL LIVE MULTI-VERSION PROTOCOL COMPATIBILITY CHECKS PASSED ===")
        return 0
    finally:
        if proc is not None and proc.poll() is None:
            proc.kill()
            proc.wait()
        shutil.rmtree(work_dir, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
