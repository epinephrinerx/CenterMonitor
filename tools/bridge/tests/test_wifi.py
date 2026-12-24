"""PHASE4 §6 + §11.4/9/12: cm replies, send_cmd, TCP board transport, config.

Written from docs/specs/PHASE4.md only (implementation not read). ASSUMED names:
  routing.route_reply(b"cm ...") -> "bridge"
  Bridge.on_cmd_reply  attribute (callable taking the line; bytes or str accepted)
  Bridge.send_cmd(obj) -> bool ; uses Bridge._board_write_lock (existing PHASE2B name)
  wifi mode is driven only through config: board_mode="wifi", board_host, board_tcp_port;
  the Bridge builds the TCP endpoint itself (port_factory still serves sys/ai fakes).
Not tested: keepalive socket options. core.CONNECT_TIMEOUT is monkeypatched. No 120 s no-data rule (§11.15).
"""
import json
import logging
import socket
import threading
import time

import pytest

from tools.bridge import config, core, routing

from conftest import get, make_cfg, wait_for

PASSWORD = "s3cretPassw0rd-XYZ"


def _text(x):
    return x.decode("utf-8", "replace") if isinstance(x, (bytes, bytearray)) else str(x)


# ------------------------------------------------------------- route_reply
@pytest.mark.parametrize("line", [
    b"cm wifi_set ok\n", b"cm wifi_set err bad_args\r\n", b"cm wifi connected 192.168.1.5\n",
    b"cm wifi failed auth\n", b"cm err unknown\n", b"cm err usb_only\n",
    b"cm wifi connected ssid=a ip=1.2.3.4 rssi=-50",
    b"  cm wifi_forget ok\n", b"\tcm wifi_forget ok\r\n", b"cm x",
])
def test_cm_lines_route_to_bridge(line):
    assert routing.route_reply(line) == "bridge"


@pytest.mark.parametrize("line,expected", [
    (b"cmx wifi\n", "ai"), (b"cmd foo\n", "ai"), (b"xcm wifi\n", "ai"), (b"CM wifi\n", "ai"),
    (b'{"cm":"x"}\n', "sys"), (b"# cm wifi\n", "sys"), (b"hello sysmon-esp feed2\n", "sys"),
    (b"hello aimonitor-cyd 1\n", "ai"), (b"err too_long\n", "ai"), (b"\n", "sys"),
])
def test_other_lines_unchanged(line, expected):
    assert routing.route_reply(line) == expected


# ------------------------------------------------------------- bridge helpers
def _lines_of(dev):
    return dev.written()


def test_cm_reply_delivered_to_callback_not_forwarded(world, running):
    got = []
    b = running(start=False)
    b.on_cmd_reply = lambda line: got.append(_text(line))
    b.start()
    assert wait_for(lambda: b.status()["board_connected"])
    world.dev("COM5").feed(b"cm wifi connected 192.168.1.5\n")
    assert wait_for(lambda: len(got) == 1)
    assert got[0].strip() == "cm wifi connected 192.168.1.5"
    # a normal line afterwards still routes, proving the pump ran past the cm line
    world.dev("COM5").feed(b'{"k":"diag"}\n')
    assert wait_for(lambda: world.dev("COM21").written() != b"")
    time.sleep(0.1)
    assert b"cm " not in world.dev("COM21").written()
    assert b"cm " not in world.dev("COM23").written()
    assert len(got) == 1


def test_cm_reply_without_callback_is_dropped_quietly(world, running):
    b = running()
    assert wait_for(lambda: b.status()["board_connected"])
    world.dev("COM5").feed(b"cm wifi_forget ok\n")
    world.dev("COM5").feed(b'{"k":"diag"}\n')
    assert wait_for(lambda: world.dev("COM21").written() != b"")
    assert b"cm " not in world.dev("COM21").written() + world.dev("COM23").written()
    assert b.status()["running"]


def test_callback_exception_does_not_kill_bridge(world, running):
    b = running(start=False)

    def boom(_line):
        raise RuntimeError("ui bug")

    b.on_cmd_reply = boom
    b.start()
    assert wait_for(lambda: b.status()["board_connected"])
    world.dev("COM5").feed(b"cm err unknown\n")
    world.dev("COM5").feed(b'{"k":"diag"}\n')
    assert wait_for(lambda: world.dev("COM21").written() != b"")


