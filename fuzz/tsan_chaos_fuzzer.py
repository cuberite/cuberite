#!/usr/bin/env python3
"""
tsan_chaos_fuzzer.py

Live multi-threaded concurrent chaos & stateful protocol fuzzer for Cuberite
(designed for ThreadSanitizer or AddressSanitizer full-server builds).

Drives simultaneous:
  - Stateful Minecraft 1.8.0 (47), 1.12.2 (340), and 1.14.4 (498) clients
    (login, Forge FML|HS, movement, chat, inventory/NBT, plugin messages,
     sign edits, window clicks, abrupt mid-stream disconnects)
  - Malformed / adversarial protocol streams (NaN/Inf, oversized VarInts,
    invalid state 3, 1.8 0x0f fall-through, oversized PluginMessage channels)
  - Concurrent WebAdmin HTTP clients (root login page, authenticated pages,
    invalid Content-Length, malformed chunked TE, abrupt closes)
  - Concurrent RCON clients (auth, prefix-bypass assertion, commands, fuzz frames)
  - Periodic server console commands (list, tps, save-all, reload) + clean stop
"""

import argparse
import base64
import glob
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
import random
import shutil
import socket
import ssl
import struct
import subprocess
import sys
import threading
import time
import urllib.parse
import uuid
import zlib


# Ephemeral test-only self-signed ECDSA P-256 certificate & private key (valid 2026-2036):
TEST_HTTPS_CERT_PEM = """-----BEGIN CERTIFICATE-----
MIIBhzCCAS2gAwIBAgIULMjzPCs/C8rC4hGKNrtoU+yGvmcwCgYIKoZIzj0EAwIw
GTEXMBUGA1UEAwwOY3ViZXJpdGUubG9jYWwwHhcNMjYxMjI0MTkwMzIyWhcNMzYx
MjIxMTkwMzIyWjAZMRcwFQYDVQQDDA5jdWJlcml0ZS5sb2NhbDBZMBMGByqGSM49
AgEGCCqGSM49AwEHA0IABNU+vVMrbwhNY6tOnLOWF0cc5H75i9lUr0UHqlzEnLY3
0mOiVfJTaIeeIXnCiqcH+kmCoNLZLk8/1ArQNmxFNTajUzBRMB0GA1UdDgQWBBSq
OnbSHYsAMREK2VtQMX4S0t9kbjAfBgNVHSMEGDAWgBSqOnbSHYsAMREK2VtQMX4S
0t9kbjAPBgNVHRMBAf8EBTADAQH/MAoGCCqGSM49BAMCA0gAMEUCIQCOP1Wx9GpW
5Fy2FrZ8qUkQo78UVZRINuP2N9pH3QbrlwIgX8p8IDd4WuL82kP8jgGi+WeFKQS+
WfQxzTeLe/Cpadw=
-----END CERTIFICATE-----
"""

TEST_HTTPS_KEY_PEM = """-----BEGIN PRIVATE KEY-----
MIGHAgEAMBMGByqGSM49AgEGCCqGSM49AwEHBG0wawIBAQQgbcfd491Is9sTrczs
4hE/3l8o8mnJNJfD1DtXDIMK1LuhRANCAATVPr1TK28ITWOrTpyzlhdHHOR++YvZ
VK9FB6pcxJy2N9JjolXyU2iHniF5woqnB/pJgqDS2S5PP9QK0DZsRTU2
-----END PRIVATE KEY-----
"""


def _read_der_len(buf: bytes, off: int):
    b = buf[off]
    off += 1
    if b < 0x80:
        return b, off
    n = b & 0x7F
    return int.from_bytes(buf[off:off + n], "big"), off + n


def parse_rsa_spki(der: bytes):
    """Parse ASN.1 DER SubjectPublicKeyInfo -> (n, e, key_bytes) using pure Python."""
    off = 0
    if der[off] != 0x30:
        raise ValueError("Not a DER SEQUENCE")
    _, off = _read_der_len(der, off + 1)
    # Skip AlgorithmIdentifier SEQUENCE:
    if der[off] != 0x30:
        raise ValueError("Missing AlgorithmIdentifier")
    alg_len, off = _read_der_len(der, off + 1)
    off += alg_len
    # BIT STRING wrapping RSAPublicKey SEQUENCE:
    if der[off] != 0x03:
        raise ValueError("Missing BIT STRING")
    _, off = _read_der_len(der, off + 1)
    off += 1  # unused-bits byte (0)
    if der[off] != 0x30:
        raise ValueError("Missing RSAPublicKey SEQUENCE")
    _, off = _read_der_len(der, off + 1)
    if der[off] != 0x02:
        raise ValueError("Missing modulus INTEGER")
    n_len, off = _read_der_len(der, off + 1)
    n = int.from_bytes(der[off:off + n_len], "big")
    off += n_len
    if der[off] != 0x02:
        raise ValueError("Missing exponent INTEGER")
    e_len, off = _read_der_len(der, off + 1)
    e = int.from_bytes(der[off:off + e_len], "big")
    key_bytes = (n.bit_length() + 7) // 8
    return n, e, key_bytes


def rsa_pkcs1_v15_encrypt(data: bytes, n: int, e: int, key_bytes: int) -> bytes:
    ps_len = key_bytes - len(data) - 3
    if ps_len < 8:
        raise ValueError("RSA key too small")
    ps = bytes([0x42] * ps_len)
    em = b"\x00\x02" + ps + b"\x00" + data
    c = pow(int.from_bytes(em, "big"), e, n)
    return c.to_bytes(key_bytes, "big")


def decode_varint(buf: bytes, off: int):
    val = 0
    shift = 0
    for _ in range(5):
        if off >= len(buf):
            return None, off
        b = buf[off]
        off += 1
        val |= (b & 0x7F) << shift
        if not (b & 0x80):
            return val, off
        shift += 7
    return None, off


