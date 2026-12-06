"""PHASE5 (§2, §3, §11) + HOST_TCP_PROTOCOL + PHASE2B routing: local TCP host listeners for PC apps.

Written from docs/specs/PHASE5.md, docs/HOST_TCP_PROTOCOL.md, Requirements.md (R-CM-006),
and docs/specs/PHASE2B.md only (production code not read).

ASSUMED API NAMES:
- config.load(path=None, defaults_path=None) / config.save(cfg, path=None) keys:
    host_mode ("tcp" | "serial", default "tcp"), sys_tcp_port (default 7781), ai_tcp_port (default 7782)
- core.Bridge(cfg, port_factory=..., reconnect_interval=...):
    start(), stop(), reconfigure(new_cfg), status(), pause_board(port=None), resume_board(), on_cmd_reply
- core.overall_color(status, now) -> "red" | "yellow" | "green"
- Bridge.status()[side] in tcp mode:
    {"mode": "tcp", "port": int, "connected": bool, "client": bool, "error": str | None,
     "lines_in": int, "lines_out": int, "dropped": int, "last_rx": float | None, ...}
"""
import errno
import json
import random
import socket
import struct
import sys
import threading
import time
import types

import pytest

from tools.bridge import config, core

from conftest import get, make_cfg, wait_for

FORBIDDEN_PORTS = {7781, 7782}
LIMIT = 16384
_REAL_SOCKET = socket.socket


# ---------------------------------------------------------------- helpers & fixtures
def free_ports(n=2):
    """Allocate n distinct free loopback ports, never 7781 or 7782 (§11.10)."""
    socks = []
    ports = []
    try:
        while len(ports) < n:
            s = _REAL_SOCKET(socket.AF_INET, socket.SOCK_STREAM)
            s.bind(("127.0.0.1", 0))
            p = s.getsockname()[1]
            socks.append(s)
            if p not in FORBIDDEN_PORTS and p not in ports:
                ports.append(p)
        assert all(p not in FORBIDDEN_PORTS for p in ports)
        return tuple(ports) if n > 1 else ports[0]
    finally:
        for s in socks:
            s.close()


def _win_oserror(err_no, msg, winerr):
    if sys.platform == "win32":
        return OSError(err_no, msg, None, winerr)
    e = OSError(err_no, msg)
    e.winerror = winerr
    return e


def _would_block_error():
    if sys.platform == "win32":
        return BlockingIOError(errno.EWOULDBLOCK, "Resource temporarily unavailable", None, 10035)
    return BlockingIOError(errno.EWOULDBLOCK, "Resource temporarily unavailable")


def recv_exact_bytes(sock, expected: bytes, timeout=2.0) -> bytes:
    """Read from sock until at least len(expected) bytes arrive or timeout expires."""
    buf = bytearray()
    deadline = time.monotonic() + timeout
    while len(buf) < len(expected) and time.monotonic() < deadline:
        rem = max(0.02, min(0.2, deadline - time.monotonic()))
        sock.settimeout(rem)
        try:
            chunk = sock.recv(4096)
        except socket.timeout:
            continue
        if chunk == b"":
            break
        buf += chunk
    return bytes(buf)


def is_closed(sock, timeout=2.0) -> bool:
    """Drain any queued bytes and confirm the peer closed or reset the connection."""
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        rem = max(0.02, min(0.2, deadline - time.monotonic()))
        sock.settimeout(rem)
        try:
            d = sock.recv(8192)
            if d == b"":
                return True
        except socket.timeout:
            continue
        except OSError:
            return True
    return False


def can_bind_exclusive(port: int) -> bool:
    """Verify a port is genuinely released and bindable on 127.0.0.1."""
    assert port not in FORBIDDEN_PORTS
    s = _REAL_SOCKET(socket.AF_INET, socket.SOCK_STREAM)
    try:
        if hasattr(socket, "SO_EXCLUSIVEADDRUSE"):
            s.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        s.bind(("127.0.0.1", port))
        return True
    except OSError:
        return False
    finally:
        s.close()


class SocketSpy:
    """Transparent subclass spy over socket.socket for Bridge sockets only."""

    def __init__(self):
        self.lock = threading.Lock()
        self.bound = []        # list of (sock, sockname_at_bind, opts_copy)
        self.accepted = []     # list of (listener_port, conn, peer_addr)
        self.bind_errors = {}  # port -> [exc, ...] or callable() -> exc | None
        self.send_hooks = {}   # listener_port -> callable(conn, data, raw_send)
        self.recvd = {}        # listener_port -> bytearray of client bytes read via recv

    def bound_for(self, port):
        with self.lock:
            return [(s, addr, opts) for s, addr, opts in self.bound if addr[1] == port]

    def accepted_for(self, port):
        with self.lock:
            return [(c, peer) for lp, c, peer in self.accepted if lp == port]

    def recv_bytes(self, port) -> bytes:
        with self.lock:
            return bytes(self.recvd.get(port, b""))


@pytest.fixture
def sock_spy(monkeypatch):
    spy = SocketSpy()

    class RecordingSocket(_REAL_SOCKET):
        def __init__(self, *args, **kwargs):
            super().__init__(*args, **kwargs)
            self._opts = {}
            self._listener_port = None

        def setsockopt(self, level, optname, *args):
            r = super().setsockopt(level, optname, *args)
            if args:
                self._opts[(level, optname)] = args[0]
            return r

        def bind(self, address):
            if isinstance(address, tuple) and len(address) >= 2:
                port = address[1]
                with spy.lock:
                    rule = spy.bind_errors.get(port)
                    if callable(rule):
                        err = rule()
                    elif rule:
                        err = rule.pop(0)
                    else:
                        err = None
                if err is not None:
                    raise err
            r = super().bind(address)
            with spy.lock:
                spy.bound.append((self, self.getsockname(), dict(self._opts)))
            return r

        def accept(self):
            conn, addr = super().accept()
            lport = self.getsockname()[1]
            conn._listener_port = lport
            with spy.lock:
                spy.accepted.append((lport, conn, addr))
            return conn, addr

        def recv(self, bufsize, *flags):
            data = _REAL_SOCKET.recv(self, bufsize, *flags)
            if data and self._listener_port is not None:
                with spy.lock:
                    spy.recvd.setdefault(self._listener_port, bytearray()).extend(data)
            return data

        def recv_into(self, buffer, *args):
            n = _REAL_SOCKET.recv_into(self, buffer, *args)
            if n and self._listener_port is not None:
                with spy.lock:
                    spy.recvd.setdefault(self._listener_port, bytearray()).extend(memoryview(buffer)[:n])
            return n

        def send(self, data, *flags):
            with spy.lock:
                hook = spy.send_hooks.get(self._listener_port)
            if hook is not None:
                return hook(self, data, lambda b: _REAL_SOCKET.send(self, b, *flags))
            return _REAL_SOCKET.send(self, data, *flags)

        def sendall(self, data, *flags):
            with spy.lock:
                hook = spy.send_hooks.get(self._listener_port)
            if hook is not None:
                mv = memoryview(data)
                sent = 0
                while sent < len(mv):
                    n = hook(self, mv[sent:], lambda b: _REAL_SOCKET.send(self, b, *flags))
                    if not n:
                        raise RuntimeError("send hook returned 0 without raising")
                    sent += n
                return None
            return _REAL_SOCKET.sendall(self, data, *flags)

    monkeypatch.setattr(socket, "socket", RecordingSocket)
    if hasattr(core, "socket") and not isinstance(getattr(core, "socket"), types.ModuleType):
        monkeypatch.setattr(core, "socket", RecordingSocket)
    return spy