# ------------------------------------------------------------- send_cmd
def test_send_cmd_writes_one_json_line_usb(world, running):
    b = running()
    assert wait_for(lambda: b.status()["board_connected"])
    obj = {"cm": "wifi_set", "ssid": "Home Net", "pass": PASSWORD}
    assert b.send_cmd(obj) is True
    data = world.dev("COM5").written()
    assert data.endswith(b"\n") and data.count(b"\n") == 1
    assert json.loads(data) == obj
    assert b.send_cmd({"cm": "wifi_status"}) is True
    lines = world.dev("COM5").written().splitlines()
    assert json.loads(lines[-1]) == {"cm": "wifi_status"}


def test_send_cmd_false_before_start_and_when_board_down(world, running):
    b = running(start=False)
    assert b.send_cmd({"cm": "wifi_status"}) is False
    world.dev("COM5").available = False
    b.start()
    time.sleep(0.15)
    assert b.send_cmd({"cm": "wifi_status"}) is False
    assert world.dev("COM5").written() == b""


def test_send_cmd_false_after_stop_and_while_paused(world, running):
    b = running()
    assert wait_for(lambda: b.status()["board_connected"])
    b.pause_board()
    assert b.send_cmd({"cm": "wifi_status"}) is False
    b.resume_board()
    assert wait_for(lambda: b.status()["board_connected"])
    assert b.send_cmd({"cm": "wifi_status"}) is True
    b.stop()
    assert b.send_cmd({"cm": "wifi_status"}) is False


def test_send_cmd_false_in_wifi_mode(world, tmp_path):
    cfg = make_cfg(tmp_path, board_mode="wifi", board_host="127.0.0.1", board_tcp_port=1, host_mode="serial")
    b = core.Bridge(cfg, port_factory=world.factory, reconnect_interval=0.05)
    b.start()
    try:
        time.sleep(0.15)
        assert b.send_cmd({"cm": "wifi_status"}) is False
    finally:
        b.stop()
    assert world.dev("COM5").written() == b""     # never fell back to the serial board


def test_send_cmd_uses_board_write_lock(world, running):
    b = running()
    assert wait_for(lambda: b.status()["board_connected"])
    done = threading.Event()
    result = []

    def call():
        result.append(b.send_cmd({"cm": "wifi_status"}))
        done.set()

    with b._board_write_lock:
        t = threading.Thread(target=call, daemon=True)
        t.start()
        assert not done.wait(0.3), "send_cmd wrote without taking the board write lock"
        assert world.dev("COM5").written() == b""
    assert done.wait(2.0)
    assert result == [True]
    assert json.loads(world.dev("COM5").written()) == {"cm": "wifi_status"}


def test_send_cmd_never_logs_payload(world, running, caplog, capsys):
    caplog.set_level(logging.DEBUG)
    b = running()
    assert wait_for(lambda: b.status()["board_connected"])
    obj = {"cm": "wifi_set", "ssid": "SecretSSID-Name", "pass": PASSWORD}
    assert b.send_cmd(obj) is True
    world.dev("COM5").fail_write = OSError("write failed")
    b.send_cmd(obj)                                   # failure path must not log it either
    b.stop()
    out = capsys.readouterr()
    blob = caplog.text + out.out + out.err
    assert PASSWORD not in blob
    assert "SecretSSID-Name" not in blob
    assert PASSWORD not in repr(b.status())


def test_password_not_in_status_or_config(world, running, tmp_path):
    b = running()
    assert wait_for(lambda: b.status()["board_connected"])
    b.send_cmd({"cm": "wifi_set", "ssid": "n", "pass": PASSWORD})
    assert PASSWORD not in json.dumps(b.status(), default=str)
    assert PASSWORD not in json.dumps(b.config, default=str)


# ------------------------------------------------------------- TCP board transport
class FakeBoardServer:
    """Local TCP server standing in for the board's port 7777."""

    def __init__(self):
        self.sock = socket.socket()
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(("127.0.0.1", 0))
        self.sock.listen(4)
        self.sock.settimeout(0.05)
        self.port = self.sock.getsockname()[1]
        self.conns = []
        self.received = bytearray()
        self.accepts = 0
        self._stop = False
        self._lock = threading.Lock()
        self._t = threading.Thread(target=self._run, daemon=True)
        self._t.start()

    def _run(self):
        while not self._stop:
            try:
                c, _ = self.sock.accept()
                c.settimeout(0.02)
                with self._lock:
                    self.conns.append(c)
                    self.accepts += 1
            except (socket.timeout, OSError):
                pass
            with self._lock:
                conns = list(self.conns)
            for c in conns:
                try:
                    d = c.recv(4096)
                    if d:
                        with self._lock:
                            self.received += d
                except (socket.timeout, OSError):
                    pass

    def send(self, data: bytes):
        with self._lock:
            c = self.conns[-1]
        c.sendall(data)

    def drop_current(self):
        with self._lock:
            c = self.conns.pop()
        try:
            c.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        c.close()

    def got(self):
        with self._lock:
            return bytes(self.received)

    def close(self):
        self._stop = True
        self._t.join(1)
        for c in self.conns:
            c.close()
        self.sock.close()