class MockYggdrasilHandler(BaseHTTPRequestHandler):
    def log_message(self, format, *args):
        return

    def do_GET(self):
        rng = random.Random()
        parsed = urllib.parse.urlparse(self.path)
        qs = urllib.parse.parse_qs(parsed.query)
        uname = (qs.get("username") or ["FuzzUser"])[0]
        # Inject jitter (1-30ms) to expose cAuthenticator <-> cClientHandle::SocketClosed races:
        time.sleep(rng.uniform(0.001, 0.030))
        r = rng.random()
        if r < 0.70:
            uid = uuid.uuid5(uuid.NAMESPACE_DNS, uname).hex
            body = json.dumps({
                "id": uid,
                "name": uname,
                "properties": [
                    {"name": "textures", "value": base64.b64encode(b"{}").decode("ascii"), "signature": "sig"}
                ],
            }).encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            try:
                self.wfile.write(body)
            except OSError:
                pass
        elif r < 0.85:
            # Auth rejected (204 No Content):
            self.send_response(204)
            self.send_header("Content-Length", "0")
            self.end_headers()
        elif r < 0.93:
            # Malformed JSON response:
            body = b"{invalid json!!!"
            self.send_response(200)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            try:
                self.wfile.write(body)
            except OSError:
                pass
        else:
            # Abrupt drop / 500:
            self.send_response(500)
            self.send_header("Content-Length", "5")
            self.end_headers()
            try:
                self.wfile.write(b"error")
            except OSError:
                pass


def encode_varint(val: int) -> bytes:
    out = bytearray()
    val &= 0xFFFFFFFF
    while True:
        b = val & 0x7F
        val >>= 7
        if val:
            out.append(b | 0x80)
        else:
            out.append(b)
            break
    return bytes(out)


def encode_string(s: str) -> bytes:
    raw = s.encode("utf-8", errors="replace")
    return encode_varint(len(raw)) + raw


def frame_packet(packet_id: int, payload: bytes, compressed: bool = False) -> bytes:
    body = encode_varint(packet_id) + payload
    if not compressed:
        return encode_varint(len(body)) + body
    if len(body) >= 256:
        comp = zlib.compress(body)
        inner = encode_varint(len(body)) + comp
    else:
        inner = encode_varint(0) + body
    return encode_varint(len(inner)) + inner


def send_all_safe(sock: socket.socket, data: bytes) -> bool:
    try:
        sock.sendall(data)
        return True
    except OSError:
        return False


def mc_handshake(proto_ver: int, host: str, port: int, next_state: int) -> bytes:
    payload = encode_varint(proto_ver) + encode_string(host) + struct.pack(">H", port) + encode_varint(next_state)
    return frame_packet(0x00, payload, compressed=False)


def mc_login_start(username: str) -> bytes:
    return frame_packet(0x00, encode_string(username), compressed=False)


def rcon_frame(req_id: int, pkt_type: int, payload: bytes) -> bytes:
    body = struct.pack("<ii", req_id, pkt_type) + payload + b"\x00\x00"
    return struct.pack("<i", len(body)) + body


CHAOS_LOCKDEP_PLUGIN_LUA = """-- ChaosLockdep plugin: exercises Scoreboard, ChunkStay, ForEachPlayer, and WebAdmin
-- concurrently with ReloadPlugins to expose AB-BA lock-order cycles under CUBERITE_ENABLE_LOCKDEP=ON.
local g_TickCounter = 0

function Initialize(Plugin)
	Plugin:SetName("ChaosLockdep")
	Plugin:SetVersion(1)
	cPluginManager:AddHook(cPluginManager.HOOK_WORLD_TICK, OnWorldTick)
	cPluginManager:AddHook(cPluginManager.HOOK_PLAYER_JOINED, OnPlayerJoined)
	return true
end

function OnWorldTick(World, TimeDelta)
	g_TickCounter = g_TickCounter + 1
	if (g_TickCounter % 5) ~= 0 then
		return false
	end
	local SB = World:GetScoreBoard()
	local ObjName = "chaos_" .. tostring(g_TickCounter % 3)
	SB:RegisterObjective(ObjName, "Chaos", cObjective.otDummy)
	SB:AddPlayerScore("FuzzPlayer", cObjective.otDummy, 1)
	World:ForEachPlayer(function(Player)
		SB:GetObjective(ObjName)
	end)
	-- Stay an UNLOADED distant chunk so SetChunkData() triggers OnChunkAvailable / OnAllChunksAvailable / OnDisabled
	-- from the generator thread (verifying zero m_CSChunks <-> PluginLua::m_CS AB-BA deadlock under Lockdep):
	local FarX = 40 + (g_TickCounter % 8)
	World:ChunkStay({{FarX, 40}, {0, 0}}, function(ChunkX, ChunkZ)
		SB:GetObjective(ObjName)
	end, function()
		SB:RemoveObjective(ObjName)
	end)
	return false
end

function OnPlayerJoined(Player)
	local World = Player:GetWorld()
	if World ~= nil then
		World:GetScoreBoard():AddPlayerScore(Player:GetName(), cObjective.otDummy, 1)
	end
	return false
end
"""