@pytest.fixture
def clients():
    opened = []

    def _connect(port, timeout=1.5, rcvbuf=None):
        assert port not in FORBIDDEN_PORTS
        s = _REAL_SOCKET(socket.AF_INET, socket.SOCK_STREAM)
        opened.append(s)
        if rcvbuf is not None:
            s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, rcvbuf)
        s.settimeout(timeout)
        s.connect(("127.0.0.1", port))
        s.settimeout(0.5)
        return s

    yield _connect
    for s in opened:
        try:
            s.close()
        except OSError:
            pass


@pytest.fixture
def tcp_bridge(world, tmp_path):
    started = []

    def _start(sys_port=None, ai_port=None, interval=0.03, start=True, **cfg_over):
        if sys_port is None or ai_port is None:
            p1, p2 = free_ports(2)
            sys_port = p1 if sys_port is None else sys_port
            ai_port = p2 if ai_port is None else ai_port
        assert sys_port not in FORBIDDEN_PORTS and ai_port not in FORBIDDEN_PORTS
        cfg = make_cfg(
            tmp_path,
            board="COM5",
            host_mode="tcp",
            sys_tcp_port=sys_port,
            ai_tcp_port=ai_port,
            **cfg_over,
        )
        b = core.Bridge(cfg, port_factory=world.factory, reconnect_interval=interval)
        started.append(b)
        if start:
            b.start()
        return b, sys_port, ai_port

    yield _start
    for b in started:
        try:
            b.stop()
        except Exception:
            pass


def wait_tcp_ready(b):
    return wait_for(
        lambda: get(b.status(), "board_connected")
        and get(b.status(), "sys", "connected")
        and get(b.status(), "ai", "connected")
    )


def _write_json(tmp_path, name, data):
    p = tmp_path / name
    p.write_text(json.dumps(data), encoding="utf-8")
    return p


# ============================================================= 1. CONFIG (§2, §11.7)
def test_config_host_tcp_defaults_when_file_missing(tmp_path):
    c = config.load(tmp_path / "missing" / "bridge.json")
    assert get(c, "host_mode") == "tcp"
    assert get(c, "sys_tcp_port") == 7781 and type(get(c, "sys_tcp_port")) is int
    assert get(c, "ai_tcp_port") == 7782 and type(get(c, "ai_tcp_port")) is int
    # DEFAULTS["sys"] / ["ai"] preserved for serial mode (§2)
    assert get(c, "sys") == "COM21"
    assert get(c, "ai") == "COM23"


def test_config_old_010_without_host_mode_upgrades_to_tcp(tmp_path):
    old = {"board": "COM7", "sys": "COM21", "ai": "COM23", "autostart": False}
    c = config.load(_write_json(tmp_path, "old.json", old))
    assert get(c, "host_mode") == "tcp"
    assert get(c, "sys_tcp_port") == 7781
    assert get(c, "ai_tcp_port") == 7782
    assert (get(c, "board"), get(c, "sys"), get(c, "ai"), get(c, "autostart")) == (
        "COM7", "COM21", "COM23", False,
    )

    # Same upgrade rule when defaults.json comes from 0.1.0 without host_mode
    d = _write_json(tmp_path, "defaults.json", {"board": "COM8", "sys": "COM31", "ai": "COM33", "autostart": True})
    c_def = config.load(tmp_path / "no_user.json", defaults_path=d)
    assert get(c_def, "host_mode") == "tcp"
    assert get(c_def, "sys_tcp_port") == 7781 and get(c_def, "ai_tcp_port") == 7782
    assert get(c_def, "board") == "COM8"


def test_config_valid_host_modes_and_port_boundaries_preserved(tmp_path):
    c_ser = config.load(_write_json(tmp_path, "ser.json", {
        "host_mode": "serial", "sys_tcp_port": 1, "ai_tcp_port": 65535,
    }))
    assert get(c_ser, "host_mode") == "serial"
    assert get(c_ser, "sys_tcp_port") == 1
    assert get(c_ser, "ai_tcp_port") == 65535

    p_rt = tmp_path / "roundtrip.json"
    c_tcp = config.load(_write_json(tmp_path, "tcp.json", {
        "host_mode": "tcp", "sys_tcp_port": 65535, "ai_tcp_port": 1,
    }))
    assert (get(c_tcp, "host_mode"), get(c_tcp, "sys_tcp_port"), get(c_tcp, "ai_tcp_port")) == (
        "tcp", 65535, 1,
    )
    config.save(c_tcp, p_rt)
    c_loaded = config.load(p_rt)
    assert (get(c_loaded, "host_mode"), get(c_loaded, "sys_tcp_port"), get(c_loaded, "ai_tcp_port")) == (
        "tcp", 65535, 1,
    )


@pytest.mark.parametrize("bad_mode", [
    "", "TCP", "SERIAL", "Serial", "usb", "wifi", "com0com", None, True, False, 0, 1, ["tcp"], {"m": "tcp"},
])
def test_config_invalid_host_mode_falls_back_to_tcp(tmp_path, bad_mode):
    c = config.load(_write_json(tmp_path, "bad_mode.json", {
        "host_mode": bad_mode, "sys_tcp_port": 9001, "ai_tcp_port": 9002,
    }))
    assert get(c, "host_mode") == "tcp"
    assert get(c, "sys_tcp_port") == 9001 and get(c, "ai_tcp_port") == 9002


@pytest.mark.parametrize("bad_port", [
    0, -1, -7781, 65536, 100000, True, False, "7781", "9000", 7781.0, 12.5, None, [7781], {"p": 7781},
])
def test_config_invalid_sys_or_ai_port_falls_back_to_default(tmp_path, bad_port):
    c1 = config.load(_write_json(tmp_path, "bad_sys.json", {
        "host_mode": "tcp", "sys_tcp_port": bad_port, "ai_tcp_port": 9002,
    }))
    assert get(c1, "sys_tcp_port") == 7781 and type(get(c1, "sys_tcp_port")) is int
    assert get(c1, "ai_tcp_port") == 9002 and type(get(c1, "ai_tcp_port")) is int

    c2 = config.load(_write_json(tmp_path, "bad_ai.json", {
        "host_mode": "tcp", "sys_tcp_port": 9001, "ai_tcp_port": bad_port,
    }))
    assert get(c2, "sys_tcp_port") == 9001 and type(get(c2, "sys_tcp_port")) is int
    assert get(c2, "ai_tcp_port") == 7782 and type(get(c2, "ai_tcp_port")) is int


@pytest.mark.parametrize("sys_p,ai_p", [
    (8080, 8080),
    (7781, 7781),
    (7782, 7782),
    (1, 1),
    (65535, 65535),
    ("invalid", 7781),   # sys falls back to 7781 -> collides with ai=7781 -> both reset
    (7782, True),        # ai bool falls back to 7782 -> collides with sys=7782 -> both reset
])
def test_config_equal_ports_both_fall_back_to_defaults(tmp_path, sys_p, ai_p):
    c = config.load(_write_json(tmp_path, "dup.json", {
        "host_mode": "tcp", "sys_tcp_port": sys_p, "ai_tcp_port": ai_p,
    }))
    assert get(c, "sys_tcp_port") == 7781 and type(get(c, "sys_tcp_port")) is int
    assert get(c, "ai_tcp_port") == 7782 and type(get(c, "ai_tcp_port")) is int