@pytest.fixture
def server():
    s = FakeBoardServer()
    yield s
    s.close()


@pytest.fixture
def wifi_bridge(world, tmp_path, server):
    made = []

    def _make(**kw):
        cfg = make_cfg(tmp_path, board_mode="wifi", board_host="127.0.0.1",
                       board_tcp_port=server.port, **{"host_mode": "serial", **kw})
        b = core.Bridge(cfg, port_factory=world.factory, reconnect_interval=0.05)
        made.append(b)
        return b

    yield _make
    for b in made:
        b.stop()


def test_tcp_connects_and_status_connected(world, server, wifi_bridge):
    b = wifi_bridge()
    b.start()
    assert wait_for(lambda: b.status()["board_connected"], 3)
    # The server thread counts the accept after the client already sees the handshake.
    assert wait_for(lambda: server.accepts == 1, 3)
    assert world.dev("COM5").open_count == 0      # serial board untouched


def test_tcp_lines_board_to_hosts_and_back(world, server, wifi_bridge):
    b = wifi_bridge()
    b.start()
    assert wait_for(lambda: server.accepts == 1 and b.status()["board_connected"], 3)
    server.send(b'{"k":"diag"}\n')
    server.send(b"hello aimonitor-cyd 1\n")
    assert wait_for(lambda: world.dev("COM21").written() == b'{"k":"diag"}\n', 3)
    assert wait_for(lambda: world.dev("COM23").written() == b"hello aimonitor-cyd 1\n", 3)
    world.dev("COM23").feed(b'{"v":1,"p":[]}\n')
    assert wait_for(lambda: server.got() == b'{"v":1,"p":[]}\n', 3)


def test_tcp_chunked_line_reassembled(world, server, wifi_bridge):
    b = wifi_bridge()
    b.start()
    assert wait_for(lambda: server.accepts == 1, 3)
    server.send(b'{"k":"di')
    time.sleep(0.1)
    assert world.dev("COM21").written() == b""
    server.send(b'ag"}\n')
    assert wait_for(lambda: world.dev("COM21").written() == b'{"k":"diag"}\n', 3)


def test_tcp_cm_reply_goes_to_callback(world, server, wifi_bridge):
    got = []
    b = wifi_bridge()
    b.on_cmd_reply = lambda line: got.append(_text(line).strip())
    b.start()
    assert wait_for(lambda: server.accepts == 1, 3)
    server.send(b"cm err usb_only\n")
    assert wait_for(lambda: got == ["cm err usb_only"], 3)
    assert world.dev("COM21").written() == b"" and world.dev("COM23").written() == b""


def test_tcp_silent_server_is_not_a_disconnect(server, wifi_bridge):
    b = wifi_bridge()
    b.start()
    assert wait_for(lambda: server.accepts == 1, 3)
    time.sleep(0.6)                               # read timeouts elapse with no data
    assert server.accepts == 1
    assert b.status()["board_connected"]


def test_tcp_server_close_triggers_reconnect(server, wifi_bridge):
    b = wifi_bridge()
    b.start()
    assert wait_for(lambda: server.accepts == 1, 3)
    server.drop_current()
    assert wait_for(lambda: server.accepts == 2, 3)
    assert wait_for(lambda: b.status()["board_connected"], 3)


def test_tcp_board_down_then_comes_up(world, tmp_path):
    s = socket.socket(); s.bind(("127.0.0.1", 0)); port = s.getsockname()[1]; s.close()   # free, closed port
    cfg = make_cfg(tmp_path, board_mode="wifi", board_host="127.0.0.1", board_tcp_port=port, host_mode="serial")
    b = core.Bridge(cfg, port_factory=world.factory, reconnect_interval=0.05)
    b.start()
    try:
        assert wait_for(lambda: b.status()["board_error"], 3)
        assert not b.status()["board_connected"]
        srv = socket.socket(); srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        srv.bind(("127.0.0.1", port)); srv.listen(1)
        try:
            assert wait_for(lambda: b.status()["board_connected"], 3)
        finally:
            srv.close()
    finally:
        b.stop()