def prepare_workdir(
    workdir: str,
    repo_root: str,
    mc_port: int,
    rcon_port: int,
    http_port: int,
    enable_https: bool = False,
    auth_mock_port: int = 0,
    enable_chaos_plugin: bool = False,
) -> None:
    if os.path.exists(workdir):
        shutil.rmtree(workdir)
    os.makedirs(workdir, exist_ok=True)

    server_dir = os.path.join(repo_root, "Server")
    for name in [
        "Protocol", "Prefabs", "Plugins", "webadmin",
        "crafting.txt", "furnace.txt", "brewing.txt",
        "items.ini", "monsters.ini",
    ]:
        src = os.path.join(server_dir, name)
        dst = os.path.join(workdir, name)
        if os.path.exists(src) and not os.path.exists(dst):
            if (name == "webadmin" and enable_https) or (name == "Plugins" and enable_chaos_plugin):
                shutil.copytree(src, dst)
            else:
                os.symlink(src, dst)

    if enable_chaos_plugin:
        chaos_dir = os.path.join(workdir, "Plugins", "ChaosLockdep")
        os.makedirs(chaos_dir, exist_ok=True)
        with open(os.path.join(chaos_dir, "main.lua"), "w") as f:
            f.write(CHAOS_LOCKDEP_PLUGIN_LUA)

    if enable_https:
        os.makedirs(os.path.join(workdir, "webadmin"), exist_ok=True)
        with open(os.path.join(workdir, "webadmin", "httpscert.crt"), "w") as f:
            f.write(TEST_HTTPS_CERT_PEM)
        with open(os.path.join(workdir, "webadmin", "httpskey.pem"), "w") as f:
            f.write(TEST_HTTPS_KEY_PEM)

    auth_section = (
        f"[Authentication]\nAuthenticate=1\nServer=http://127.0.0.1:{auth_mock_port}\nAllowBungeeCord=0\n"
        if auth_mock_port > 0
        else "[Authentication]\nAuthenticate=0\nAllowBungeeCord=0\n"
    )

    plugins_section = "\n[Plugins]\nPlugin=ChaosLockdep\n" if enable_chaos_plugin else ""

    settings_ini = f"""[Server]
Description=Cuberite TSan Chaos Server
MaxPlayers=100
HardcoreEnabled=0
Ports={mc_port}

{auth_section}
[RCON]
Enabled=1
Ports={rcon_port}
Password=fuzzpass

[Worlds]
DefaultWorld=world

[WorldPaths]
world=world
{plugins_section}
[DeadlockDetect]
Enabled=1
IntervalSec=30
"""
    with open(os.path.join(workdir, "settings.ini"), "w") as f:
        f.write(settings_ini)

    webadmin_ini = f"""[WebAdmin]
Enabled=1
Ports={http_port}

[User:admin]
Password=admin
"""
    with open(os.path.join(workdir, "webadmin.ini"), "w") as f:
        f.write(webadmin_ini)

    os.makedirs(os.path.join(workdir, "world"), exist_ok=True)
    world_ini = """[General]
Dimension=Overworld

[Generator]
Generator=Composable
BiomeGen=Constant
ConstantBiome=Plains
ShapeGen=Flat
FlatHeight=60
CompositionGen=Classic
Finishers=

[Storage]
Schema=Default
"""
    with open(os.path.join(workdir, "world", "world.ini"), "w") as f:
        f.write(world_ini)


def wait_for_port(port: int, timeout: float = 30.0) -> bool:
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=0.5):
                return True
        except OSError:
            time.sleep(0.2)
    return False


class ChaosStats:
    def __init__(self) -> None:
        self.lock = threading.Lock()
        self.mc_sessions = 0
        self.mc_packets = 0
        self.http_requests = 0
        self.rcon_sessions = 0
        self.console_cmds = 0
        self.security_failures = []

    def inc(self, field: str, n: int = 1) -> None:
        with self.lock:
            setattr(self, field, getattr(self, field) + n)

    def fail(self, msg: str) -> None:
        with self.lock:
            self.security_failures.append(msg)