def test_config_save_applies_same_validation_rules(tmp_path):
    """§11.7: config.save() validates host_mode, port types/ranges/bools, and duplicate ports."""
    bad_cases = [
        ({"host_mode": "bogus", "sys_tcp_port": 9101, "ai_tcp_port": 9102}, ("tcp", 9101, 9102)),
        ({"host_mode": "SERIAL", "sys_tcp_port": 9101, "ai_tcp_port": 9102}, ("tcp", 9101, 9102)),
        ({"host_mode": True, "sys_tcp_port": 9101, "ai_tcp_port": 9102}, ("tcp", 9101, 9102)),
        ({}, ("tcp", 7781, 7782)),
        ({"sys_tcp_port": 0, "ai_tcp_port": 9102}, ("tcp", 7781, 9102)),
        ({"sys_tcp_port": 9101, "ai_tcp_port": 65536}, ("tcp", 9101, 7782)),
        ({"sys_tcp_port": True, "ai_tcp_port": False}, ("tcp", 7781, 7782)),
        ({"sys_tcp_port": "9101", "ai_tcp_port": 9102.0}, ("tcp", 7781, 7782)),
        ({"sys_tcp_port": 9500, "ai_tcp_port": 9500}, ("tcp", 7781, 7782)),
        ({"sys_tcp_port": 7781, "ai_tcp_port": 7781}, ("tcp", 7781, 7782)),
        ({"sys_tcp_port": 7782, "ai_tcp_port": 7782}, ("tcp", 7781, 7782)),
        ({"sys_tcp_port": "bad", "ai_tcp_port": 7781}, ("tcp", 7781, 7782)),
    ]
    for idx, (overrides, expected) in enumerate(bad_cases):
        p = tmp_path / f"save_{idx}.json"
        payload = {"board": "COM5", **overrides}
        config.save(payload, p)
        saved = json.loads(p.read_text(encoding="utf-8"))
        assert saved["host_mode"] == expected[0], overrides
        assert saved["sys_tcp_port"] == expected[1] and type(saved["sys_tcp_port"]) is int, overrides
        assert saved["ai_tcp_port"] == expected[2] and type(saved["ai_tcp_port"]) is int, overrides

    # Valid serial mode + custom ports preserved by save()
    p_ok = tmp_path / "save_ok.json"
    config.save({"board": "COM6", "host_mode": "serial", "sys_tcp_port": 9201, "ai_tcp_port": 9202}, p_ok)
    saved_ok = json.loads(p_ok.read_text(encoding="utf-8"))
    assert (saved_ok["host_mode"], saved_ok["sys_tcp_port"], saved_ok["ai_tcp_port"]) == ("serial", 9201, 9202)


# ======================== 2. LOOPBACK BIND & FACTORY ISOLATION (§3, §11.3, §11.4, §11.5, §11.10)
def test_listeners_bind_127_0_0_1_only_with_exclusiveaddruse_and_nodelay(sock_spy, tcp_bridge, clients):
    b, p_sys, p_ai = tcp_bridge()
    assert wait_tcp_ready(b)

    for port in (p_sys, p_ai):
        assert port not in FORBIDDEN_PORTS
        entries = sock_spy.bound_for(port)
        assert len(entries) == 1
        lsock, bind_addr, opts = entries[0]
        # §11.10: verify loopback strictly via getsockname()[0] == "127.0.0.1"
        assert bind_addr[0] == "127.0.0.1" and bind_addr[1] == port
        assert lsock.getsockname()[0] == "127.0.0.1" and lsock.getsockname()[1] == port
        assert lsock.getblocking() is False
        if hasattr(socket, "SO_EXCLUSIVEADDRUSE"):
            excl_opt = opts.get((socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE))
            assert excl_opt or lsock.getsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE) != 0

    c_sys = clients(p_sys)
    c_ai = clients(p_ai)
    assert wait_for(lambda: get(b.status(), "sys", "client") and get(b.status(), "ai", "client"))
    for port in (p_sys, p_ai):
        accepted = sock_spy.accepted_for(port)
        assert len(accepted) == 1
        conn, _ = accepted[0]
        assert conn.getblocking() is False
        assert conn.getsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY) != 0
    assert c_sys.getpeername() == ("127.0.0.1", p_sys)
    assert c_ai.getpeername() == ("127.0.0.1", p_ai)


def test_dict_without_host_mode_defaults_to_tcp_and_port_factory_only_opens_board(world, clients):
    """§11.3: plain dict without host_mode defaults to tcp; port_factory never opens sys/ai COMs."""
    p_sys, p_ai = free_ports(2)
    raw_cfg = {
        "board": "COM5",
        "sys": "COM21",
        "ai": "COM23",
        "autostart": True,
        "sys_tcp_port": p_sys,
        "ai_tcp_port": p_ai,
    }
    b = core.Bridge(raw_cfg, port_factory=world.factory, reconnect_interval=0.03)
    b.start()
    try:
        assert wait_tcp_ready(b)
        assert world.dev("COM5").open_count == 1
        assert world.dev("COM21").open_count == 0
        assert world.dev("COM23").open_count == 0

        c = clients(p_ai)
        c.sendall(b"ping\n")
        assert wait_for(lambda: world.dev("COM5").writes == [b"ping\n"])
    finally:
        b.stop()


# ============================================ 3. DATA ROUTING BOTH WAYS (§3, PHASE2B §4)
def test_app_lines_forwarded_to_board_intact_and_chunked_streams_do_not_mix(world, tcp_bridge, clients):
    b, p_sys, p_ai = tcp_bridge()
    assert wait_tcp_ready(b)
    c_sys = clients(p_sys)
    c_ai = clients(p_ai)

    # Real protocol payloads: feed v2 live + ~6 KB minute + CRLF, AIMonitor v1 ping + ~4 KB snapshot
    ai_pad = "x" * (4090 - len('{"v":1,"style":0,"p":[{"id":"claude","s":45,"w":60}],"pad":""}\n'))
    sys_lines = [
        b'{"k":"live","cpu":41.5,"gpu":55.0,"ram":16.3}\n',
        b'{"k":"live","cpu":42.0}\r\n',
        b'{"k":"minute","pad":"' + b"m" * 6000 + b'"}\n',
    ] + [b'{"k":"live","seq":%d}\n' % i for i in range(15)]
    ai_lines = [
        b"ping\n",
        b'{"v":1,"style":0,"p":[{"id":"claude","s":45,"w":60}]}\r\n',
        (f'{{"v":1,"style":0,"p":[{{"id":"claude","s":45,"w":60}}],"pad":"{ai_pad}"}}\n').encode("utf-8"),
    ] + [b'{"v":1,"p":[],"seq":%d}\n' % i for i in range(15)]

    def stream_chunks(sock, payload, seed):
        rnd = random.Random(seed)
        pos = 0
        while pos < len(payload):
            step = rnd.randint(1, 19)
            sock.sendall(payload[pos:pos + step])
            pos += step

    t0 = time.monotonic()
    ts = threading.Thread(target=stream_chunks, args=(c_sys, b"".join(sys_lines), 11))
    ta = threading.Thread(target=stream_chunks, args=(c_ai, b"".join(ai_lines), 22))
    ts.start()
    ta.start()
    ts.join()
    ta.join()

    total = len(sys_lines) + len(ai_lines)
    assert wait_for(lambda: len(world.dev("COM5").writes) == total, timeout=4.0)
    writes = list(world.dev("COM5").writes)
    for w in writes:
        assert w.endswith(b"\n") and w.count(b"\n") == 1
    assert [w for w in writes if w.startswith(b'{"k":')] == sys_lines
    assert [w for w in writes if not w.startswith(b'{"k":')] == ai_lines

    st = b.status()
    t1 = time.monotonic()
    assert get(st, "sys", "lines_in") == len(sys_lines)
    assert get(st, "ai", "lines_in") == len(ai_lines)
    assert get(st, "sys", "dropped") == 0 and get(st, "ai", "dropped") == 0
    assert t0 <= get(st, "sys", "last_rx") <= t1
    assert t0 <= get(st, "ai", "last_rx") <= t1


def test_tcp_host_to_board_line_limit_16384_passes_16385_dropped(world, tcp_bridge, clients):
    b, p_sys, _ = tcp_bridge()
    assert wait_tcp_ready(b)
    c_sys = clients(p_sys)

    prefix, suffix = b'{"k":"p","d":"', b'"}'
    exact = prefix + b"a" * (LIMIT - len(prefix) - len(suffix)) + suffix
    over = prefix + b"b" * (LIMIT + 1 - len(prefix) - len(suffix)) + suffix
    assert len(exact) == LIMIT and len(over) == LIMIT + 1
    after = b'{"k":"live","ok":1}\n'

    c_sys.sendall(exact + b"\n" + over + b"\n" + after)
    assert wait_for(lambda: len(world.dev("COM5").writes) == 2)
    assert world.dev("COM5").writes == [exact + b"\n", after]
    st = b.status()
    assert get(st, "sys", "dropped") == 1
    assert get(st, "sys", "lines_in") == 2