def test_tcp_unresolvable_host_fails_cleanly_and_stop_is_prompt(world, tmp_path):
    cfg = make_cfg(tmp_path, board_mode="wifi", board_host="no-such-host.invalid", board_tcp_port=7777, host_mode="serial")
    b = core.Bridge(cfg, port_factory=world.factory, reconnect_interval=0.05)
    b.start()
    try:
        assert wait_for(lambda: b.status()["board_error"], 8)
        assert not b.status()["board_connected"]
    finally:
        t0 = time.monotonic()
        b.stop()
        assert time.monotonic() - t0 < 5


def test_tcp_connect_timeout_is_deterministic(world, tmp_path, monkeypatch):
    """Fake socket whose connect() blocks for its timeout then raises socket.timeout (blackhole)."""
    import types
    real = socket
    monkeypatch.setattr(core, "CONNECT_TIMEOUT", 0.3)
    timeouts = []

    class Blackhole:
        def __init__(self, *a, **k):
            self._t = None

        def settimeout(self, t):
            self._t = t
            timeouts.append(t)

        def setsockopt(self, *a):
            pass

        def connect(self, addr):
            time.sleep(self._t if self._t else 0.3)
            raise real.timeout("timed out")

        def close(self):
            pass

    class Proxy(types.SimpleNamespace):
        def __getattr__(self, name):
            return getattr(real, name)

    proxy = Proxy(socket=Blackhole,
                  getaddrinfo=lambda host, port, **k: [(real.AF_INET, real.SOCK_STREAM, 6, "", ("192.0.2.1", port))])
    monkeypatch.setattr(core, "socket", proxy)
    cfg = make_cfg(tmp_path, board_mode="wifi", board_host="board.test", board_tcp_port=7777, host_mode="serial")
    b = core.Bridge(cfg, port_factory=world.factory, reconnect_interval=0.05)
    t0 = time.monotonic()
    b.start()
    try:
        assert wait_for(lambda: b.status()["board_error"], 3)
        assert not b.status()["board_connected"]
        assert timeouts and max(timeouts) <= 0.31      # connect bounded by CONNECT_TIMEOUT, not read timeout
        assert min(timeouts) > core.READ_TIMEOUT
    finally:
        b.stop()


def test_tcp_silent_open_server_stays_connected_no_reconnect(server, wifi_bridge):
    # §11.15: no 120 s no-data rule; a silent board is normal, only EOF/errors/keepalive drop it
    b = wifi_bridge()
    b.start()
    assert wait_for(lambda: server.accepts == 1, 3)
    time.sleep(1.0)
    assert server.accepts == 1
    assert b.status()["board_connected"]
    assert not hasattr(core, "NO_DATA_TIMEOUT")


def test_send_cmd_false_in_wifi_mode_while_tcp_connected(server, wifi_bridge):
    b = wifi_bridge()
    b.start()
    assert wait_for(lambda: b.status()["board_connected"], 3)
    assert b.send_cmd({"cm": "wifi_set", "ssid": "n", "pass": PASSWORD}) is False
    time.sleep(0.2)
    assert server.got() == b""


def test_send_cmd_write_failure_with_secret_in_exception_not_leaked(world, running, caplog, capsys):
    caplog.set_level(logging.DEBUG)
    b = running()
    assert wait_for(lambda: b.status()["board_connected"])
    world.dev("COM5").fail_write = OSError(f"write failed: {PASSWORD}")
    b.send_cmd({"cm": "wifi_set", "ssid": "n", "pass": PASSWORD})
    time.sleep(0.2)
    b.stop()
    out = capsys.readouterr()
    assert PASSWORD not in caplog.text + out.out + out.err
    assert PASSWORD not in repr(b.status())
    assert PASSWORD not in json.dumps(b.status(), default=str)


def test_tcp_stop_closes_connection(server, wifi_bridge):
    b = wifi_bridge()
    b.start()
    assert wait_for(lambda: server.accepts == 1, 3)
    b.stop()
    with server._lock:
        c = server.conns[-1]
    c.settimeout(1.0)
    deadline = time.monotonic() + 2
    closed = False
    while time.monotonic() < deadline:
        try:
            if c.recv(10) == b"":
                closed = True
                break
        except socket.timeout:
            continue
        except OSError:
            closed = True
            break
    assert closed


def test_tcp_wifi_mode_does_not_open_serial_board(world, server, wifi_bridge):
    b = wifi_bridge()
    b.start()
    assert wait_for(lambda: b.status()["board_connected"], 3)
    time.sleep(0.1)
    assert world.dev("COM5").open_count == 0