def mc_stateful_worker(worker_id: int, port: int, stop_ev: threading.Event, stats: ChaosStats) -> None:
    rng = random.Random(1000 + worker_id)
    versions = [47, 340, 498]  # 1.8.0, 1.12.2, 1.14.4
    while not stop_ev.is_set():
        ver = rng.choice(versions)
        is_forge = rng.random() < 0.25
        uname = f"Fuzz{worker_id}_{rng.randint(0, 9999)}"
        host = "localhost\x00FML\x00" if is_forge else "localhost"
        s = None
        try:
            s = socket.create_connection(("127.0.0.1", port), timeout=1.5)
            s.settimeout(0.25)
            stats.inc("mc_sessions")

            if not send_all_safe(s, mc_handshake(ver, host, port, 2)):
                continue
            if rng.random() < 0.1:
                continue  # Abrupt disconnect mid-handshake

            if not send_all_safe(s, mc_login_start(uname)):
                continue
            if rng.random() < 0.1:
                continue  # Abrupt disconnect right after LoginStart

            # Read initial response (SetCompression + LoginSuccess + JoinGame + chunks)
            try:
                _ = s.recv(8192)
            except OSError:
                pass

            # Cuberite enables compression after login (threshold 256)
            compressed = True
            pkt_ids = {
                47:  {"keepalive": 0x00, "chat": 0x01, "pos": 0x04, "poslook": 0x06, "dig": 0x07, "place": 0x08, "slot": 0x09, "anim": 0x0a, "action": 0x0b, "closewin": 0x0d, "winclick": 0x0e, "confirm": 0x0f, "creative": 0x10, "enchant": 0x11, "sign": 0x12, "tab": 0x14, "settings": 0x15, "pmsg": 0x17},
                340: {"keepalive": 0x0b, "chat": 0x02, "pos": 0x0d, "poslook": 0x0e, "dig": 0x14, "place": 0x1f, "slot": 0x1a, "anim": 0x1d, "action": 0x15, "closewin": 0x08, "winclick": 0x07, "confirm": 0x05, "creative": 0x1b, "enchant": 0x06, "sign": 0x1c, "tab": 0x01, "settings": 0x04, "pmsg": 0x09},
                498: {"keepalive": 0x0f, "chat": 0x03, "pos": 0x11, "poslook": 0x12, "dig": 0x1a, "place": 0x2c, "slot": 0x23, "anim": 0x2a, "action": 0x1b, "closewin": 0x0a, "winclick": 0x09, "confirm": 0x07, "creative": 0x26, "enchant": 0x08, "sign": 0x29, "tab": 0x06, "settings": 0x05, "pmsg": 0x0b},
            }[ver]

            if is_forge:
                # Exercise Forge FML|HS sequence (including pre-spawn packets + duplicate COMPLETE)
                if rng.random() < 0.5:
                    send_all_safe(s, frame_packet(pkt_ids["slot"], struct.pack(">h", 2), compressed))
                send_all_safe(s, frame_packet(pkt_ids["pmsg"], encode_string("FML|HS") + b"\x01\x02", compressed))
                send_all_safe(s, frame_packet(pkt_ids["pmsg"], encode_string("FML|HS") + b"\x02\x01" + encode_string("fuzz") + encode_string("1.0"), compressed))
                send_all_safe(s, frame_packet(pkt_ids["pmsg"], encode_string("FML|HS") + b"\xff\x05", compressed))
                if rng.random() < 0.4:
                    # Duplicate COMPLETE ack (regression test for Forge double FinishAuthenticate)
                    send_all_safe(s, frame_packet(pkt_ids["pmsg"], encode_string("FML|HS") + b"\xff\x05", compressed))
                stats.inc("mc_packets", 4)

            # Send a burst of stateful gameplay + UI + edge-case packets
            n_pkts = rng.randint(6, 28)
            x, y, z = rng.uniform(-32, 32), 62.0, rng.uniform(-32, 32)
            for _ in range(n_pkts):
                if stop_ev.is_set():
                    break
                choice = rng.randint(0, 15)
                if choice == 0:
                    # Client settings
                    pl = encode_string("en_US") + struct.pack(">bbB", 4, 0, 1) + b"\x7f" + (encode_varint(1) if ver >= 340 else b"")
                    pkt = frame_packet(pkt_ids["settings"], pl, compressed)
                elif choice == 1:
                    # Move across chunks
                    x += rng.uniform(-16, 16)
                    z += rng.uniform(-16, 16)
                    pl = struct.pack(">ddd?", x, y, z, True)
                    pkt = frame_packet(pkt_ids["pos"], pl, compressed)
                elif choice == 2:
                    # MoveLook (occasionally NaN/Inf to verify release-build IsFinite checks!)
                    if rng.random() < 0.15:
                        pl = struct.pack(">dddff?", float("nan"), float("inf"), 0.0, float("nan"), 0.0, True)
                    else:
                        pl = struct.pack(">dddff?", x, y, z, rng.uniform(-180, 180), rng.uniform(-90, 90), True)
                    pkt = frame_packet(pkt_ids["poslook"], pl, compressed)
                elif choice == 3:
                    # Chat message or slash command
                    msg = rng.choice([
                        f"hello &a{rng.randint(0, 999)}&",
                        "/help",
                        "/gm 1",
                        "/give @p diamond 64",
                        "/time set day",
                    ])
                    pkt = frame_packet(pkt_ids["chat"], encode_string(msg), compressed)
                elif choice == 4:
                    # Plugin message: brand, beacon, anvil item name, or oversized unregistered channel (GH #5640)
                    r = rng.random()
                    if r < 0.25:
                        chan = "minecraft:brand" if ver >= 498 else "MC|Brand"
                        pkt = frame_packet(pkt_ids["pmsg"], encode_string(chan) + encode_string("FuzzClient"), compressed)
                    elif r < 0.5:
                        chan = "MC|Beacon"
                        pkt = frame_packet(pkt_ids["pmsg"], encode_string(chan) + struct.pack(">II", rng.randint(0, 30), rng.randint(0, 30)), compressed)
                    elif r < 0.7:
                        chan = "MC|ItemName"
                        pkt = frame_packet(pkt_ids["pmsg"], encode_string(chan) + encode_string("FuzzAnvil" * rng.randint(1, 5)), compressed)
                    elif r < 0.85:
                        # REGISTER channel flood (regression test for unbounded m_PluginChannels)
                        payload = b"\x00".join(f"ch{i}".encode() for i in range(200))
                        pkt = frame_packet(pkt_ids["pmsg"], encode_string("REGISTER") + payload, compressed)
                    else:
                        # Huge unregistered channel name (> 64 KiB) to regression-test GH #5640
                        big_chan = "A" * rng.choice([2000, 70000])
                        pkt = frame_packet(pkt_ids["pmsg"], encode_string(big_chan) + b"x", compressed)
                elif choice == 5:
                    # Slot select
                    pkt = frame_packet(pkt_ids["slot"], struct.pack(">h", rng.randint(0, 8)), compressed)
                elif choice == 6:
                    # Creative inventory item (deeply nested NBT or overstacked sword regression test)
                    count = rng.choice([1, 127])
                    depth = rng.choice([0, 10, 600])
                    nbt = b"\x00" if depth == 0 else ((b"\x0a\x00\x00" * depth) + (b"\x00" * depth))
                    if ver < 498:
                        slot_data = struct.pack(">hhbh", 36, 276, count, 0) + nbt
                    else:
                        slot_data = struct.pack(">h?", 36, True) + encode_varint(573) + struct.pack(">b", count) + nbt
                    pkt = frame_packet(pkt_ids["creative"], slot_data, compressed)
                elif choice == 7:
                    # 1.8 Confirm Transaction (regression test for GH #3119)
                    pkt = frame_packet(pkt_ids["confirm"], struct.pack(">bh?", 0, 1, True), compressed)
                elif choice == 8:
                    # KeepAlive
                    ka = struct.pack(">q", 12345) if ver >= 340 else encode_varint(12345)
                    pkt = frame_packet(pkt_ids["keepalive"], ka, compressed)
                elif choice == 9:
                    # UI WindowClick (exercises cWindow / cSlotArea / paint drags / shift-click / OOB slots!)
                    win_id = rng.choice([0, 0, 0, 1, -1])
                    slot_num = rng.choice([-999, -1, 0, 1, 2, 5, 9, 36, 44, 45, 100, -32768, 32767])
                    action_num = rng.randint(1, 100)
                    btn = rng.choice([0, 1, 2, 4, 5, 6, 8, 9, 10])
                    mode = rng.choice([0, 1, 2, 3, 4, 5, 6])
                    if ver == 47:
                        item_bytes = struct.pack(">h", -1)
                        pl = struct.pack(">BhBHB", win_id & 0xFF, slot_num, btn & 0xFF, action_num, mode) + item_bytes
                    elif ver < 498:
                        item_bytes = struct.pack(">h", -1)
                        pl = struct.pack(">BhBH", win_id & 0xFF, slot_num, btn & 0xFF, action_num) + encode_varint(mode) + item_bytes
                    else:
                        item_bytes = b"\x00"  # Present = false
                        pl = struct.pack(">BhBH", win_id & 0xFF, slot_num, btn & 0xFF, action_num) + encode_varint(mode) + item_bytes
                    pkt = frame_packet(pkt_ids["winclick"], pl, compressed)
                elif choice == 10:
                    # EnchantItem & CloseWindow
                    if rng.random() < 0.5:
                        pkt = frame_packet(pkt_ids["enchant"], struct.pack(">bb", rng.choice([0, 1]), rng.choice([-1, 0, 1, 2, 99])), compressed)
                    else:
                        pkt = frame_packet(pkt_ids["closewin"], struct.pack(">B", rng.choice([0, 1, 255])), compressed)
                elif choice == 11:
                    # BlockDig (start/cancel/finish/drop/shoot)
                    bx, by, bz = int(x), 59, int(z)
                    if ver < 498:
                        pos64 = ((bx & 0x3FFFFFF) << 38) | ((by & 0xFFF) << 26) | (bz & 0x3FFFFFF)
                    else:
                        pos64 = ((bx & 0x3FFFFFF) << 38) | ((bz & 0x3FFFFFF) << 12) | (by & 0xFFF)
                    status = rng.choice([0, 1, 2, 3, 4, 5, 6, 7, 255])
                    face = rng.choice([0, 1, 2, 3, 4, 5])
                    pl = (encode_varint(status) if ver >= 340 else struct.pack(">B", status)) + struct.pack(">Qb", pos64, face)
                    pkt = frame_packet(pkt_ids["dig"], pl, compressed)
                elif choice == 12:
                    # TabComplete (exercises cPluginManager::TabCompleteCommand + cWorld::TabCompleteUserName)
                    if ver == 47:
                        pl = encode_string(rng.choice(["/t", "/he", "Fuzz", ""])) + b"\x00"
                    elif ver == 340:
                        pl = encode_string(rng.choice(["/t", "/he", "Fuzz", ""])) + b"\x00\x00"
                    else:
                        pl = encode_varint(1) + encode_string(rng.choice(["/t", "/he", "Fuzz", ""]))
                    pkt = frame_packet(pkt_ids["tab"], pl, compressed)
                elif choice == 13:
                    # EntityAction (crouch, uncrouch, sprint, leave bed, elytra)
                    pl = encode_varint(1) + encode_varint(rng.randint(0, 8)) + encode_varint(0)
                    pkt = frame_packet(pkt_ids["action"], pl, compressed)
                elif choice == 14:
                    # Sign update
                    bx, by, bz = int(x), 60, int(z)
                    if ver < 498:
                        pos64 = ((bx & 0x3FFFFFF) << 38) | ((by & 0xFFF) << 26) | (bz & 0x3FFFFFF)
                    else:
                        pos64 = ((bx & 0x3FFFFFF) << 38) | ((bz & 0x3FFFFFF) << 12) | (by & 0xFFF)
                    pl = struct.pack(">Q", pos64) + encode_string("L1") + encode_string("L2") + encode_string("L3") + encode_string("L4")
                    pkt = frame_packet(pkt_ids["sign"], pl, compressed)
                else:
                    # Status ping / random drain
                    try:
                        _ = s.recv(4096)
                    except OSError:
                        pass
                    continue

                if not send_all_safe(s, pkt):
                    break
                stats.inc("mc_packets")
                if rng.random() < 0.08:
                    break  # Abrupt disconnect mid-session
        except OSError:
            pass
        finally:
            if s is not None:
                try:
                    s.close()
                except OSError:
                    pass