def test_board_replies_routed_to_right_app_client(world, tcp_bridge, clients):
    cmd_replies = []
    b, p_sys, p_ai = tcp_bridge(start=False)
    b.on_cmd_reply = lambda line: cmd_replies.append(
        line.decode("utf-8", "replace").strip() if isinstance(line, (bytes, bytearray)) else str(line).strip()
    )
    b.start()
    assert wait_tcp_ready(b)

    c_sys = clients(p_sys)
    c_ai = clients(p_ai)
    assert wait_for(lambda: get(b.status(), "sys", "client") and get(b.status(), "ai", "client"))

    board_stream = [
        (b"hello sysmon-esp feed2\r\n", "sys"),
        (b"hello aimonitor-cyd 1\r\n", "ai"),
        (b"pong aimonitor-cyd 1\r\n", "ai"),
        (b'{"k":"diag","rx":10,"err":0}\r\n', "sys"),
        (b"ok\r\n", "ai"),
        (b"err too_long\r\n", "ai"),
        (b"# nvs aura=1051\r\n", "sys"),
        (b"style 1\r\n", "ai"),
        (b"rotation 3\r\n", "ai"),
        (b"\r\n", "sys"),
        (b"cm wifi unset ssid=- ip=- rssi=-\n", "bridge"),
    ]
    for raw, _ in board_stream:
        world.dev("COM5").feed(raw)

    exp_sys = b"".join(r for r, dst in board_stream if dst == "sys")
    exp_ai = b"".join(r for r, dst in board_stream if dst == "ai")

    got_sys = recv_exact_bytes(c_sys, exp_sys)
    got_ai = recv_exact_bytes(c_ai, exp_ai)
    assert got_sys == exp_sys
    assert got_ai == exp_ai
    assert wait_for(lambda: cmd_replies == ["cm wifi unset ssid=- ip=- rssi=-"])

    st = b.status()
    assert get(st, "sys", "lines_out") == sum(1 for _, dst in board_stream if dst == "sys")
    assert get(st, "ai", "lines_out") == sum(1 for _, dst in board_stream if dst == "ai")


# ========================= 4. CLIENT REPLACEMENT & DISCONNECT (§3, §11.5)
def test_new_client_replaces_old_closes_old_and_drops_partial_line(world, sock_spy, tcp_bridge, clients):
    b, p_sys, _ = tcp_bridge()
    assert wait_tcp_ready(b)

    c1 = clients(p_sys)
    assert wait_for(lambda: get(b.status(), "sys", "client") is True)
    sent_c1 = b'{"k":"live","n":1}\n{"k":"stale_half_'
    c1.sendall(sent_c1)
    assert wait_for(
        lambda: world.dev("COM5").writes == [b'{"k":"live","n":1}\n']
        and sock_spy.recv_bytes(p_sys).endswith(b'{"k":"stale_half_')
    )
    assert len(world.dev("COM5").writes) == 1

    # Connecting c2 kicks out c1 and discards c1's unfinished partial line
    c2 = clients(p_sys)
    assert is_closed(c1, timeout=1.5)
    assert wait_for(lambda: get(b.status(), "sys", "client") is True)

    c2.sendall(b'{"k":"live","n":2}\n')
    assert wait_for(lambda: len(world.dev("COM5").writes) == 2)
    assert world.dev("COM5").writes[1] == b'{"k":"live","n":2}\n'

    world.dev("COM5").feed(b'{"k":"diag","ok":2}\r\n')
    assert recv_exact_bytes(c2, b'{"k":"diag","ok":2}\r\n') == b'{"k":"diag","ok":2}\r\n'

    # Rapid burst of multiple new clients keeps the newest one working
    c3 = clients(p_sys)
    c4 = clients(p_sys)
    c5 = clients(p_sys)
    assert is_closed(c2, timeout=1.5)
    assert is_closed(c3, timeout=1.5)
    assert is_closed(c4, timeout=1.5)
    c5.sendall(b'{"k":"live","n":5}\n')
    assert wait_for(lambda: world.dev("COM5").writes[-1] == b'{"k":"live","n":5}\n')


def test_client_disconnect_and_reset_keep_listener_for_immediate_reconnect(world, sock_spy, tcp_bridge, clients):
    """§11.5: EOF or TCP RST closes only the client (partial dropped); listener stays up without reconnect_interval delay."""
    b, _, p_ai = tcp_bridge(interval=5.0)  # huge interval proves listener does NOT go through _failed_side
    assert wait_tcp_ready(b)

    # 1) Graceful EOF after partial line
    c1 = clients(p_ai)
    assert wait_for(lambda: get(b.status(), "ai", "client") is True)
    c1.sendall(b"partial_without_nl")
    assert wait_for(lambda: sock_spy.recv_bytes(p_ai).endswith(b"partial_without_nl"))
    c1.close()

    assert wait_for(lambda: get(b.status(), "ai", "client") is False, timeout=1.0)
    st_mid = b.status()
    assert get(st_mid, "ai", "connected") is True
    assert get(st_mid, "ai", "error") is None

    t0 = time.monotonic()
    c2 = clients(p_ai)
    c2.sendall(b"ping\n")
    assert wait_for(lambda: world.dev("COM5").writes == [b"ping\n"], timeout=1.0)
    world.dev("COM5").feed(b"pong aimonitor-cyd 1\r\n")
    assert recv_exact_bytes(c2, b"pong aimonitor-cyd 1\r\n", timeout=1.0) == b"pong aimonitor-cyd 1\r\n"
    assert time.monotonic() - t0 < 1.5  # well below reconnect_interval=5.0

    # 2) Abrupt TCP RST (SO_LINGER with timeout 0)
    c2.sendall(b"half_rst_")
    assert wait_for(lambda: sock_spy.recv_bytes(p_ai).endswith(b"half_rst_"))
    try:
        c2.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("hh", 1, 0))
    except OSError:
        pass
    c2.close()

    assert wait_for(lambda: get(b.status(), "ai", "client") is False, timeout=1.0)
    assert get(b.status(), "ai", "connected") is True
    assert get(b.status(), "ai", "error") is None

    t1 = time.monotonic()
    c3 = clients(p_ai)
    c3.sendall(b'{"v":1,"p":[]}\n')
    assert wait_for(lambda: len(world.dev("COM5").writes) == 2, timeout=1.0)
    assert world.dev("COM5").writes[-1] == b'{"v":1,"p":[]}\n'
    assert time.monotonic() - t1 < 1.5