# ------------------------------------------------------------- config (§6, §11.12)
def _write(tmp_path, data):
    p = tmp_path / "bridge.json"
    p.write_text(json.dumps(data), encoding="utf-8")
    return p


def test_config_wifi_defaults(tmp_path):
    c = config.load(tmp_path / "missing" / "bridge.json")
    assert get(c, "board_mode") == "usb"
    assert get(c, "board_host") == "centermonitor.local"
    assert get(c, "board_tcp_port") == 7777
    assert get(c, "board") == "auto" and get(c, "autostart") is True  # PHASE6 §2: default board is auto


def test_config_old_file_without_wifi_keys_gets_defaults(tmp_path):
    c = config.load(_write(tmp_path, {"board": "COM9", "sys": "COM1", "ai": "", "autostart": False}))
    assert get(c, "board") == "COM9"
    assert (get(c, "board_mode"), get(c, "board_host"), get(c, "board_tcp_port")) == (
        "usb", "centermonitor.local", 7777)


def test_config_valid_wifi_values_kept(tmp_path):
    c = config.load(_write(tmp_path, {"board_mode": "wifi", "board_host": "192.168.1.50",
                                      "board_tcp_port": 9000}))
    assert get(c, "board_mode") == "wifi"
    assert get(c, "board_host") == "192.168.1.50"
    assert get(c, "board_tcp_port") == 9000


@pytest.mark.parametrize("bad", ["bluetooth", "", "WIFI-ish", 5, None, True, ["wifi"], {"a": 1}])
def test_config_invalid_board_mode_falls_back_to_usb(tmp_path, bad):
    c = config.load(_write(tmp_path, {"board_mode": bad, "board_host": "h", "board_tcp_port": 9000}))
    assert get(c, "board_mode") == "usb"


@pytest.mark.parametrize("bad", [0, -1, 65536, 100000, "7777", None, True, 3.5, [7777], {}])
def test_config_invalid_port_falls_back_to_7777(tmp_path, bad):
    c = config.load(_write(tmp_path, {"board_mode": "wifi", "board_tcp_port": bad}))
    assert get(c, "board_tcp_port") == 7777
    assert get(c, "board_mode") == "wifi"          # other keys unaffected


@pytest.mark.parametrize("ok", [1, 80, 7777, 65535])
def test_config_port_range_edges_valid(tmp_path, ok):
    c = config.load(_write(tmp_path, {"board_tcp_port": ok}))
    assert get(c, "board_tcp_port") == ok


@pytest.mark.parametrize("bad", [5, None, ["h"], True])
def test_config_non_string_host_falls_back(tmp_path, bad):
    c = config.load(_write(tmp_path, {"board_host": bad}))
    assert get(c, "board_host") == "centermonitor.local"


def test_config_save_load_roundtrip_and_no_password_keys(tmp_path):
    p = tmp_path / "out" / "bridge.json"
    c = config.load(tmp_path / "missing.json")
    for k, v in (("board_mode", "wifi"), ("board_host", "10.0.0.7"), ("board_tcp_port", 7780),
                 ("pass", PASSWORD), ("password", PASSWORD), ("wifi_pass", PASSWORD)):
        if isinstance(c, dict):
            c[k] = v
        else:
            setattr(c, k, v)
    config.save(c, p)
    raw = p.read_text(encoding="utf-8")
    assert PASSWORD not in raw
    d = json.loads(raw)
    assert not any("pass" in k.lower() for k in d)
    r = config.load(p)
    assert (get(r, "board_mode"), get(r, "board_host"), get(r, "board_tcp_port")) == ("wifi", "10.0.0.7", 7780)


def test_config_save_sanitises_invalid_wifi_values(tmp_path):
    cases = [{"board_mode": "bluetooth"}, {"board_host": 5}, {"board_tcp_port": 0},
             {"board_tcp_port": 65536}, {"board_tcp_port": True}, {"board_tcp_port": "7777"}]
    for n, bad in enumerate(cases):
        c = config.load(tmp_path / "missing.json")
        for k, v in bad.items():
            if isinstance(c, dict):
                c[k] = v
            else:
                setattr(c, k, v)
        p = tmp_path / f"s{n}.json"
        config.save(c, p)
        d = json.loads(p.read_text(encoding="utf-8"))
        assert d["board_mode"] == "usb", bad
        assert d["board_host"] == "centermonitor.local", bad
        assert d["board_tcp_port"] == 7777 and type(d["board_tcp_port"]) is int, bad