def mc_malformed_worker(worker_id: int, port: int, stop_ev: threading.Event, stats: ChaosStats) -> None:
    rng = random.Random(2000 + worker_id)
    while not stop_ev.is_set():
        s = None
        try:
            s = socket.create_connection(("127.0.0.1", port), timeout=1.0)
            s.settimeout(0.2)
            stats.inc("mc_sessions")
            mode = rng.randint(0, 4)
            if mode == 0:
                # Status ping
                send_all_safe(s, mc_handshake(340, "localhost", port, 1) + frame_packet(0x00, b""))
                _ = s.recv(4096)
            elif mode == 1:
                # Legacy 0xFE ping
                send_all_safe(s, b"\xfe\x01\xfa\x00\x0b\x00M\x00C\x00|\x00P\x00i\x00n\x00g\x00H\x00o\x00s\x00t")
                _ = s.recv(1024)
            elif mode == 2:
                # Invalid Handshake next_state = 3 (regression test for PROTO-1)
                send_all_safe(s, mc_handshake(340, "localhost", port, 3) + b"\x05\x00\x00\x00\x00\x00")
            elif mode == 3:
                # HTTP request on MC port
                send_all_safe(s, b"GET / HTTP/1.1\r\nHost: localhost\r\n\r\n")
                _ = s.recv(1024)
            else:
                # Random junk bytes
                send_all_safe(s, os.urandom(rng.randint(1, 256)))
            stats.inc("mc_packets")
        except OSError:
            pass
        finally:
            if s is not None:
                try:
                    s.close()
                except OSError:
                    pass