@pytest.mark.parametrize("exc_seq", [
    [ConnectionResetError(errno.ECONNRESET, "Connection reset by peer")],
    [OSError(errno.EPIPE, "Broken pipe")],
    [_would_block_error(), ConnectionResetError(errno.ECONNRESET, "Connection reset by peer")],
])
def test_client_send_error_closes_only_that_client_drops_buffers_and_keeps_listener(
    world, sock_spy, tcp_bridge, clients, exc_seq
):
    """§11.5: ConnectionResetError/OSError on client send() closes only that client, drops partial buffers, keeps listener & error=None."""
    b, p_sys, p_ai = tcp_bridge(interval=5.0)  # huge interval proves _failed_side is not triggered
    assert wait_tcp_ready(b)

    c_sys = clients(p_sys)
    c1_ai = clients(p_ai)
    assert wait_for(lambda: get(b.status(), "sys", "client") and get(b.status(), "ai", "client"))

    # Seed an unfinished inbound line on c1_ai and wait until the bridge has received it
    c1_ai.sendall(b"half_in_before_send_err_")
    assert wait_for(lambda: sock_spy.recv_bytes(p_ai).endswith(b"half_in_before_send_err_"))

    pending = list(exc_seq)

    def failing_send(_c, _d, _raw):
        exc = pending.pop(0) if len(pending) > 1 else pending[0]
        raise exc

    with sock_spy.lock:
        sock_spy.send_hooks[p_ai] = failing_send

    world.dev("COM5").feed(b"pong aimonitor-cyd 1\r\n")
    assert wait_for(lambda: get(b.status(), "ai", "client") is False, timeout=1.0)
    assert is_closed(c1_ai, timeout=1.0)

    # Only that client closes: AI listener stays up with error=None; SYS client & board unaffected
    st = b.status()
    assert get(st, "ai", "connected") is True
    assert get(st, "ai", "error") is None
    assert get(st, "sys", "connected") is True and get(st, "sys", "client") is True
    assert get(st, "board_connected") is True

    c_sys.sendall(b'{"k":"live","still_up":1}\n')
    assert wait_for(lambda: world.dev("COM5").writes == [b'{"k":"live","still_up":1}\n'])

    # Listener accepts a new AI client immediately (well under reconnect_interval=5.0) with clean buffers
    with sock_spy.lock:
        sock_spy.send_hooks.pop(p_ai, None)
    t0 = time.monotonic()
    c2_ai = clients(p_ai)
    c2_ai.sendall(b"ping\n")
    assert wait_for(lambda: len(world.dev("COM5").writes) == 2, timeout=1.0)
    assert world.dev("COM5").writes[-1] == b"ping\n"  # c1_ai's partial inbound buffer dropped
    world.dev("COM5").feed(b"ok\r\n")
    assert recv_exact_bytes(c2_ai, b"ok\r\n", timeout=1.0) == b"ok\r\n"  # c1_ai's unsent outbuf dropped
    assert time.monotonic() - t0 < 1.5


# ========================================= 5. NO CLIENT -> DROPPED COUNTED (§3)
def test_no_client_counts_dropped_on_target_side_and_does_not_replay(world, tcp_bridge, clients):
    b, p_sys, p_ai = tcp_bridge()
    assert wait_tcp_ready(b)

    # Connect sys only; ai has no client
    c_sys = clients(p_sys)
    assert wait_for(lambda: get(b.status(), "sys", "client") is True)
    assert get(b.status(), "ai", "client") is False

    world.dev("COM5").feed(b"pong aimonitor-cyd 1\r\nok\r\n" + b'{"k":"diag"}\r\n')
    assert recv_exact_bytes(c_sys, b'{"k":"diag"}\r\n') == b'{"k":"diag"}\r\n'
    assert wait_for(lambda: get(b.status(), "ai", "dropped") == 2)

    st = b.status()
    assert get(st, "ai", "lines_out") == 0
    assert get(st, "sys", "dropped") == 0
    assert get(st, "sys", "lines_out") == 1

    # Disconnect sys too -> sys replies also increment sys.dropped
    c_sys.close()
    assert wait_for(lambda: get(b.status(), "sys", "client") is False)
    world.dev("COM5").feed(b"# firmware log\r\n")
    assert wait_for(lambda: get(b.status(), "sys", "dropped") == 1)
    assert get(b.status(), "sys", "lines_out") == 1

    # Connecting ai later does NOT replay old dropped replies
    c_ai = clients(p_ai)
    assert wait_for(lambda: get(b.status(), "ai", "client") is True)
    world.dev("COM5").feed(b"style 0\r\n")
    assert recv_exact_bytes(c_ai, b"style 0\r\n") == b"style 0\r\n"


# ========================================= 6. PORT IN USE & RETRIES (§3, §11.4)
def test_port_in_use_sets_status_error_and_retries_until_freed(world, tcp_bridge, clients):
    blocker = _REAL_SOCKET(socket.AF_INET, socket.SOCK_STREAM)
    try:
        if hasattr(socket, "SO_EXCLUSIVEADDRUSE"):
            blocker.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        while True:
            blocker.bind(("127.0.0.1", 0))
            busy_port = blocker.getsockname()[1]
            if busy_port not in FORBIDDEN_PORTS:
                break
            blocker.close()
            blocker = _REAL_SOCKET(socket.AF_INET, socket.SOCK_STREAM)
            if hasattr(socket, "SO_EXCLUSIVEADDRUSE"):
                blocker.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        blocker.listen(1)

        p_ai = free_ports(1)
        while p_ai == busy_port:
            p_ai = free_ports(1)

        b, _, _ = tcp_bridge(sys_port=busy_port, ai_port=p_ai, interval=0.04)
        assert wait_for(
            lambda: get(b.status(), "board_connected")
            and get(b.status(), "ai", "connected")
            and get(b.status(), "sys", "error") is not None
        )
        st = b.status()
        assert get(st, "sys", "error") == f"port {busy_port} in use"
        assert get(st, "sys", "connected") is False
        assert get(st, "sys", "client") is False

        # AI side and board work normally despite sys port collision
        c_ai = clients(p_ai)
        c_ai.sendall(b"ping\n")
        assert wait_for(lambda: world.dev("COM5").writes == [b"ping\n"])
        world.dev("COM5").feed(b"pong aimonitor-cyd 1\r\n")
        assert recv_exact_bytes(c_ai, b"pong aimonitor-cyd 1\r\n") == b"pong aimonitor-cyd 1\r\n"

        # Release the port -> Bridge retries and binds successfully
        blocker.close()
        blocker = None
        assert wait_for(lambda: get(b.status(), "sys", "connected") is True, timeout=2.0)
        assert get(b.status(), "sys", "error") is None

        c_sys = clients(busy_port)
        c_sys.sendall(b'{"k":"live"}\n')
        assert wait_for(lambda: b'{"k":"live"}\n' in world.dev("COM5").writes)
    finally:
        if blocker is not None:
            blocker.close()


@pytest.mark.parametrize("err_no,winerr", [
    (errno.EADDRINUSE, 10048),
    (errno.EACCES, 10013),
])
def test_port_in_use_both_winerror_10048_and_10013_report_port_in_use_and_retry(
    sock_spy, tcp_bridge, err_no, winerr
):
    """§11.4: both WinError 10048 and 10013 map to 'port <n> in use' and recover on retry."""
    p_sys, p_ai = free_ports(2)
    release = threading.Event()
    with sock_spy.lock:
        sock_spy.bind_errors[p_ai] = (
            lambda: None if release.is_set() else _win_oserror(err_no, "address unavailable", winerr)
        )
    b, _, _ = tcp_bridge(sys_port=p_sys, ai_port=p_ai, interval=0.03)
    assert wait_for(lambda: get(b.status(), "ai", "error") == f"port {p_ai} in use")
    assert get(b.status(), "ai", "connected") is False
    release.set()
    assert wait_for(lambda: get(b.status(), "ai", "connected") is True, timeout=2.0)
    assert get(b.status(), "ai", "error") is None


# =============================== 7. STATUS FIELDS & OVERALL_COLOR (§11.6)
def test_status_fields_in_tcp_mode_lifecycle(tcp_bridge, clients):
    b, p_sys, p_ai = tcp_bridge(start=False)
    st0 = b.status()
    for name, expected_port in (("sys", p_sys), ("ai", p_ai)):
        s = get(st0, name)
        assert get(s, "mode") == "tcp"
        assert get(s, "port") == expected_port and type(get(s, "port")) is int
        assert get(s, "connected") is False
        assert get(s, "client") is False
        assert get(s, "error") is None
        assert get(s, "lines_in") == 0 and get(s, "lines_out") == 0 and get(s, "dropped") == 0
        assert get(s, "last_rx") is None

    b.start()
    assert wait_tcp_ready(b)
    st_up = b.status()
    assert get(st_up, "sys", "mode") == "tcp" and get(st_up, "ai", "mode") == "tcp"
    assert get(st_up, "sys", "connected") is True and get(st_up, "sys", "client") is False
    assert get(st_up, "ai", "connected") is True and get(st_up, "ai", "client") is False

    c_sys = clients(p_sys)
    assert wait_for(lambda: get(b.status(), "sys", "client") is True)
    assert get(b.status(), "ai", "client") is False

    c_sys.close()
    assert wait_for(lambda: get(b.status(), "sys", "client") is False)
    assert get(b.status(), "sys", "connected") is True

    b.stop()
    st_end = b.status()
    assert get(st_end, "sys", "connected") is False and get(st_end, "sys", "client") is False
    assert get(st_end, "ai", "connected") is False and get(st_end, "ai", "client") is False