def mc_auth_chaos_worker(worker_id: int, port: int, stop_ev: threading.Event, stats: ChaosStats) -> None:
    """Drives online-mode LoginStart -> EncryptionRequest -> RSA EncryptionResponse + mid-auth RST races."""
    rng = random.Random(5000 + worker_id)
    versions = [47, 340, 498]
    while not stop_ev.is_set():
        ver = rng.choice(versions)
        uname = f"Auth{worker_id}_{rng.randint(0, 9999)}"
        s = None
        try:
            s = socket.create_connection(("127.0.0.1", port), timeout=1.5)
            s.settimeout(0.5)
            stats.inc("mc_sessions")
            if not send_all_safe(s, mc_handshake(ver, "localhost", port, 2)):
                continue
            if not send_all_safe(s, mc_login_start(uname)):
                continue
            # Read EncryptionRequest (0x01): [pkt_len][0x01][server_id_str][pubkey_len][pubkey][token_len][token]
            buf = b""
            try:
                buf = s.recv(4096)
            except OSError:
                continue
            if len(buf) < 16:
                continue
            pkt_len, off = decode_varint(buf, 0)
            if pkt_len is None:
                continue
            pkt_id, off = decode_varint(buf, off)
            if pkt_id != 0x01:
                continue
            sid_len, off = decode_varint(buf, off)
            if sid_len is None:
                continue
            off += sid_len
            pk_len, off = decode_varint(buf, off)
            if pk_len is None or off + pk_len > len(buf):
                continue
            pubkey_der = buf[off:off + pk_len]
            off += pk_len
            tok_len, off = decode_varint(buf, off)
            if tok_len is None or off + tok_len > len(buf):
                continue
            verify_token = buf[off:off + tok_len]

            mode = rng.randint(0, 4)
            if mode == 0:
                # Corrupt EncryptionResponse payload:
                enc_resp = frame_packet(0x01, encode_varint(16) + os.urandom(16) + encode_varint(4) + os.urandom(4))
                send_all_safe(s, enc_resp)
            else:
                # Valid RSA-encrypted shared secret + verify token (triggers cAuthenticator -> HTTP Yggdrasil):
                n, e, key_bytes = parse_rsa_spki(pubkey_der)
                secret = os.urandom(16)
                enc_secret = rsa_pkcs1_v15_encrypt(secret, n, e, key_bytes)
                enc_token = rsa_pkcs1_v15_encrypt(verify_token, n, e, key_bytes)
                enc_resp = frame_packet(0x01, encode_varint(len(enc_secret)) + enc_secret + encode_varint(len(enc_token)) + enc_token)
                send_all_safe(s, enc_resp)
                stats.inc("mc_packets", 2)
                if mode == 1:
                    # Immediate RST right after EncryptionResponse (races cAuthenticator::Authenticate <-> SocketClosed!):
                    s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
                elif mode == 2:
                    # Delayed RST mid-Yggdrasil HTTP lookup (5-25ms):
                    time.sleep(rng.uniform(0.005, 0.025))
                    s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
                else:
                    # Wait briefly for FinishAuthenticate / LoginSuccess / spawn:
                    try:
                        _ = s.recv(4096)
                    except OSError:
                        pass
        except (OSError, ValueError, IndexError):
            pass
        finally:
            if s is not None:
                try:
                    s.close()
                except OSError:
                    pass


def http_webadmin_worker(worker_id: int, port: int, stop_ev: threading.Event, stats: ChaosStats, use_https: bool = False) -> None:
    rng = random.Random(3000 + worker_id)
    auth = base64.b64encode(b"admin:admin").decode("ascii")
    tls_ctx = None
    if use_https:
        tls_ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
        tls_ctx.check_hostname = False
        tls_ctx.verify_mode = ssl.CERT_NONE
    while not stop_ev.is_set():
        s = None
        try:
            raw_s = socket.create_connection(("127.0.0.1", port), timeout=1.0)
            raw_s.settimeout(0.5)
            if use_https:
                if rng.random() < 0.10:
                    # Adversarial raw garbage / plain HTTP sent to HTTPS port:
                    send_all_safe(raw_s, b"GET / HTTP/1.1\r\nHost: localhost\r\n\r\n")
                    stats.inc("http_requests")
                    raw_s.close()
                    continue
                s = tls_ctx.wrap_socket(raw_s, server_hostname="cuberite.local")
            else:
                s = raw_s
            s.settimeout(0.3)
            mode = rng.randint(0, 6)
            if mode == 0:
                # GET / (m_LoginPage - racing with Reload()!)
                req = b"GET / HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n"
            elif mode == 1:
                # Authenticated WebAdmin page (including Core plugin tabs to stress WebAdmin -> Plugin Lua lock order):
                path = rng.choice(["/webadmin/", "/webadmin/Core/Manage+Server", "/webadmin/Core/Players"])
                req = f"GET {path} HTTP/1.1\r\nHost: localhost\r\nAuthorization: Basic {auth}\r\nConnection: close\r\n\r\n".encode()
            elif mode == 2:
                # Invalid Content-Length (regression test for HTTP UAF!)
                req = b"POST /webadmin/ HTTP/1.1\r\nHost: localhost\r\nContent-Length: invalid\r\n\r\nEXTRA_PAYLOAD_DATA"
            elif mode == 3:
                # Malformed chunked TE + Content-Length (HTTP request smuggling regression check!)
                req = b"POST /webadmin/ HTTP/1.1\r\nHost: localhost\r\nTransfer-Encoding: chunked\r\nContent-Length: 5\r\n\r\nFFFFFFFFFFFFFFFF\r\nhello\r\n0\r\n\r\n"
                if send_all_safe(s, req):
                    stats.inc("http_requests")
                    try:
                        resp = s.recv(4096)
                        if resp.startswith(b"HTTP/1.1 200"):
                            stats.fail("HTTP server returned 200 OK for conflicting Transfer-Encoding + Content-Length!")
                    except OSError:
                        pass
                continue
            elif mode == 4:
                # Path traversal attempt
                req = f"GET /....//webadmin.ini HTTP/1.1\r\nHost: localhost\r\nAuthorization: Basic {auth}\r\nConnection: close\r\n\r\n".encode()
            elif mode == 5:
                # Multipart POST
                body = b"--b\r\nContent-Disposition: form-data; name=\"a\"\r\n\r\n123\r\n--b--\r\n"
                req = (
                    f"POST /webadmin/ HTTP/1.1\r\nHost: localhost\r\nAuthorization: Basic {auth}\r\n"
                    f"Content-Type: multipart/form-data; boundary=b\r\nContent-Length: {len(body)}\r\nConnection: close\r\n\r\n"
                ).encode() + body
            else:
                # Partial header + abrupt disconnect
                send_all_safe(s, b"GET /webadmin/ HTTP/1.1\r\nHost: loc")
                stats.inc("http_requests")
                continue

            if send_all_safe(s, req):
                stats.inc("http_requests")
                try:
                    _ = s.recv(4096)
                except OSError:
                    pass
        except OSError:
            pass
        finally:
            if s is not None:
                try:
                    s.close()
                except OSError:
                    pass