def _tcp_side(port=19001, connected=True, client=False, last_rx=None, error=None):
    return {
        "mode": "tcp",
        "port": port,
        "connected": connected,
        "client": client,
        "error": error,
        "lines_in": 0,
        "lines_out": 0,
        "dropped": 0,
        "last_rx": last_rx,
    }


def _tcp_st(running=True, board=True, sys_=None, ai=None):
    return {
        "running": running,
        "board_connected": board,
        "board_error": None,
        "board_dropped": 0,
        "sys": sys_ if sys_ is not None else _tcp_side(19001),
        "ai": ai if ai is not None else _tcp_side(19002),
    }


def test_is_active_tcp_side_uses_client_and_120s_window():
    """§11.12: core.is_active for mode=='tcp' uses 'client' (not 'open') and requires last_rx <= 120 s."""
    now = 1000.0

    # client False + recent last_rx -> False (even if connected=True or open=True)
    assert core.is_active(_tcp_side(client=False, last_rx=now), now) is False
    assert core.is_active(_tcp_side(client=False, last_rx=now - 1.0), now) is False
    assert core.is_active(_tcp_side(client=False, last_rx=now - 120.0), now) is False
    assert core.is_active({**_tcp_side(client=False, last_rx=now - 1.0), "open": True}, now) is False

    # client True + no last_rx -> False
    assert core.is_active(_tcp_side(client=True, last_rx=None), now) is False

    # client True + last_rx <= 120 s -> True (without 'open' key, or even if open=False)
    assert core.is_active(_tcp_side(client=True, last_rx=now), now) is True
    assert core.is_active(_tcp_side(client=True, last_rx=now - 5.0), now) is True
    assert core.is_active(_tcp_side(client=True, last_rx=now - 120.0), now) is True
    assert core.is_active({**_tcp_side(client=True, last_rx=now - 120.0), "open": False}, now) is True

    # client True + last_rx > 120 s -> False
    assert core.is_active(_tcp_side(client=True, last_rx=now - 120.001), now) is False
    assert core.is_active(_tcp_side(client=True, last_rx=now - 121.0), now) is False
    assert core.is_active(_tcp_side(client=True, last_rx=now - 600.0), now) is False


def test_overall_color_tcp_rules_pure_and_live(world, tcp_bridge, clients):
    now = 1000.0
    # Red when stopped or board disconnected, even with active clients
    assert core.overall_color(
        _tcp_st(running=False, sys_=_tcp_side(client=True, last_rx=now - 1)), now
    ) == "red"
    assert core.overall_color(
        _tcp_st(board=False, ai=_tcp_side(19002, client=True, last_rx=now - 1)), now
    ) == "red"

    # Both listeners up, neither has client -> 0 configured sides -> yellow
    assert core.overall_color(_tcp_st(), now) == "yellow"

    # Only AI has client; SYS has no client and no error -> SYS does NOT force yellow (§11.6)
    assert core.overall_color(
        _tcp_st(sys_=_tcp_side(19001, client=False), ai=_tcp_side(19002, client=True, last_rx=None)), now
    ) == "yellow"
    assert core.overall_color(
        _tcp_st(sys_=_tcp_side(19001, client=False), ai=_tcp_side(19002, client=True, last_rx=now - 1)), now
    ) == "green"
    assert core.overall_color(
        _tcp_st(sys_=_tcp_side(19001, client=False), ai=_tcp_side(19002, client=True, last_rx=now - 120.0)), now
    ) == "green"
    assert core.overall_color(
        _tcp_st(sys_=_tcp_side(19001, client=False), ai=_tcp_side(19002, client=True, last_rx=now - 120.1)), now
    ) == "yellow"

    # Symmetric: only SYS has active client, AI has no client and no error -> green
    assert core.overall_color(
        _tcp_st(sys_=_tcp_side(19001, client=True, last_rx=now - 2), ai=_tcp_side(19002, client=False)), now
    ) == "green"

    # Both have clients: both active -> green; one idle/stale -> yellow
    assert core.overall_color(
        _tcp_st(
            sys_=_tcp_side(19001, client=True, last_rx=now - 5),
            ai=_tcp_side(19002, client=True, last_rx=now - 10),
        ),
        now,
    ) == "green"
    assert core.overall_color(
        _tcp_st(
            sys_=_tcp_side(19001, client=True, last_rx=now - 5),
            ai=_tcp_side(19002, client=True, last_rx=None),
        ),
        now,
    ) == "yellow"
    assert core.overall_color(
        _tcp_st(
            sys_=_tcp_side(19001, client=True, last_rx=now - 5),
            ai=_tcp_side(19002, client=True, last_rx=now - 125),
        ),
        now,
    ) == "yellow"

    # Client disconnected -> no longer counts as configured even if last_rx was recent
    assert core.overall_color(
        _tcp_st(sys_=_tcp_side(19001, client=False, last_rx=now - 1), ai=_tcp_side(19002, client=False)), now
    ) == "yellow"

    # Side with error -> yellow even when the other side has an active client (§11.6)
    assert core.overall_color(
        _tcp_st(
            sys_=_tcp_side(19001, connected=False, client=False, error="port 19001 in use"),
            ai=_tcp_side(19002, client=True, last_rx=now - 1),
        ),
        now,
    ) == "yellow"

    # Live Bridge transitions
    b, _, p_ai = tcp_bridge(start=False)
    assert core.overall_color(b.status(), time.monotonic()) == "red"
    b.start()
    assert wait_tcp_ready(b)
    assert core.overall_color(b.status(), time.monotonic()) == "yellow"

    c_ai = clients(p_ai)
    assert wait_for(lambda: get(b.status(), "ai", "client") is True)
    assert core.overall_color(b.status(), time.monotonic()) == "yellow"

    c_ai.sendall(b"ping\n")
    assert wait_for(lambda: get(b.status(), "ai", "lines_in") == 1)
    assert core.overall_color(b.status(), time.monotonic()) == "green"

    c_ai.close()
    assert wait_for(lambda: get(b.status(), "ai", "client") is False)
    assert core.overall_color(b.status(), time.monotonic()) == "yellow"


# ==================== 8. NON-BLOCKING WRITES & STALLED CLIENT (§3, §11.2)
def test_partial_nonblocking_write_buffered_and_flushed_without_loss(world, sock_spy, tcp_bridge, clients):
    b, _, p_ai = tcp_bridge()
    assert wait_tcp_ready(b)

    state = {"step": 0}

    def flaky_send(_conn, data, raw_send):
        state["step"] += 1
        if state["step"] == 1:
            return raw_send(bytes(data)[:5])
        if state["step"] == 2:
            raise _would_block_error()
        return raw_send(data)

    with sock_spy.lock:
        sock_spy.send_hooks[p_ai] = flaky_send

    c_ai = clients(p_ai)
    assert wait_for(lambda: get(b.status(), "ai", "client") is True)
    expected = b"pong aimonitor-cyd 1\r\n"
    world.dev("COM5").feed(expected)
    assert recv_exact_bytes(c_ai, expected, timeout=2.0) == expected


def test_stalled_client_does_not_block_bridge_and_closes_after_2s(world, sock_spy, tcp_bridge, clients):
    """§11.2: when a client cannot be written to for >2s, other side & board keep flowing and client closes at ~2s."""
    b, p_sys, p_ai = tcp_bridge()
    assert wait_tcp_ready(b)

    with sock_spy.lock:
        sock_spy.send_hooks[p_ai] = lambda _c, _d, _raw: (_ for _ in ()).throw(_would_block_error())

    healthy_sys = clients(p_sys)
    stalled_ai = clients(p_ai)
    assert wait_for(lambda: get(b.status(), "sys", "client") and get(b.status(), "ai", "client"))

    # Trigger an unsent 22-byte reply on AI (well below the 64 KB buffer cap)
    t0 = time.monotonic()
    world.dev("COM5").feed(b"pong aimonitor-cyd 1\r\n")
    time.sleep(0.15)
    # Must still be buffered (< 2 s), not closed on first EWOULDBLOCK
    assert get(b.status(), "ai", "client") is True

    # While AI write is stalled, SYS <-> board must flow promptly without waiting 2 s
    t_flow = time.monotonic()
    for i in range(3):
        healthy_sys.sendall(b'{"k":"live","i":%d}\n' % i)
    assert wait_for(lambda: len(world.dev("COM5").writes) == 3, timeout=0.6)
    world.dev("COM5").feed(b'{"k":"diag","seq":1}\r\n{"k":"diag","seq":2}\r\n')
    assert recv_exact_bytes(
        healthy_sys, b'{"k":"diag","seq":1}\r\n{"k":"diag","seq":2}\r\n', timeout=0.6
    ) == b'{"k":"diag","seq":1}\r\n{"k":"diag","seq":2}\r\n'
    assert time.monotonic() - t_flow < 1.0

    # Stalled AI client is closed once the ~2 s write stall timeout expires
    assert wait_for(lambda: get(b.status(), "ai", "client") is False, timeout=3.5)
    dt = time.monotonic() - t0
    assert 1.5 <= dt < 3.6
    assert is_closed(stalled_ai, timeout=1.0)
    assert get(b.status(), "ai", "connected") is True
    assert get(b.status(), "ai", "error") is None
    assert get(b.status(), "board_connected") is True

    # Listener still accepts a fresh AI client immediately once sends stop blocking
    with sock_spy.lock:
        sock_spy.send_hooks.pop(p_ai, None)
    fresh_ai = clients(p_ai)
    fresh_ai.sendall(b"ping\n")
    assert wait_for(lambda: world.dev("COM5").writes[-1] == b"ping\n")
    world.dev("COM5").feed(b"ok\r\n")
    assert recv_exact_bytes(fresh_ai, b"ok\r\n") == b"ok\r\n"


def test_client_outbound_buffer_64kb_cap_closes_client_before_stall_timeout(
    world, sock_spy, tcp_bridge, clients
):
    """§11.2: exceeding the 64 KB per-client outbound buffer closes that client immediately (<1.5s, before 2s stall)."""
    b, p_sys, p_ai = tcp_bridge()
    assert wait_tcp_ready(b)

    with sock_spy.lock:
        sock_spy.send_hooks[p_ai] = lambda _c, _d, _raw: (_ for _ in ()).throw(_would_block_error())

    healthy_sys = clients(p_sys)
    capped_ai = clients(p_ai)
    assert wait_for(lambda: get(b.status(), "sys", "client") and get(b.status(), "ai", "client"))

    line_4k = b"ok " + b"x" * 4000 + b"\r\n"  # 4005 bytes -> routes to ai
    t0 = time.monotonic()

    # 8 lines (~32 KB) stay below the 64 KB cap -> client must remain open
    world.dev("COM5").feed(line_4k * 8 + b'{"k":"diag","mid":1}\r\n')
    assert recv_exact_bytes(
        healthy_sys, b'{"k":"diag","mid":1}\r\n', timeout=0.8
    ) == b'{"k":"diag","mid":1}\r\n'
    assert get(b.status(), "ai", "client") is True

    # 12 more lines -> 20 lines total (~80 KB > 64 KB) must close the client well before the 2s stall timer
    world.dev("COM5").feed(line_4k * 12)
    assert wait_for(lambda: get(b.status(), "ai", "client") is False, timeout=1.2)
    assert time.monotonic() - t0 < 1.5
    assert is_closed(capped_ai, timeout=1.0)

    # Other side, board, and AI listener remain healthy without error
    st = b.status()
    assert get(st, "ai", "connected") is True
    assert get(st, "ai", "error") is None
    assert get(st, "sys", "client") is True
    assert get(st, "board_connected") is True

    # Fresh AI client works immediately once send stops blocking (and old outbuf was discarded)
    with sock_spy.lock:
        sock_spy.send_hooks.pop(p_ai, None)
    fresh_ai = clients(p_ai)
    world.dev("COM5").feed(b"ok\r\n")
    assert recv_exact_bytes(fresh_ai, b"ok\r\n", timeout=1.0) == b"ok\r\n"


def test_never_reading_client_flood_closes_via_buffer_limit_without_blocking(world, tcp_bridge, clients):
    """End-to-end with real OS sockets: flooding a client that never reads does not stall healthy sides or board."""
    b, p_sys, p_ai = tcp_bridge()
    assert wait_tcp_ready(b)

    healthy_sys = clients(p_sys)
    stalled_ai = clients(p_ai, rcvbuf=4096)  # never calls recv()
    assert wait_for(lambda: get(b.status(), "sys", "client") and get(b.status(), "ai", "client"))

    chunk = b"ok " + b"x" * 4000 + b"\r\n"
    for _ in range(350):  # ~1.4 MB > OS socket buffers + 64 KB per-client cap
        world.dev("COM5").feed(chunk)
    world.dev("COM5").feed(b'{"k":"diag","after_flood":1}\r\n')
    healthy_sys.sendall(b'{"k":"live","ok":1}\n')

    assert recv_exact_bytes(
        healthy_sys, b'{"k":"diag","after_flood":1}\r\n', timeout=3.5
    ) == b'{"k":"diag","after_flood":1}\r\n'
    assert wait_for(lambda: world.dev("COM5").writes == [b'{"k":"live","ok":1}\n'], timeout=2.0)
    assert wait_for(lambda: get(b.status(), "ai", "client") is False, timeout=3.5)
    assert get(b.status(), "ai", "connected") is True
    assert get(b.status(), "board_connected") is True
    assert is_closed(stalled_ai, timeout=1.5)


# ================== 9. STOP, RECONFIGURE & PAUSE_BOARD (§3, §11.4)
def test_stop_closes_listeners_and_clients_fast_and_releases_ports(world, tcp_bridge, clients):
    b, p_sys, p_ai = tcp_bridge()
    assert wait_tcp_ready(b)
    c_sys = clients(p_sys)
    c_ai = clients(p_ai)
    assert wait_for(lambda: get(b.status(), "sys", "client") and get(b.status(), "ai", "client"))

    t0 = time.monotonic()
    b.stop()
    assert time.monotonic() - t0 < 1.0

    st = b.status()
    assert get(st, "running") is False
    assert get(st, "board_connected") is False
    assert get(st, "sys", "connected") is False and get(st, "sys", "client") is False
    assert get(st, "ai", "connected") is False and get(st, "ai", "client") is False
    assert is_closed(c_sys, timeout=1.0)
    assert is_closed(c_ai, timeout=1.0)
    assert can_bind_exclusive(p_sys)
    assert can_bind_exclusive(p_ai)

    # Restarting re-binds cleanly
    b.start()
    assert wait_tcp_ready(b)
    c_ai2 = clients(p_ai)
    c_ai2.sendall(b"ping\n")
    assert wait_for(lambda: world.dev("COM5").writes == [b"ping\n"])