def rcon_worker(worker_id: int, port: int, stop_ev: threading.Event, stats: ChaosStats) -> None:
    rng = random.Random(4000 + worker_id)
    cmds = [b"list", b"tps", b"chunkstats", b"save-all", b"time set 1000"]
    while not stop_ev.is_set():
        s = None
        try:
            s = socket.create_connection(("127.0.0.1", port), timeout=1.0)
            s.settimeout(0.3)
            stats.inc("rcon_sessions")
            mode = rng.randint(0, 4)
            if mode == 0:
                # Valid RCON auth + command
                send_all_safe(s, rcon_frame(1, 3, b"fuzzpass"))
                _ = s.recv(1024)
                send_all_safe(s, rcon_frame(2, 2, rng.choice(cmds)))
                _ = s.recv(4096)
            elif mode == 1:
                # 1-byte password prefix bypass regression check (RCON-2!)
                send_all_safe(s, rcon_frame(42, 3, b"f"))
                resp = s.recv(1024)
                if len(resp) >= 8:
                    _, resp_id = struct.unpack("<ii", resp[:8])
                    if resp_id == 42:
                        stats.fail("RCON 1-byte password prefix bypass succeeded!")
            elif mode == 2:
                # Invalid negative/short RCON length (RCON-1!)
                send_all_safe(s, struct.pack("<i", rng.choice([-1, 0, 5, 9, 0x7FFFFFFF])) + b"ABCD")
            elif mode == 3:
                # Adversarial disconnect-before-tick-execution (stresses cRCONCommandOutput weak_ptr / UAF!):
                send_all_safe(s, rcon_frame(1, 3, b"fuzzpass"))
                _ = s.recv(1024)
                send_all_safe(s, rcon_frame(2, 2, rng.choice(cmds)))
                # Immediate TCP RST before the server tick thread executes the queued command:
                s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
            else:
                # Truncated + close
                send_all_safe(s, b"\x10\x00\x00\x00\x01\x00")
        except OSError:
            pass
        finally:
            if s is not None:
                try:
                    s.close()
                except OSError:
                    pass


def console_worker(proc: subprocess.Popen, stop_ev: threading.Event, stats: ChaosStats) -> None:
    cmds = ["list", "tps", "save-all", "reload", "chunkstats"]
    idx = 0
    while not stop_ev.is_set():
        time.sleep(2.5)
        if stop_ev.is_set() or proc.poll() is not None:
            break
        cmd = cmds[idx % len(cmds)]
        idx += 1
        try:
            assert proc.stdin is not None
            proc.stdin.write(cmd + "\n")
            proc.stdin.flush()
            stats.inc("console_cmds")
        except OSError:
            break


def main() -> int:
    default_repo = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    ap = argparse.ArgumentParser()
    ap.add_argument("--binary", required=True, help="Path to Cuberite server binary")
    ap.add_argument("--repo", default=default_repo)
    ap.add_argument("--workdir", default="/tmp/cuberite-tsan-run")
    ap.add_argument("--duration", type=int, default=45)
    ap.add_argument("--mc-port", type=int, default=25599)
    ap.add_argument("--rcon-port", type=int, default=25598)
    ap.add_argument("--http-port", type=int, default=18080)
    ap.add_argument("--sanitizer", choices=["tsan", "asan"], default="tsan", help="Sanitizer runtime mode")
    ap.add_argument("--enable-https", action="store_true", help="Enable WebAdmin HTTPS with ephemeral ECDSA cert/key")
    ap.add_argument("--enable-auth-mock", action="store_true", help="Enable Authenticate=1 with local mock Yggdrasil HTTP server")
    ap.add_argument("--auth-mock-port", type=int, default=18089, help="Port for local mock Yggdrasil HTTP server")
    ap.add_argument("--lockdep", action="store_true", help="Enable ChaosLockdep Lua plugin (Scoreboard/ChunkStay/ForEachPlayer) and fail on [LOCKDEP] cycle diagnostics")
    args = ap.parse_args()

    auth_httpd = None
    auth_thread = None
    auth_port = 0
    if args.enable_auth_mock:
        auth_httpd = ThreadingHTTPServer(("127.0.0.1", args.auth_mock_port), MockYggdrasilHandler)
        auth_port = auth_httpd.server_address[1]
        auth_thread = threading.Thread(target=auth_httpd.serve_forever, daemon=True)
        auth_thread.start()
        print(f"[chaos] Mock Yggdrasil auth server listening on 127.0.0.1:{auth_port}")

    prepare_workdir(
        args.workdir, args.repo, args.mc_port, args.rcon_port, args.http_port,
        enable_https=args.enable_https, auth_mock_port=auth_port,
        enable_chaos_plugin=args.lockdep,
    )

    env = os.environ.copy()
    tsan_log_prefix = os.path.join(args.workdir, "tsan.log")
    if args.sanitizer == "asan":
        env["ASAN_OPTIONS"] = "detect_leaks=0:halt_on_error=1:quarantine_size_mb=64"
        env["UBSAN_OPTIONS"] = "print_stacktrace=1:halt_on_error=1"
    else:
        env["TSAN_OPTIONS"] = f"halt_on_error=0:second_deadlock_stack=1:history_size=7:log_path={tsan_log_prefix}"

    srv_log_path = os.path.join(args.workdir, "server.log")
    srv_log = open(srv_log_path, "w")

    proc = subprocess.Popen(
        [os.path.abspath(args.binary), "--no-output-buffering"],
        cwd=args.workdir,
        stdin=subprocess.PIPE,
        stdout=srv_log,
        stderr=subprocess.STDOUT,
        text=True,
        env=env,
    )

    print(f"[chaos] Started Cuberite PID={proc.pid}, waiting for port {args.mc_port}...")
    if not wait_for_port(args.mc_port, timeout=60.0):
        print("[chaos] ERROR: Server failed to open port in time!", file=sys.stderr)
        proc.kill()
        srv_log.close()
        if auth_httpd is not None:
            auth_httpd.shutdown()
            auth_httpd.server_close()
        return 2

    print(f"[chaos] Server ready! Running concurrent chaos fuzzing for {args.duration}s...")
    stop_ev = threading.Event()
    stats = ChaosStats()

    threads = []
    if args.enable_auth_mock:
        for i in range(6):
            threads.append(threading.Thread(target=mc_auth_chaos_worker, args=(i, args.mc_port, stop_ev, stats), daemon=True))
    else:
        for i in range(6):
            threads.append(threading.Thread(target=mc_stateful_worker, args=(i, args.mc_port, stop_ev, stats), daemon=True))
    for i in range(2):
        threads.append(threading.Thread(target=mc_malformed_worker, args=(i, args.mc_port, stop_ev, stats), daemon=True))
    for i in range(4):
        threads.append(threading.Thread(target=http_webadmin_worker, args=(i, args.http_port, stop_ev, stats, args.enable_https), daemon=True))
    for i in range(2):
        threads.append(threading.Thread(target=rcon_worker, args=(i, args.rcon_port, stop_ev, stats), daemon=True))
    threads.append(threading.Thread(target=console_worker, args=(proc, stop_ev, stats), daemon=True))

    for t in threads:
        t.start()

    crashed_early = False
    deadline = time.time() + args.duration
    while time.time() < deadline:
        if proc.poll() is not None:
            crashed_early = True
            print(f"[chaos] CRASH DETECTED: Server exited early with code {proc.returncode}!")
            break
        time.sleep(0.5)

    stop_ev.set()
    for t in threads:
        t.join(timeout=3.0)

    shutdown_timed_out = False
    if proc.poll() is None:
        print("[chaos] Sending 'stop' to test clean shutdown...")
        try:
            assert proc.stdin is not None
            proc.stdin.write("stop\n")
            proc.stdin.flush()
        except OSError:
            pass
        try:
            proc.wait(timeout=20.0)
        except subprocess.TimeoutExpired:
            shutdown_timed_out = True
            print("[chaos] WARNING: Server did not exit within 20s of 'stop' (possible shutdown hang/deadlock)!")
            proc.kill()
            proc.wait()

    srv_log.close()
    if auth_httpd is not None:
        auth_httpd.shutdown()
        auth_httpd.server_close()

    print(
        f"[chaos] Stats: mc_sessions={stats.mc_sessions} mc_packets={stats.mc_packets} "
        f"http_requests={stats.http_requests} rcon_sessions={stats.rcon_sessions} "
        f"console_cmds={stats.console_cmds} exit_code={proc.returncode}"
    )

    if stats.security_failures:
        print("[chaos] SECURITY ASSERTION FAILURES:")
        for m in stats.security_failures:
            print("  !", m)

    tsan_files = sorted(glob.glob(tsan_log_prefix + "*"))
    print(f"[chaos] TSan log files: {len(tsan_files)}")
    tsan_warnings = 0
    actionable_tsan_warnings = 0
    for tf in tsan_files:
        txt = open(tf, errors="replace").read()
        cnt = txt.count("WARNING: ThreadSanitizer:")
        tsan_warnings += cnt
        for block in txt.split("WARNING: ThreadSanitizer:")[1:]:
            summary_lines = [ln for ln in block.splitlines() if ln.startswith("SUMMARY:")]
            # Ignore only libevent's known benign debug-mode flag (event_debug_mode_too_late in lib/libevent/event.c);
            # fail on all other warnings (src/, stdlib, mbedtls, sqlite3, expat, etc.):
            is_known_libevent_debug_flag = bool(summary_lines) and all(
                "lib/libevent/event.c:" in ln and any(
                    fn in ln for fn in ("event_debug_note_add_", "event_debug_note_del_", "event_debug_note_setup_")
                )
                for ln in summary_lines
            )
            if not is_known_libevent_debug_flag:
                actionable_tsan_warnings += 1
        print(f"  {tf}: {cnt} ThreadSanitizer warnings")
    print(f"[chaos] Total TSan warnings: {tsan_warnings} (actionable: {actionable_tsan_warnings})")

    lockdep_cycles = 0
    if os.path.exists(srv_log_path):
        srv_txt = open(srv_log_path, errors="replace").read()
        lockdep_cycles = (
            srv_txt.count("Lockdep: lock-order cycle detected")
            + srv_txt.count("[LOCKDEP] POTENTIAL DEADLOCK")
        )
        if lockdep_cycles > 0:
            print(f"[chaos] LOCKDEP VIOLATIONS DETECTED: {lockdep_cycles} lock-order cycle(s) in {srv_log_path}!")
        elif args.lockdep:
            print("[chaos] Lockdep check passed: 0 lock-order cycles detected.")

    return 1 if (crashed_early or shutdown_timed_out or stats.security_failures or actionable_tsan_warnings > 0 or lockdep_cycles > 0) else 0


if __name__ == "__main__":
    sys.exit(main())