def test_reconfigure_changing_ports_or_host_mode_closes_old_listeners_and_clients(
    world, tmp_path, tcp_bridge, clients
):
    p_sys1, p_ai1, p_sys2, p_ai2 = free_ports(4)
    b, _, _ = tcp_bridge(sys_port=p_sys1, ai_port=p_ai1)
    assert wait_tcp_ready(b)
    c_sys1 = clients(p_sys1)
    c_ai1 = clients(p_ai1)
    assert wait_for(lambda: get(b.status(), "sys", "client") and get(b.status(), "ai", "client"))

    # 1) Change both TCP ports -> old clients & old listeners closed, new listeners up
    t0 = time.monotonic()
    b.reconfigure(make_cfg(
        tmp_path, board="COM5", host_mode="tcp", sys_tcp_port=p_sys2, ai_tcp_port=p_ai2,
    ))
    assert time.monotonic() - t0 < 1.0
    assert is_closed(c_sys1, timeout=1.0)
    assert is_closed(c_ai1, timeout=1.0)
    assert wait_for(lambda: can_bind_exclusive(p_sys1) and can_bind_exclusive(p_ai1), timeout=1.0)
    assert wait_tcp_ready(b)
    assert get(b.status(), "sys", "port") == p_sys2 and get(b.status(), "ai", "port") == p_ai2

    c_sys2 = clients(p_sys2)
    c_ai2 = clients(p_ai2)
    assert wait_for(lambda: get(b.status(), "sys", "client") and get(b.status(), "ai", "client"))
    c_sys2.sendall(b'{"k":"live"}\n')
    assert wait_for(lambda: world.dev("COM5").writes == [b'{"k":"live"}\n'])

    # 2) Reconfigure from host_mode="tcp" to host_mode="serial" -> closes TCP listeners & clients
    b.reconfigure(make_cfg(
        tmp_path, board="COM5", host_mode="serial", sys="COM21", ai="COM23",
        sys_tcp_port=p_sys2, ai_tcp_port=p_ai2,
    ))
    assert is_closed(c_sys2, timeout=1.0)
    assert is_closed(c_ai2, timeout=1.0)
    assert wait_for(lambda: can_bind_exclusive(p_sys2) and can_bind_exclusive(p_ai2), timeout=1.0)
    assert wait_for(lambda: get(b.status(), "sys", "open") and get(b.status(), "ai", "open"))
    world.dev("COM23").feed(b"ping\n")
    assert wait_for(lambda: b"ping\n" in world.dev("COM5").writes)


def test_reconfigure_changing_only_board_settings_keeps_same_listeners(
    world, tmp_path, sock_spy, tcp_bridge, clients
):
    """§11.4: changing only board settings must NOT close/reopen TCP listeners (or drop connected clients)."""
    world.dev("COM6")
    b, p_sys, p_ai = tcp_bridge()
    assert wait_tcp_ready(b)

    c_sys = clients(p_sys)
    c_ai = clients(p_ai)
    assert wait_for(lambda: get(b.status(), "sys", "client") and get(b.status(), "ai", "client"))
    c_sys.sendall(b'{"k":"live","board":5}\n')
    assert wait_for(lambda: world.dev("COM5").writes == [b'{"k":"live","board":5}\n'])

    sys_binds_before = sock_spy.bound_for(p_sys)
    ai_binds_before = sock_spy.bound_for(p_ai)
    assert len(sys_binds_before) == 1 and len(ai_binds_before) == 1
    ls_sys = sys_binds_before[0][0]
    ls_ai = ai_binds_before[0][0]

    # Reconfigure ONLY board ("COM5" -> "COM6"); host_mode and TCP ports unchanged
    b.reconfigure(make_cfg(
        tmp_path, board="COM6", host_mode="tcp", sys_tcp_port=p_sys, ai_tcp_port=p_ai,
    ))
    assert wait_for(lambda: world.dev("COM6").is_open_now and get(b.status(), "board_connected"))
    assert world.dev("COM5").is_open_now is False

    # Same listener sockets kept (never closed or re-bound)
    assert len(sock_spy.bound_for(p_sys)) == 1
    assert len(sock_spy.bound_for(p_ai)) == 1
    assert ls_sys.fileno() != -1 and ls_sys.getsockname() == ("127.0.0.1", p_sys)
    assert ls_ai.fileno() != -1 and ls_ai.getsockname() == ("127.0.0.1", p_ai)

    # Existing clients remain connected and immediately route through the new board COM6
    assert get(b.status(), "sys", "client") is True and get(b.status(), "ai", "client") is True
    c_sys.sendall(b'{"k":"live","board":6}\n')
    assert wait_for(lambda: world.dev("COM6").writes == [b'{"k":"live","board":6}\n'])
    world.dev("COM6").feed(b"ok\r\n")
    assert recv_exact_bytes(c_ai, b"ok\r\n") == b"ok\r\n"

    # Changing only ONE side's port reopens only that side's listener, keeping the other side's listener
    p_sys_new = free_ports(1)
    while p_sys_new in (p_sys, p_ai):
        p_sys_new = free_ports(1)
    b.reconfigure(make_cfg(
        tmp_path, board="COM6", host_mode="tcp", sys_tcp_port=p_sys_new, ai_tcp_port=p_ai,
    ))
    assert is_closed(c_sys, timeout=1.0)
    assert wait_for(lambda: get(b.status(), "sys", "port") == p_sys_new and get(b.status(), "sys", "connected"))
    assert len(sock_spy.bound_for(p_ai)) == 1
    assert ls_ai.fileno() != -1
    assert get(b.status(), "ai", "client") is True
    world.dev("COM6").feed(b"pong aimonitor-cyd 1\r\n")
    assert recv_exact_bytes(c_ai, b"pong aimonitor-cyd 1\r\n") == b"pong aimonitor-cyd 1\r\n"


def test_pause_board_leaves_tcp_listeners_up_and_counts_drops(world, tcp_bridge, clients):
    """§3 + PHASE3 §11.6: pause_board leaves TCP server & clients running and counts dropped per side."""
    b, p_sys, p_ai = tcp_bridge()
    assert wait_tcp_ready(b)

    c_sys = clients(p_sys)
    assert wait_for(lambda: get(b.status(), "sys", "client") is True)
    c_sys.sendall(b'{"k":"live","pre":1}\n')
    assert wait_for(lambda: world.dev("COM5").writes == [b'{"k":"live","pre":1}\n'])

    b.pause_board()
    assert world.dev("COM5").is_open_now is False
    st_paused = b.status()
    assert get(st_paused, "running") is True
    assert get(st_paused, "board_connected") is False
    assert get(st_paused, "sys", "connected") is True and get(st_paused, "sys", "client") is True
    assert get(st_paused, "ai", "connected") is True

    # Apps can still connect while board is paused
    c_ai = clients(p_ai)
    assert wait_for(lambda: get(b.status(), "ai", "client") is True)

    c_sys.sendall(b'{"k":"live","drop":1}\n{"k":"live","drop":2}\n')
    c_ai.sendall(b"ping\n")
    assert wait_for(
        lambda: get(b.status(), "sys", "dropped") == 2 and get(b.status(), "ai", "dropped") == 1
    )
    st_mid = b.status()
    assert get(st_mid, "sys", "lines_in") == 1  # unchanged while paused
    assert get(st_mid, "ai", "lines_in") == 0
    assert get(st_mid, "board_dropped") == 0
    assert len(world.dev("COM5").writes) == 1

    b.resume_board()
    assert wait_for(lambda: get(b.status(), "board_connected") is True)
    time.sleep(0.06)
    assert len(world.dev("COM5").writes) == 1  # dropped lines not replayed

    c_ai.sendall(b"ping\n")
    assert wait_for(lambda: world.dev("COM5").writes[-1] == b"ping\n")
    world.dev("COM5").feed(b"pong aimonitor-cyd 1\r\n")
    assert recv_exact_bytes(c_ai, b"pong aimonitor-cyd 1\r\n") == b"pong aimonitor-cyd 1\r\n"
