"""R-CM-007: Bridge finds the board port itself. Source: docs/specs/PHASE6.md (§11 overrides §1-§8).

Written from the spec only (detect.py and the new production code were not read).
All ports are fakes; no real serial port is opened.
"""
import importlib
import json
import socket
import threading
import tkinter
import time
from types import SimpleNamespace

import pytest
import serial

from conftest import FakeDevice, FakePort, World, get, make_cfg, wait_for

PONG = b"pong aimonitor-cyd 1"          # §3.2 / §11.1
CH340, CP210X, OTHER = 0x1A86, 0x10C4, 0x0403   # §3.1 item 2


def D():
    """Imported lazily so that config/CLI tests still report while detect.py is missing."""
    return importlib.import_module("tools.bridge.detect")


def info(device, vid=CH340, description="USB-SERIAL", hwid="USB VID:PID=1A86:7523"):
    return SimpleNamespace(device=device, vid=vid, description=description, hwid=hwid)


# ------------------------------------------------------------------ fake wire
class Dev(FakeDevice):
    """reply: bytes, or callable(ping_number) -> bytes|None, sent back on each ping."""

    def __init__(self, name):
        super().__init__(name)
        self.reply = None
        self.reply_delay = 0.0
        self.pings = 0


class Port(FakePort):
    def __init__(self, world):
        super().__init__(world.devices, world.created)
        self.world = world
        self.open_write_timeout = None

    def open(self):
        self.world.open_log.append(self.port)
        super().open()
        self.open_write_timeout = self.write_timeout
        with self.world.track:
            self.world.live.add(self)
            self.world.max_live = max(self.world.max_live, len(self.world.live))

    def write(self, b):
        n = super().write(b)
        if bytes(b) == b"ping\n":
            dev = self._dev
            dev.pings += 1
            r = dev.reply(dev.pings) if callable(dev.reply) else dev.reply
            if r:
                if dev.reply_delay:
                    t = threading.Timer(dev.reply_delay, dev.feed, args=(r,))
                    t.daemon = True
                    t.start()
                else:
                    dev.feed(r)
        return n

    def reset_input_buffer(self):
        with self._dev.lock:
            self._dev.rx.clear()

    def close(self):
        with self.world.track:
            self.world.live.discard(self)
        super().close()


class DWorld(World):
    def __init__(self):
        super().__init__()
        self.ports = []              # what comports() returns
        self.open_log = []           # every open() attempt, in order
        self.track = threading.Lock()
        self.live = set()
        self.max_live = 0
        self.enum_calls = 0
        self.enum_error = None

    def dev(self, name):
        if name not in self.devices:
            self.devices[name] = Dev(name)
        return self.devices[name]

    def factory(self):
        return Port(self)

    def comports(self):
        self.enum_calls += 1
        if self.enum_error:
            raise self.enum_error
        return list(self.ports)

    def add(self, name, vid=CH340, reply=None, listed=True, **kw):
        d = self.dev(name)
        d.reply = reply
        if listed:
            self.ports = self.ports + [info(name, vid, **kw)]
        return d

    def remove(self, name):
        self.ports = [p for p in self.ports if p.device != name]

    def all_closed(self):
        return not any(p.is_open for p in self.created)


GOOD = PONG + b"\r\n"


@pytest.fixture
def w():
    world = DWorld()
    world.dev("COM21")
    world.dev("COM23")
    return world


@pytest.fixture
def bridge(w, tmp_path):
    made = []

    def _make(start=True, interval=0.05, probe=0.1, enum=0.05, delay=0.2, rescan=30.0, **cfg):
        from tools.bridge import core
        kw = dict(board="auto", sys="COM21", ai="COM23", host_mode="serial")
        kw.update(cfg)
        b = core.Bridge(make_cfg(tmp_path, **kw), port_factory=w.factory, reconnect_interval=interval,
                        comports=w.comports, probe_timeout=probe, enum_interval=enum,
                        new_port_delay=delay, rescan_interval=rescan)
        made.append(b)
        if start:
            b.start()
        return b

    yield _make
    for b in made:
        try:
            b.resume_board()
            b.stop()
        except Exception:
            pass


def found(b, port):
    return wait_for(lambda: b.status()["board_port"] == port and b.status()["board_connected"])


def not_found(b):
    return wait_for(lambda: b.status()["board_search"] == "not_found")


def detect_threads():
    return [t for t in threading.enumerate() if t.name == "BoardDetect" and t.is_alive()]


# ================================================================== config §2
def test_default_board_is_auto(tmp_path):
    from tools.bridge import config
    assert config.DEFAULTS["board"] == "auto"                       # §2
    assert get(config.load(tmp_path / "none.json"), "board") == "auto"


@pytest.mark.parametrize("raw", ["auto", "Auto", "AUTO", "  aUtO  ", "", "   "])
def test_load_normalises_auto_and_blank(tmp_path, raw):
    from tools.bridge import config
    p = tmp_path / "bridge.json"
    p.write_text(json.dumps({"board": raw}), encoding="utf-8")
    assert get(config.load(p), "board") == "auto"                   # §2, §11.10


@pytest.mark.parametrize("raw", ["Auto", "AUTO", " auto ", "", "   "])
def test_save_normalises_auto_and_blank(tmp_path, raw):
    from tools.bridge import config
    c = config.load(tmp_path / "none.json")
    c["board"] = raw
    p = tmp_path / "bridge.json"
    config.save(c, p)
    assert json.loads(p.read_text(encoding="utf-8"))["board"] == "auto"   # §2, §11.10


def test_existing_com_choice_is_kept_over_auto_defaults(tmp_path):
    """§2 / §7 upgrade: the user's bridge.json wins over an auto defaults.json."""
    from tools.bridge import config
    p = tmp_path / "bridge.json"
    p.write_text(json.dumps({"board": "COM5"}), encoding="utf-8")
    d = tmp_path / "defaults.json"
    d.write_text(json.dumps({"board": "auto"}), encoding="utf-8")
    c = config.load(p, defaults_path=d)
    assert get(c, "board") == "COM5"
    config.save(c, p)
    assert json.loads(p.read_text(encoding="utf-8"))["board"] == "COM5"


@pytest.mark.parametrize("raw,expected", [("Auto", "auto"), ("", "auto"), ("COM9", "COM9")])
def test_defaults_json_board(tmp_path, raw, expected):
    from tools.bridge import config
    d = tmp_path / "defaults.json"
    d.write_text(json.dumps({"board": raw}), encoding="utf-8")
    assert get(config.load(tmp_path / "none.json", defaults_path=d), "board") == expected


# ============================================================= candidates §3.1
def test_constants():
    d = D()                                                          # §11.1
    assert (d.PONG, d.PROBE_TIMEOUT, d.ENUM_INTERVAL, d.NEW_PORT_DELAY, d.RESCAN_INTERVAL,
            d.MAX_LINE) == (PONG, 1.0, 2.0, 3.0, 30.0, 4096)


def test_candidates_excludes_non_usb_com0com_and_excluded():
    ports = [
        info("COM1", vid=None, description="Communications Port", hwid="ACPI\\PNP0501"),
        info("COM4", vid=None, description="Standard Serial over Bluetooth link"),
        info("COM30", vid=OTHER, description="com0com - serial port emulator"),
        info("COM31", vid=OTHER, description="virtual", hwid="ROOT\\COM0COM\\0000"),
        info("COM21"), info("COM23"), info("COM7"),
    ]
    assert D().candidates(ports, exclude=("com21", "COM23")) == ["COM7"]   # §3.1.1, §11.1


def test_candidates_order_by_group_then_com_number():
    ports = [info("COM3", vid=OTHER), info("COM12", vid=CH340), info("COM10", vid=CP210X),
             info("COM9", vid=OTHER), info("COM11", vid=OTHER), info("COM4", vid=CH340)]
    assert D().candidates(ports) == ["COM4", "COM10", "COM12", "COM3", "COM9", "COM11"]   # §3.1.2


def test_candidates_com3_before_com10():
    assert D().candidates([info("COM10"), info("COM3")]) == ["COM3", "COM10"]


def test_candidates_last_first_only_if_still_listed():
    ports = [info("COM3"), info("COM10", vid=OTHER), info("COM4")]
    assert D().candidates(ports, last="COM10") == ["COM10", "COM3", "COM4"]     # §3.1.2 (a)
    assert D().candidates(ports, last="COM99") == ["COM3", "COM4", "COM10"]
    assert D().candidates(ports, exclude=("COM10",), last="COM10") == ["COM3", "COM4"]


def test_candidates_last_is_case_insensitive():
    ports = [info("COM3"), info("COM10", vid=OTHER)]
    assert D().candidates(ports, last="com10") == ["COM10", "COM3"]             # §11.18


def test_candidates_non_com_names_sort_after_com_in_same_group():
    ports = [info("/dev/ttyUSB1"), info("COM10"), info("/dev/ttyUSB0"), info("COM2", vid=OTHER)]
    assert D().candidates(ports) == ["COM10", "/dev/ttyUSB0", "/dev/ttyUSB1", "COM2"]    # §11.12


def test_candidates_none_description_and_hwid():
    assert D().candidates([info("COM7", description=None, hwid=None)]) == ["COM7"]        # §11.12
    assert D().candidates([]) == []


# ================================================================== probe §3.2
def do_probe(w, reply=None, timeout=1.0, **kw):
    w.dev("COM7").reply = reply
    return D().probe("COM7", w.factory, timeout=timeout, **kw)


def test_probe_success_keeps_port_open_with_required_settings(w):
    got = do_probe(w, GOOD)
    assert got is not None
    handle, leftover = got
    assert handle.is_open and leftover == b""                       # §3.2: not closed
    snap = w.dev("COM7").open_snapshots[0]
    assert (snap["port"], snap["baudrate"], snap["dtr"], snap["rts"]) == ("COM7", 115200, False, False)
    assert snap["timeout"] is not None and snap["timeout"] <= 0.05
    assert handle.open_write_timeout == 0.5
    assert w.dev("COM7").written() == b"ping\n"
    handle.close()


def test_probe_works_without_reset_input_buffer(w):
    """§11.8: the fake need not provide extra methods."""
    class Bare(Port):
        def __getattribute__(self, name):
            if name == "reset_input_buffer":
                raise AttributeError(name)
            return super().__getattribute__(name)

    w.dev("COM7").reply = GOOD
    got = D().probe("COM7", lambda: Bare(w), timeout=0.5)
    assert got is not None
    got[0].close()


def test_probe_discards_stale_input_before_ping(w):
    w.dev("COM7").feed(GOOD)                      # pong left over from earlier, board now mute
    assert do_probe(w, None, timeout=0.15) is None                  # §3.2
    assert w.all_closed()


@pytest.mark.parametrize("reply", [
    b"hello sysmon v2\r\n" + b'{"k":"diag","x":"pong"}\n' + GOOD,
    b"  \t" + PONG + b" \t \r\n",
    PONG + b"\n",
    b"\xff\xfe\x00garbage\n" + GOOD,          # §11.7: bytes compare, no decode
])
def test_probe_accepts_pong_line(w, reply):
    got = do_probe(w, reply)
    assert got is not None
    got[0].close()


@pytest.mark.parametrize("reply", [
    b"pong aimonitor-cyd 2\n",
    b"pong aimonitor-cyd 10\n",
    b"xpong aimonitor-cyd 1\n",
    b"pong aimonitor-cyd 1 extra\n",
    b"PONG AIMONITOR-CYD 1\n",
    PONG,                                     # never terminated: not a line (§11.17)
    PONG + b"\r",                             # §11.17: CR alone does not end the line
    b"hello sysmon v2\n",
])
def test_probe_rejects_other_answers_and_closes(w, reply):
    assert do_probe(w, reply, timeout=0.15) is None                 # §3.2
    assert w.dev("COM7").open_count == 1 and w.all_closed()


@pytest.mark.parametrize("pad,ok", [(4096 - len(PONG), True), (4097 - len(PONG), False)])
def test_probe_line_length_limit(w, pad, ok):
    """§11.7: a line of at most MAX_LINE bytes (without \\n) counts; longer is discarded."""
    got = do_probe(w, PONG + b" " * pad + b"\n", timeout=1.0 if ok else 0.3)
    assert (got is not None) is ok
    if got:
        got[0].close()


def test_probe_overlong_line_is_dropped_up_to_newline(w):
    assert do_probe(w, b"x" * 5000 + PONG + b"\n", timeout=0.3) is None
    got = do_probe(w, b"x" * 5000 + b"\n" + GOOD)
    assert got is not None
    got[0].close()


def test_probe_leftover_bytes_are_not_lost(w):
    tail = b'{"k":"diag"}\n'
    handle, leftover = do_probe(w, GOOD + tail)
    assert leftover + bytes(w.dev("COM7").rx) == tail               # §11.7
    handle.close()


def test_probe_reply_late_but_within_timeout(w):
    w.dev("COM7").reply_delay = 0.15
    got = do_probe(w, GOOD, timeout=1.0)
    assert got is not None
    got[0].close()


def test_probe_timeout(w):
    w.dev("COM7").reply_delay = 3.0
    t0 = time.monotonic()
    assert do_probe(w, GOOD, timeout=0.2) is None                   # §3.2 PROBE_TIMEOUT
    assert 0.18 <= time.monotonic() - t0 < 0.9     # below the 1.0 s default: `timeout` is honoured
    assert w.all_closed()


@pytest.mark.parametrize("exc", [serial.SerialException("busy"), PermissionError("Access is denied")])
def test_probe_unopenable_port_returns_none(w, exc):
    class Busy(Port):
        def open(self):
            raise exc

    assert D().probe("COM7", lambda: Busy(w), timeout=0.2) is None  # §3.2


@pytest.mark.parametrize("where", ["read", "write"])
def test_probe_io_error_closes_port(w, where):
    d = w.dev("COM7")
    if where == "write":
        d.fail_write = serial.SerialException("gone")
    else:
        d.reply = lambda n: setattr(d, "inject_read_error", serial.SerialException("gone"))
    assert D().probe("COM7", w.factory, timeout=0.5) is None
    assert d.open_count == 1 and w.all_closed()                     # §3.2


def test_probe_cancel_during_read(w):
    cancel = threading.Event()
    timer = threading.Timer(0.1, cancel.set)
    timer.start()
    t0 = time.monotonic()
    assert do_probe(w, None, timeout=5.0, cancel=cancel) is None    # §11.4
    assert time.monotonic() - t0 < 2.0                              # far below the 5 s timeout
    assert w.all_closed()


def test_probe_already_cancelled(w):
    cancel = threading.Event()
    cancel.set()
    assert do_probe(w, GOOD, cancel=cancel) is None
    assert w.all_closed()


# ============================================================= find_board §3.2
def find(w, **kw):
    kw.setdefault("timeout", 0.1)
    return D().find_board(w.comports(), w.factory, **kw)


def test_find_board_picks_answering_port_and_closes_others(w):
    w.add("COM3")
    w.add("COM4")
    w.add("COM7", reply=GOOD)
    w.add("COM9", reply=GOOD)
    device, handle, leftover = find(w)
    assert device == "COM7" and handle.is_open and leftover == b""
    assert w.open_log == ["COM3", "COM4", "COM7"]                   # stops at first hit
    assert [p.port for p in w.created if p.is_open] == ["COM7"]
    assert w.max_live == 1                                          # never two probes at once
    handle.close()


def test_find_board_skips_busy_port(w):
    w.add("COM3", reply=GOOD).available = False
    w.add("COM7", reply=GOOD)
    device, handle, _ = find(w)
    assert device == "COM7"
    handle.close()


def test_find_board_nobody_answers(w):
    w.add("COM3")
    w.add("COM4", reply=b"hello\n")
    assert find(w) is None
    assert w.open_log == ["COM3", "COM4"] and w.all_closed()


def test_find_board_never_opens_non_usb_com0com_or_excluded(w):
    w.add("COM1", vid=None, reply=GOOD)
    w.add("COM30", vid=OTHER, reply=GOOD, description="com0com - serial port emulator")
    w.add("COM21", reply=GOOD, listed=False)
    w.ports.append(info("COM21"))
    assert find(w, exclude=("COM21",)) is None
    assert w.open_log == []                                         # §3.1.1, §8


def test_find_board_honours_last(w):
    w.add("COM3", reply=GOOD)
    w.add("COM7", reply=GOOD)
    device, handle, _ = find(w, last="COM7")
    assert device == "COM7" and w.open_log == ["COM7"]
    handle.close()


def test_find_board_cancel_stops_before_next_port(w):
    w.add("COM3")
    w.add("COM4", reply=GOOD)
    cancel = threading.Event()
    threading.Timer(0.1, cancel.set).start()
    assert find(w, timeout=5.0, cancel=cancel) is None              # §3.3, §11.4
    assert w.open_log == ["COM3"] and w.all_closed()


# ================================================================= Bridge §3/§4
def test_bridge_detects_board_and_hands_over_the_open_handle(w, bridge):
    from tools.bridge import core
    w.add("COM3")
    w.add("COM7", reply=GOOD)
    b = bridge()
    assert found(b, "COM7")
    st = b.status()
    assert (st["board_auto"], st["board_search"], st["board_error"]) == (True, None, None)   # §4
    time.sleep(0.15)
    d = w.dev("COM7")
    assert (d.open_count, d.close_count) == (1, 0)                  # §3.2 handle reused
    assert "auto" not in [str(n).lower() for n in w.open_log]       # §4
    live = [p for p in w.created if p.is_open and p.port == "COM7"]
    assert len(live) == 1
    assert (live[0].timeout, live[0].write_timeout) == (core.READ_TIMEOUT, core.BOARD_WRITE_TIMEOUT)
    assert w.dev("COM3").open_count == 1 and not w.dev("COM3").is_open_now


def test_bridge_forwards_and_send_cmd_on_detected_board(w, bridge):
    w.add("COM7", reply=GOOD)
    b = bridge()
    assert found(b, "COM7")
    assert wait_for(lambda: b.status()["sys"]["open"])
    w.dev("COM21").feed(b'{"k":"live"}\n')
    assert wait_for(lambda: b'{"k":"live"}\n' in w.dev("COM7").writes)
    assert b.send_cmd({"cm": "wifi_status"}) is True                # §4, §5
    assert json.loads(w.dev("COM7").writes[-1]) == {"cm": "wifi_status"}
    w.dev("COM7").feed(b'{"k":"diag"}\n')
    assert wait_for(lambda: w.dev("COM21").written() == b'{"k":"diag"}\n')


def test_bridge_leftover_starts_the_board_buffer(w, bridge):
    """§11.7: half a line read together with the pong is completed later."""
    w.add("COM7", reply=GOOD + b'{"k":"di')
    b = bridge()
    assert found(b, "COM7")
    assert wait_for(lambda: b.status()["sys"]["open"])
    w.dev("COM7").feed(b'ag"}\n')
    assert wait_for(lambda: w.dev("COM21").written() == b'{"k":"diag"}\n')
    assert w.dev("COM23").written() == b""


def test_status_not_found(w, bridge):
    from tools.bridge import core
    w.add("COM3")
    b = bridge()
    assert not_found(b)
    st = b.status()
    assert (st["board_auto"], st["board_port"], st["board_connected"], st["board_error"]) == (
        True, None, False, "board not found")                       # §4
    assert core.overall_color(st, time.monotonic()) == "red"
    assert w.all_closed() or all(p.port in ("COM21", "COM23") for p in w.created if p.is_open)


def test_status_searching(w, bridge):
    w.add("COM3")
    b = bridge(probe=2.0)
    assert wait_for(lambda: w.dev("COM3").is_open_now)
    st = b.status()
    assert (st["board_search"], st["board_port"], st["board_error"]) == ("searching", None, None)  # §11.11
    assert [t.name for t in detect_threads()] == ["BoardDetect"]    # §3.3


def test_rescan_after_interval(w, bridge):
    d = w.add("COM3")
    b = bridge(rescan=0.3, probe=0.05)
    assert not_found(b)
    d.reply = GOOD                                  # same port set: only the timer can find it
    assert found(b, "COM3")                                         # §3.3 item 4
    assert d.pings >= 2


def test_no_early_rescan_and_first_snapshot_is_not_new(w, bridge):
    w.add("COM3")
    b = bridge(rescan=30.0, delay=0.2)
    assert not_found(b)
    time.sleep(0.7)
    assert w.dev("COM3").open_count == 1                            # §3.3, §11.5


def test_rescan_is_not_faster_than_interval(w, bridge):
    times = []
    w.add("COM3", reply=lambda n: times.append(time.monotonic()))
    bridge(rescan=0.4, probe=0.05)
    assert wait_for(lambda: len(times) >= 3, timeout=6.0)
    # §3.3 item 4: the interval is counted from the previous scan, so ping gaps are never shorter.
    assert min(b - a for a, b in zip(times, times[1:])) >= 0.38


def test_new_port_scans_immediately(w, bridge):
    w.add("COM3")
    b = bridge(rescan=30.0, delay=30.0)
    assert not_found(b)
    t0 = time.monotonic()
    w.add("COM7", reply=GOOD)
    assert found(b, "COM7")                                         # §3.3 item 3
    assert time.monotonic() - t0 < 1.5


def test_new_silent_port_gets_exactly_one_delayed_full_rescan(w, bridge):
    w.add("COM3")
    b = bridge(rescan=30.0, delay=0.4)
    assert not_found(b)
    w.add("COM9")
    assert wait_for(lambda: w.dev("COM9").open_count == 2)          # §11.5 immediate + one retry
    time.sleep(1.0)
    assert (w.dev("COM3").open_count, w.dev("COM9").open_count) == (3, 2)


def test_new_port_still_booting_is_found_by_retry(w, bridge):
    w.add("COM3")
    b = bridge(rescan=30.0, delay=0.3)
    assert not_found(b)
    w.add("COM9", reply=lambda n: GOOD if n >= 2 else None)
    assert found(b, "COM9")                                         # §3.3 item 3, §11.5


def test_fixed_port_never_enumerates_or_probes(w, bridge):
    w.add("COM3", reply=GOOD)
    w.add("COM5", listed=False)
    b = bridge(board="COM5")
    assert wait_for(lambda: b.status()["board_connected"])
    time.sleep(0.3)
    st = b.status()
    assert w.enum_calls == 0                                        # §4
    assert (st["board_auto"], st["board_port"], st["board_search"]) == (False, "COM5", None)
    assert w.dev("COM3").open_count == 0 and w.dev("COM5").written() == b""


def test_fixed_port_status_while_disconnected(w, bridge):
    w.add("COM5", listed=False).available = False
    b = bridge(board="COM5")
    assert wait_for(lambda: b.status()["board_error"] is not None)
    st = b.status()
    assert (st["board_port"], st["board_search"]) == ("COM5", None)  # §4 fixed: config value
    assert st["board_error"] != "board not found"


@pytest.mark.parametrize("board", ["auto", "COM5"])
def test_wifi_mode_does_not_detect(w, bridge, board):
    w.add("COM3", reply=GOOD)
    b = bridge(board=board, board_mode="wifi", board_host="127.0.0.1", board_tcp_port=1)
    time.sleep(0.3)
    st = b.status()
    assert w.enum_calls == 0 and w.dev("COM3").open_count == 0      # §2
    assert (st["board_auto"], st["board_port"], st["board_search"]) == (False, None, None)  # §11.16


def test_serial_host_ports_are_not_probed(w, bridge):
    w.ports = [info("COM21"), info("COM23")]
    w.dev("COM21").reply = GOOD
    b = bridge()
    assert not_found(b)
    assert (w.dev("COM21").pings, w.dev("COM23").pings) == (0, 0)   # §3.1.1


def test_tcp_host_mode_does_not_exclude_configured_com_names(w, bridge):
    w.ports = [info("COM21")]
    w.dev("COM21").reply = GOOD
    b = bridge(host_mode="tcp", sys_tcp_port=_free_port(), ai_tcp_port=_free_port())
    assert found(b, "COM21")                                        # §3.1.1 serial mode only


def _free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def test_loop_not_blocked_while_scanning(w, bridge):
    for n in ("COM3", "COM4", "COM6"):
        w.add(n)
    sp, ap = _free_port(), _free_port()
    b = bridge(probe=5.0, host_mode="tcp", sys_tcp_port=sp, ai_tcp_port=ap)
    assert wait_for(lambda: b.status()["sys"]["connected"] and w.dev("COM3").is_open_now)
    bd0 = b.status()["board_dropped"]
    for side, port in (("sys", sp), ("ai", ap)):
        c = socket.create_connection(("127.0.0.1", port), timeout=2)
        try:
            c.sendall(b'{"k":"live"}\n{"k":"live"}\n')
            assert wait_for(lambda: b.status()[side]["dropped"] == 2, timeout=1.0)   # §11.2
        finally:
            c.close()
    assert b.status()["board_search"] == "searching"                # §3.3
    assert b.status()["board_dropped"] == bd0                       # §11.2


def test_comports_exception_is_an_empty_list_and_recovers(w, bridge):
    w.enum_error = OSError("enumeration failed")
    # TCP host mode: the bridge opens no host COM ports, so every open() would be a board probe.
    b = bridge(rescan=0.3, host_mode="tcp", sys_tcp_port=_free_port(), ai_tcp_port=_free_port())
    assert not_found(b)                                             # §11.12
    assert b.status()["running"] is True and w.open_log == []
    w.add("COM7", reply=GOOD)
    w.enum_error = None
    assert found(b, "COM7")


def test_busy_port_during_scan_is_not_a_bridge_error(w, bridge):
    w.add("COM3", reply=GOOD).available = False
    w.add("COM7", reply=GOOD)
    b = bridge()
    assert found(b, "COM7")
    assert b.status()["board_error"] is None                        # §3.2


# ---------------------------------------------------------------- disconnects
def unplug(w, name):
    d = w.dev(name)
    w.remove(name)
    d.available = False
    d.inject_read_error = serial.SerialException("device removed")


def test_unplug_then_found_again_on_another_port(w, bridge):
    w.add("COM7", reply=GOOD)
    b = bridge()
    assert found(b, "COM7")
    unplug(w, "COM7")
    assert wait_for(lambda: b.status()["board_port"] is None and not b.status()["board_connected"])  # §4
    w.add("COM9", reply=GOOD)
    assert found(b, "COM9")
    assert not w.dev("COM7").is_open_now


def test_drop_rescans_at_once_and_tries_last_port_first(w, bridge):
    w.add("COM3")
    d = w.add("COM7", reply=GOOD)
    b = bridge(rescan=30.0)
    assert found(b, "COM7")
    mark = len(w.open_log)
    d.inject_read_error = serial.SerialException("glitch")
    assert wait_for(lambda: d.open_count == 2, timeout=1.5)         # §11.6
    assert found(b, "COM7")
    probes = [n for n in w.open_log[mark:] if n in ("COM3", "COM7")]
    assert probes == ["COM7"]                                       # §3.1 (a), §4


def test_drop_triggered_scans_are_throttled(w, bridge):
    d = w.add("COM7", reply=GOOD)
    b = bridge(interval=0.5, rescan=30.0)
    assert found(b, "COM7")
    end = time.monotonic() + 1.6
    while time.monotonic() < end:
        if b.status()["board_connected"]:
            d.inject_read_error = serial.SerialException("loose cable")
        time.sleep(0.01)
    # §11.6: first scan + at most one drop scan per 0.5 s within 1.6 s (t=0, .5, 1.0, 1.5 + 1 slack)
    assert 2 <= d.open_count <= 6


def test_last_port_survives_restart_and_auto_reconfigure(w, bridge, tmp_path):
    w.add("COM3")
    w.add("COM7", reply=GOOD)
    b = bridge()
    assert found(b, "COM7")
    for action in ("restart", "reconfigure"):
        mark = len(w.open_log)
        n = w.dev("COM7").open_count
        if action == "restart":
            b.stop()
            b.start()
        else:
            b.reconfigure(make_cfg(tmp_path, board="AUTO", sys="COM21", ai="COM23", host_mode="serial"))
        assert wait_for(lambda: w.dev("COM7").open_count == n + 1)
        assert found(b, "COM7")
        assert [x for x in w.open_log[mark:] if x in ("COM3", "COM7")] == ["COM7"], action   # §11.12


def test_last_port_cleared_by_fixed_reconfigure(w, bridge, tmp_path):
    w.add("COM3")
    w.add("COM7", reply=GOOD)
    w.add("COM5", listed=False)
    b = bridge()
    assert found(b, "COM7")
    base = dict(sys="COM21", ai="COM23", host_mode="serial")
    b.reconfigure(make_cfg(tmp_path, board="COM5", **base))
    assert found(b, "COM5")
    mark = len(w.open_log)
    b.reconfigure(make_cfg(tmp_path, board="auto", **base))
    assert found(b, "COM7")
    assert [x for x in w.open_log[mark:] if x in ("COM3", "COM7")] == ["COM3", "COM7"]       # §11.12


def test_init_normalises_auto(w, bridge):
    w.add("COM7", reply=GOOD)
    b = bridge(board="  AuTo ")
    assert found(b, "COM7")                                         # §11.10
    assert b.status()["board_auto"] is True


# ------------------------------------------------- stop / reconfigure / pause
def slow_close_of(monkeypatch, name, seconds):
    real_close = Port.close

    def slow_close(self):
        if self.port == name and self.is_open:
            time.sleep(seconds)
        real_close(self)

    monkeypatch.setattr(Port, "close", slow_close)


def scanning(w, bridge):
    w.add("COM3")
    w.add("COM4", reply=GOOD)
    b = bridge(probe=5.0)
    assert wait_for(lambda: w.dev("COM3").is_open_now)
    return b


def test_stop_during_scan(w, bridge, monkeypatch):
    slow_close_of(monkeypatch, "COM3", 0.25)
    b = scanning(w, bridge)
    t0 = time.monotonic()
    b.stop()
    assert time.monotonic() - t0 < 1.8                              # §11.4 (join ≤ 0.5 s + loop)
    assert not detect_threads()                                     # §11.4: joined by stop()
    assert w.all_closed() and w.dev("COM4").open_count == 0         # §3.3
    st = b.status()
    assert st["board_search"] is None and st["board_error"] != "board not found"   # §11.11


def test_reconfigure_to_fixed_during_scan(w, bridge, tmp_path):
    b = scanning(w, bridge)
    w.add("COM5", listed=False)
    b.reconfigure(make_cfg(tmp_path, board="COM5", sys="COM21", ai="COM23", host_mode="serial"))
    assert found(b, "COM5")
    assert wait_for(lambda: not w.dev("COM3").is_open_now, timeout=1.0)
    time.sleep(0.2)
    assert w.dev("COM4").open_count == 0                            # §3.3
    calls = w.enum_calls
    time.sleep(0.2)
    assert w.enum_calls == calls                                    # §4 fixed: no enumerate


def test_reconfigure_from_fixed_to_auto_starts_scan(w, bridge, tmp_path):
    w.add("COM5", listed=False)
    w.add("COM7", reply=GOOD)
    b = bridge(board="COM5")
    assert found(b, "COM5")
    b.reconfigure(make_cfg(tmp_path, board="Auto", sys="COM21", ai="COM23", host_mode="serial"))
    assert found(b, "COM7")                                         # §3.3 item 1
    assert not w.dev("COM5").is_open_now


def test_reconfigure_scans_again_without_waiting(w, bridge, tmp_path):
    d = w.add("COM3")
    b = bridge(rescan=30.0)
    assert not_found(b)
    d.reply = GOOD
    b.reconfigure(make_cfg(tmp_path, board="auto", sys="COM21", ai="COM23", host_mode="serial"))
    assert found(b, "COM3")                                         # §3.3 item 1


@pytest.mark.parametrize("port", [None, "COM99", "COM4"])
def test_pause_during_scan_releases_every_handle(w, bridge, port):
    b = scanning(w, bridge)
    assert b.pause_board(port) is True                              # §11.3
    assert all(not p.is_open for p in w.created if p.port in ("COM3", "COM4"))   # §11.4
    n = len([x for x in w.open_log if x in ("COM3", "COM4")])
    time.sleep(0.3)
    assert len([x for x in w.open_log if x in ("COM3", "COM4")]) == n            # §4
    st = b.status()
    assert st["board_search"] is None and st["board_error"] != "board not found"   # §11.11


def test_pause_connected_auto_board_for_any_port(w, bridge):
    d = w.add("COM7", reply=GOOD)
    b = bridge(rescan=0.1)
    assert found(b, "COM7")
    assert b.pause_board("COM99") is True                           # §11.3 overrides §4
    assert not d.is_open_now
    n = len(w.open_log)
    time.sleep(0.3)
    assert len(w.open_log) == n and b.status()["board_connected"] is False
    b.resume_board()
    assert found(b, "COM7")


def test_pause_when_not_found_stops_rescans_and_resume_scans_at_once(w, bridge):
    d = w.add("COM3")
    b = bridge(rescan=0.1, probe=0.05)
    assert not_found(b)
    assert b.pause_board("COM3") is True                            # §11.3
    n = d.open_count
    time.sleep(0.4)
    assert d.open_count == n
    st = b.status()
    assert st["board_search"] is None and st["board_error"] != "board not found"
    d.reply = GOOD
    b.resume_board()
    assert found(b, "COM3")


def test_resume_scans_without_waiting_for_interval(w, bridge):
    d = w.add("COM3")
    b = bridge(rescan=30.0)
    assert not_found(b)
    b.pause_board()
    d.reply = GOOD
    b.resume_board()
    assert found(b, "COM3")                                         # §3.3 item 1


def test_pause_stopped_auto_bridge(w, bridge):
    b = bridge(start=False)
    assert b.pause_board("COM7") is False
    assert b.status()["board_search"] is None                       # §11.11
    assert b.status()["board_error"] != "board not found"


# ================================================= §11.13 - §11.15 rulings
@pytest.mark.parametrize("board", ["auto", "COM5"])
def test_status_board_paused(w, bridge, board):
    w.add("COM7", reply=GOOD)
    w.add("COM5", listed=False)
    b = bridge(board=board)
    port = "COM7" if board == "auto" else "COM5"
    assert found(b, port)
    assert b.status()["board_paused"] is False                      # §11.13
    assert b.pause_board(port) is True
    assert b.status()["board_paused"] is True
    b.resume_board()
    assert b.status()["board_paused"] is False


def test_complete_lines_in_leftover_are_routed_without_more_board_data(w, bridge):
    """§11.14: pong, two complete lines and half a line arrive together."""
    hosts_open = threading.Event()
    d = w.add("COM7")

    def answer(n):
        def later():                           # the pong is sent only once the host ports are open
            hosts_open.wait(5.0)
            d.feed(GOOD + b'{"k":"diag","n":1}\n' + b"ok\n" + b'{"k":"di')
        threading.Thread(target=later, daemon=True).start()

    d.reply = answer
    b = bridge(probe=10.0)
    assert wait_for(lambda: b.status()["sys"]["open"] and b.status()["ai"]["open"])
    hosts_open.set()
    assert found(b, "COM7")
    assert wait_for(lambda: w.dev("COM21").written() == b'{"k":"diag","n":1}\n', timeout=1.0)
    assert wait_for(lambda: w.dev("COM23").written() == b"ok\n", timeout=1.0)
    d.feed(b'ag","n":2}\n')                    # the unfinished part stayed buffered
    assert wait_for(lambda: w.dev("COM21").written()
                    == b'{"k":"diag","n":1}\n{"k":"diag","n":2}\n')


def test_port_disappearing_does_not_start_a_scan(w, bridge):
    w.add("COM3")
    w.add("COM4")
    b = bridge(rescan=30.0)
    assert not_found(b)
    w.remove("COM4")
    time.sleep(0.6)                            # >> enum_interval 0.05
    assert w.dev("COM3").open_count == 1                            # §11.15


def _new_ports_then_first_scan_done(w, b, names):
    w.ports = w.ports + [info(n) for n in names]                    # one atomic change
    # The new ports sort last, so once each was opened and closed again the scan has ended.
    # (Status is no sync point: it stays "searching" until the retry, §11.24.)
    assert wait_for(lambda: all(w.dev(n).open_count == 1 and not w.dev(n).is_open_now for n in names))
    assert w.dev("COM3").open_count == 2                            # it was a full round (§11.5)
    time.sleep(0.15)                                                # let the retry get scheduled


def test_removing_new_port_cancels_its_pending_retry(w, bridge):
    w.add("COM3")
    w.dev("COM9")
    b = bridge(rescan=30.0, delay=1.5)
    assert not_found(b)
    _new_ports_then_first_scan_done(w, b, ["COM9"])
    w.remove("COM9")
    assert wait_for(lambda: b.status()["board_search"] == "not_found", timeout=0.8)   # §11.24
    time.sleep(2.2)                            # past the retry time
    assert w.dev("COM3").open_count == 2                            # §11.5, §11.15


def test_removing_one_new_port_keeps_the_other_ports_retry(w, bridge):
    w.add("COM3")
    w.dev("COM9"), w.dev("COM11")
    b = bridge(rescan=30.0, delay=1.5)
    assert not_found(b)
    _new_ports_then_first_scan_done(w, b, ["COM9", "COM11"])
    w.remove("COM9")
    assert wait_for(lambda: w.dev("COM11").open_count == 2, timeout=5.0)      # §11.15 "that port"
    assert w.dev("COM9").open_count == 1


def test_pause_returns_only_after_scan_handle_is_closed(w, bridge, monkeypatch):
    """§11.4: pause_board() may not report True while a scan handle is still open (slow close)."""
    real_close = Port.close

    def slow_close(self):
        if self.port == "COM3" and self.is_open:
            time.sleep(0.4)
        real_close(self)

    monkeypatch.setattr(Port, "close", slow_close)
    w.add("COM3")
    b = bridge(probe=5.0)
    assert wait_for(lambda: w.dev("COM3").is_open_now)
    assert b.pause_board("COM3") is True
    assert not w.dev("COM3").is_open_now


@pytest.mark.parametrize("event", ["stop", "reconfigure", "pause"])
def test_board_found_after_cancel_is_closed_not_adopted(w, bridge, monkeypatch, tmp_path, event):
    """§3.3 / §11.4: stop()/reconfigure() land between the pong and the hand-over to core."""
    from tools.bridge import core
    real = D().find_board
    fired = threading.Event()
    box = {}

    def find_then_interrupt(*a, **k):
        res = real(*a, **k)
        if res is not None and not fired.is_set():
            if event == "stop":
                box["b"].stop()
            elif event == "pause":
                # pause_board() waits for this very thread, so it has to run on another one.
                t = threading.Thread(target=lambda: box.update(paused=box["b"].pause_board("COM7")),
                                     daemon=True)
                box["t"] = t
                t.start()
                assert wait_for(lambda: box["b"].status()["board_paused"])
            else:
                box["b"].reconfigure(make_cfg(tmp_path, board="COM5", sys="COM21", ai="COM23",
                                              host_mode="serial"))
            fired.set()
        return res

    # §11.1: Bridge uses detect.find_board; patch whichever name core calls it by.
    monkeypatch.setattr(D(), "find_board", find_then_interrupt)
    if hasattr(core, "find_board"):
        monkeypatch.setattr(core, "find_board", find_then_interrupt)
    w.add("COM7", reply=GOOD)
    w.add("COM5", listed=False)
    b = bridge(start=False)
    box["b"] = b
    b.start()
    assert fired.wait(2.0)
    if event == "pause":
        box["t"].join(4.0)
        assert box.get("paused") is True                            # §11.4
    assert wait_for(lambda: not w.dev("COM7").is_open_now, timeout=1.0)
    assert b.status()["board_port"] != "COM7"


# ========================================================= §11.19 - §11.23
def test_leftover_precedes_later_board_bytes_with_slow_host_open(w, bridge):
    """§11.19 (Reviewer1 repro): the sys host port blocks 0.4 s in open() and then fails."""
    class SlowSys(Port):
        def open(self):
            if self.port == "COM21":
                time.sleep(0.4)
                raise serial.SerialException("sys port stuck")
            super().open()

    d = w.add("COM7")

    def answer(n):
        d.feed(PONG + b'\ncm {"first":')
        t = threading.Timer(0.1, d.feed, args=(b'1}\ncm second\n',))
        t.daemon = True
        t.start()

    d.reply = answer
    w.factory = lambda: SlowSys(w)
    b = bridge(start=False, probe=1.0)
    got = []
    b.on_cmd_reply = got.append
    b.start()
    assert wait_for(lambda: len(got) >= 2, timeout=6.0), got
    assert got == [b'cm {"first":1}\n', b'cm second\n']


@pytest.fixture
def blocking_comports(w):
    """comports() hangs while `block` is set; `release` lets every call return."""
    block, release = threading.Event(), threading.Event()
    callers = []
    real = w.comports

    def comports():
        callers.append(threading.current_thread().name)
        if block.is_set():
            release.wait(20.0)
        return real()

    w.comports = comports
    yield SimpleNamespace(block=block, release=release, callers=callers)
    release.set()


def _hung_no_board(w, bridge, blocking_comports):
    blocking_comports.block.set()
    w.add("COM5", listed=False)
    sp, ap = _free_port(), _free_port()
    b = bridge(host_mode="tcp", sys_tcp_port=sp, ai_tcp_port=ap)
    assert wait_for(lambda: blocking_comports.callers and b.status()["sys"]["connected"]
                    and b.status()["ai"]["connected"])
    return b, sp, ap


def test_hung_comports_does_not_stall_host_sides(w, bridge, blocking_comports):
    b, sp, ap = _hung_no_board(w, bridge, blocking_comports)
    for side, port in (("sys", sp), ("ai", ap)):
        with socket.create_connection(("127.0.0.1", port), timeout=2) as c:
            c.sendall(b'{"k":"live"}\n')
            assert wait_for(lambda: b.status()[side]["dropped"] == 1, timeout=1.5)      # §11.20
    assert "CenterMonitorBridge" not in blocking_comports.callers                    # §11.20


def test_hung_comports_does_not_slow_pause(w, bridge, blocking_comports):
    b, _, _ = _hung_no_board(w, bridge, blocking_comports)
    t0 = time.monotonic()
    assert b.pause_board("COM7") is True                                            # §11.20
    assert time.monotonic() - t0 < 1.5


def test_hung_comports_does_not_slow_reconfigure(w, bridge, tmp_path, blocking_comports):
    b, sp, ap = _hung_no_board(w, bridge, blocking_comports)
    b.reconfigure(make_cfg(tmp_path, board="COM5", host_mode="tcp", sys_tcp_port=sp, ai_tcp_port=ap))
    assert wait_for(lambda: b.status()["board_connected"], timeout=1.5)              # §11.20


def test_comports_hanging_in_periodic_enumeration_does_not_stall_host_sides(w, bridge,
                                                                           blocking_comports):
    """§11.20: the first scan succeeds in enumerating; a later ENUM_INTERVAL call hangs."""
    sp, ap = _free_port(), _free_port()
    b = bridge(host_mode="tcp", sys_tcp_port=sp, ai_tcp_port=ap, rescan=30.0, enum=0.05)
    assert not_found(b)
    before = len(blocking_comports.callers)
    blocking_comports.block.set()
    assert wait_for(lambda: len(blocking_comports.callers) > before)          # enumeration is hung
    time.sleep(0.1)
    with socket.create_connection(("127.0.0.1", sp), timeout=2) as c:
        c.sendall(b'{"k":"live"}\n')
        assert wait_for(lambda: b.status()["sys"]["dropped"] == 1, timeout=1.5)
    assert "CenterMonitorBridge" not in blocking_comports.callers


def test_hung_comports_does_not_stall_forwarding_with_board(w, bridge, blocking_comports):
    w.add("COM7", reply=GOOD)
    b = bridge(enum=0.05)
    assert found(b, "COM7")
    assert wait_for(lambda: b.status()["sys"]["open"])
    blocking_comports.block.set()
    time.sleep(0.2)                                          # several enumeration intervals
    for i in range(3):
        line = b'{"k":"live","n":%d}\n' % i
        w.dev("COM21").feed(line)
        assert wait_for(lambda: line in w.dev("COM7").writes, timeout=1.0)           # §11.20
    assert "CenterMonitorBridge" not in blocking_comports.callers


@pytest.mark.parametrize("attr", ["timeout", "write_timeout"])
def test_adoption_failure_closes_handle_and_recovers(w, bridge, monkeypatch, attr):
    """§11.21: the setter raises only on the already-open handle."""
    failing = threading.Event()
    failing.set()

    class Fussy(Port):
        def __setattr__(self, name, value):
            if name == attr and failing.is_set() and getattr(self, "_open", False):
                raise serial.SerialException("cannot configure port")
            super().__setattr__(name, value)

    crashes = []
    monkeypatch.setattr(threading, "excepthook", crashes.append)
    w.factory = lambda: Fussy(w)
    d = w.add("COM7", reply=GOOD)
    b = bridge(rescan=0.8)
    assert not_found(b)                                                             # §11.21
    assert not d.is_open_now
    st = b.status()
    assert (st["board_connected"], st["board_port"]) == (False, None)
    failing.clear()
    assert found(b, "COM7")                                                         # §3.3 item 4
    assert crashes == []


def _samples(b, seconds):
    seen = []
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        st = b.status()
        seen.append((st["board_search"], st["board_error"], st["board_connected"]))
        time.sleep(0.001)
    return set(seen)


SEARCHING = {("searching", None, False)}


@pytest.mark.parametrize("trigger", ["start", "resume", "reconfigure"])
def test_searching_right_after(w, bridge, tmp_path, trigger):
    """§11.22: no gap with board_search None/not_found before the scan starts."""
    w.add("COM3")
    if trigger == "start":
        b = bridge(start=False, probe=5.0)
        b.start()
    else:
        b = bridge(probe=0.05 if trigger == "resume" else 5.0, delay=30.0)
        if trigger == "resume":
            assert not_found(b)
            b.pause_board()
            b.probe_timeout = 5.0
            b.resume_board()
        else:
            assert wait_for(lambda: w.dev("COM3").is_open_now)
            b.reconfigure(make_cfg(tmp_path, board="auto", sys="COM21", ai="COM23", host_mode="serial"))
    assert _samples(b, 0.3) == SEARCHING


def test_searching_as_soon_as_start_returns(w, bridge, monkeypatch):
    """§11.22: even before the bridge thread has run once (it is held at its entry here)."""
    gate = threading.Event()
    real_start = threading.Thread.start

    def held_start(thread):
        if thread.name == "CenterMonitorBridge":
            run = thread.run
            thread.run = lambda: (gate.wait(5.0), run())
        real_start(thread)

    monkeypatch.setattr(threading.Thread, "start", held_start)
    w.add("COM3")
    b = bridge(start=False)
    b.start()
    try:
        st = b.status()
        assert (st["board_search"], st["board_error"]) == ("searching", None)
    finally:
        gate.set()


def _throttled_drop(w, bridge):
    d = w.add("COM7", reply=GOOD)
    b = bridge(interval=1.5, rescan=30.0)
    assert found(b, "COM7")
    d.inject_read_error = serial.SerialException("glitch 1")
    assert wait_for(lambda: d.open_count == 2) and found(b, "COM7")
    d.inject_read_error = serial.SerialException("glitch 2")           # next drop scan is throttled
    assert wait_for(lambda: not b.status()["board_connected"], timeout=1.0)
    return d, b


def test_searching_during_throttled_drop_scan(w, bridge):
    d, b = _throttled_drop(w, bridge)
    assert {s for s, _, _ in _samples(b, 0.6)} == {"searching"}                     # §11.22
    assert d.open_count == 2                                           # really still waiting
    assert found(b, "COM7")


def test_no_board_error_while_searching_after_drop(w, bridge):
    d, b = _throttled_drop(w, bridge)
    assert {e for s, e, _ in _samples(b, 0.3) if s == "searching"} == {None}        # §11.11


def test_resume_without_answer_gets_one_follow_up_then_normal_rescan(w, bridge):
    """§11.23, the flashing scenario: the board stops answering while paused."""
    times = []
    d = w.add("COM7", reply=GOOD)
    b = bridge(delay=0.5, rescan=3.0, probe=0.1)
    assert found(b, "COM7")
    assert b.pause_board("COM7") is True
    d.reply = lambda n: times.append(time.monotonic())
    t0 = time.monotonic()
    b.resume_board()
    assert wait_for(lambda: len(times) >= 3, timeout=8.0)
    assert times[0] - t0 < 1.0                                       # §3.3 item 1: at once
    first_gap, second_gap = times[1] - times[0], times[2] - times[1]
    assert 0.55 <= first_gap < 2.0              # probe 0.1 + new_port_delay 0.5 (not 3 s)
    assert second_gap >= 2.9                    # then RESCAN_INTERVAL, no second quick retry


def test_resume_follow_up_finds_a_still_booting_board(w, bridge):
    d = w.add("COM7", reply=GOOD)
    b = bridge(delay=0.3, rescan=30.0)
    assert found(b, "COM7")
    b.pause_board("COM7")
    start = d.pings
    d.reply = lambda n: GOOD if n >= start + 2 else None
    b.resume_board()
    assert found(b, "COM7")                                                         # §11.23


# ================================================= §11.24 searching / not_found
def test_searching_while_new_port_retry_is_pending_then_not_found(w, bridge):
    w.add("COM3")
    w.dev("COM9")
    b = bridge(rescan=30.0, delay=1.5)
    assert not_found(b)
    _new_ports_then_first_scan_done(w, b, ["COM9"])
    assert _samples(b, 0.5) == SEARCHING                                            # §11.24
    assert w.dev("COM9").open_count == 1                            # the retry is still pending
    assert wait_for(lambda: w.dev("COM9").open_count == 2, timeout=5.0)
    assert not_found(b)                                             # only RESCAN_INTERVAL left
    assert {x for x, _, _ in _samples(b, 0.4)} == {"not_found"}                     # §11.24


def test_searching_while_resume_follow_up_is_pending_then_not_found(w, bridge):
    d = w.add("COM7", reply=GOOD)
    b = bridge(delay=1.5, rescan=30.0)
    assert found(b, "COM7")
    assert b.pause_board("COM7") is True
    d.reply = None
    n = d.open_count
    b.resume_board()
    assert wait_for(lambda: d.open_count == n + 1 and not d.is_open_now)
    time.sleep(0.15)
    assert _samples(b, 0.5) == SEARCHING                                            # §11.24
    assert d.open_count == n + 1
    assert wait_for(lambda: d.open_count == n + 2, timeout=5.0)
    assert not_found(b)
    assert {x for x, _, _ in _samples(b, 0.4)} == {"not_found"}                     # §11.24


def test_not_found_while_only_the_periodic_rescan_is_pending(w, bridge):
    w.add("COM3")
    b = bridge(rescan=30.0)
    assert not_found(b)
    assert _samples(b, 0.5) == {("not_found", "board not found", False)}            # §11.24, §4


# ================================================== settings label §5/§11.11
class StatusBridge:
    def __init__(self, **status):
        base = dict(running=True, board_auto=True, board_paused=False, board_connected=False,
                    board_port=None, board_search=None, board_error=None)
        base.update(status)
        self._status = base

    def status(self):
        return dict(self._status)


def label(bridge_):
    from tools.bridge import settings_ui
    return settings_ui._board_status_text(bridge_)


@pytest.mark.parametrize("status,expected", [
    (dict(board_auto=False, board_connected=True, board_port="COM5"), ""),
    (dict(board_auto=False, running=False), ""),
    (dict(running=False), "Stopped"),
    (dict(board_paused=True), "Paused"),
    (dict(board_connected=True, board_port="COM7"), "Detected: COM7"),
    (dict(board_search="searching"), "Searching…"),
    (dict(board_search="not_found"), "Not found"),
])
def test_settings_board_label(status, expected):
    assert label(StatusBridge(**status)) == expected                                # §11.11


def test_settings_board_label_without_bridge():
    assert label(None) == ""                                                        # §11.11


def test_settings_label_does_not_fall_back_to_paused():
    assert label(StatusBridge(board_search=None)) != "Paused"                       # §11.22


def test_settings_label_stopped_wins_over_paused():
    assert label(StatusBridge(running=False, board_paused=True)) == "Stopped"       # §11.25


def test_tray_stopped_wins_over_paused(tray):
    side = dict(mode="serial", port="", error=None, last_rx=None, lines_in=0, open=False)
    fake = StatusBridge(running=False, board_paused=True, board_dropped=0,
                        sys=dict(side), ai=dict(side))
    fake.config = {"board": "auto", "board_mode": "usb"}
    shows(tray(fake), "Board: Auto — stopped")                                      # §11.25


# ============================================================ flash window §6
class FakeVar:
    def __init__(self, master=None, value=""):
        self.value = value

    def get(self):
        return self.value

    def set(self, value):
        self.value = value


class FakeWidget:
    def __init__(self, ui, kind, *args, **kw):
        self.kind, self.options, self.text = kind, dict(kw), ""
        ui.widgets.append(self)

    def configure(self, **kw):
        self.options.update(kw)

    def insert(self, where, text):
        self.text += text

    def __setitem__(self, key, value):
        self.options[key] = value

    def winfo_reqwidth(self):
        return 100

    def __getattr__(self, name):                  # pack, see, ...
        return lambda *a, **k: None


class FakeUI:
    """Stands in for tk/ttk/messagebox; `script(ui)` drives the window from its own loop."""

    def __init__(self, script):
        self.script, self.widgets, self.queue = script, [], []
        self.alive, self.errors = True, []
        self.bindings, self._ids = {}, 0

    # root / window
    def after(self, ms, fn=None, *args):
        self._ids += 1
        due = time.monotonic() + (0 if ms == "idle" else ms / 1000)
        self.queue.append((due, fn, args, self._ids))
        return self._ids

    def after_idle(self, fn, *args):
        return self.after("idle", fn, *args)

    def after_cancel(self, ident):
        self.queue = [x for x in self.queue if x[3] != ident]

    def bind(self, sequence, fn, add=None):
        self.bindings.setdefault(sequence, []).append(fn)

    def protocol(self, name, fn):
        self.close = fn

    def destroy(self):
        if self.alive:
            self.alive = False
            for fn in self.bindings.get("<Destroy>", []):
                fn(SimpleNamespace(widget=self))

    def winfo_exists(self):
        return self.alive

    def winfo_reqheight(self):
        return 400

    def __getattr__(self, name):                  # title, minsize, geometry, deiconify, ...
        return lambda *a, **k: None

    def mainloop(self):
        end = time.monotonic() + 8.0
        while self.alive:
            assert time.monotonic() < end, "flash window script did not finish"
            now = time.monotonic()
            due = [x for x in self.queue if x[0] <= now]
            self.queue = [x for x in self.queue if x[0] > now]
            for _, fn, args, _ident in due:
                if self.alive:
                    fn(*args)
            if self.alive and self.script(self):
                self.alive = False
            time.sleep(0.005)

    # widgets
    def button(self, text):
        return next(x for x in self.widgets if x.kind == "Button" and x.options.get("text") == text)

    @property
    def port_box(self):
        return next(x for x in self.widgets if x.kind == "Combobox")

    @property
    def port(self):
        return self.port_box.options["textvariable"].get()

    @property
    def result(self):
        return [x.options["textvariable"].get() for x in self.widgets
                if x.kind == "Label" and "textvariable" in x.options][0]

    @property
    def log(self):
        return "".join(x.text for x in self.widgets if x.kind == "Text")


class FlashBridge:
    def __init__(self, events, board="auto", board_port="COM7"):
        self.config = {"board": board, "board_mode": "usb"}
        self.events, self.board_port = events, board_port

    def status(self):
        return {"board_port": self.board_port, "running": True}

    def pause_board(self, port=None):
        self.events.append(("pause", port))
        return True

    def resume_board(self):
        self.events.append(("resume",))


@pytest.fixture
def flash_window(monkeypatch, w, tmp_path):
    """Run FlashWindow without a display; returns (ui, events)."""
    from tools.bridge import flash_ui
    events = []

    def _run(script, bridge_=None, port=None, config=None, flash_ok=True):
        ui = FakeUI(script)
        ui.events = events

        def widget(kind):
            return lambda *a, **k: FakeWidget(ui, kind, *a, **k)

        def run_flash(args, line):
            events.append(("flash", args))
            if not flash_ok:
                raise OSError("esptool failed")
            return True

        monkeypatch.setattr(flash_ui, "tk", SimpleNamespace(
            Toplevel=lambda parent: ui, StringVar=FakeVar, Text=widget("Text"),
            TclError=tkinter.TclError))
        monkeypatch.setattr(flash_ui, "ttk", SimpleNamespace(
            **{k: widget(k) for k in ("Label", "Combobox", "Button", "Frame", "Entry")}))
        monkeypatch.setattr(flash_ui, "messagebox", SimpleNamespace(
            askokcancel=lambda *a, **k: True, askyesno=lambda *a, **k: True,
            showerror=lambda *a, **k: ui.errors.append(a), showinfo=lambda *a, **k: None))
        monkeypatch.setattr(flash_ui, "_flash_marker", lambda: None)
        monkeypatch.setattr(flash_ui.flash, "load_manifest", lambda path: {})
        monkeypatch.setattr(flash_ui.flash, "esptool_args", lambda m, d, p: p)
        monkeypatch.setattr(flash_ui.flash, "run_flash", run_flash)
        monkeypatch.setattr(flash_ui, "list_ports", SimpleNamespace(comports=w.comports))
        monkeypatch.setattr(flash_ui, "serial", SimpleNamespace(Serial=w.factory), raising=False)
        cfg = config or {"board": "auto", "board_mode": "usb", "host_mode": "serial",
                         "sys": "COM21", "ai": "COM23"}
        # PHASE9 §11.15: the fake ui runs _open at once on a fake root; the test drives timers.
        fake_root = SimpleNamespace(after=ui.after, after_idle=ui.after_idle,
                                    after_cancel=ui.after_cancel, winfo_exists=lambda: True)
        fake_ui = SimpleNamespace(call=lambda fn: (fn(fake_root), True)[1])
        assert flash_ui.FlashWindow(bridge_, cfg, tmp_path, ui=fake_ui).show(port, None) is True
        ui.mainloop()
        return ui, events

    return _run


def click_flash_then_wait(port=None):
    state = {"clicked": False}

    def script(ui):
        if not state["clicked"]:
            state["clicked"] = True
            if port:
                ui.port_box.options["textvariable"].set(port)
            ui.button("Flash").options["command"]()
            return False
        return "Flash succeeded" in ui.result or "Flash failed" in ui.result

    return script


@pytest.mark.parametrize("flash_ok", [True, False])
def test_flash_window_auto_bridge_always_pauses_and_resumes(flash_window, flash_ok):
    events = []
    br = FlashBridge(events)
    ui, ev = flash_window(lambda ui: True, br)          # build once to share the event list
    br.events = ev
    ui, ev = flash_window(click_flash_then_wait("COM9"), br, flash_ok=flash_ok)
    assert ev == [("pause", "COM9"), ("flash", "COM9"), ("resume",)]                # §11.3


@pytest.mark.parametrize("selected,paused", [("COM5", True), ("COM9", False)])
def test_flash_window_fixed_bridge_pauses_only_matching_port(flash_window, selected, paused):
    br = FlashBridge([], board="COM5", board_port="COM5")
    ui, ev = flash_window(lambda ui: True, br, config={"board": "COM5"})
    br.events = ev
    flash_window(click_flash_then_wait(selected), br, config={"board": "COM5"})
    flashing = [("flash", selected)]
    assert ev == ([("pause", selected)] + flashing + [("resume",)] if paused else flashing)   # §11.3


@pytest.mark.parametrize("detected,port,text", [
    ("COM7", "COM7", None),
    (None, "", "Board not detected — choose a port"),
])
def test_flash_window_prefills_from_running_auto_bridge(flash_window, w, detected, port, text):
    ui, ev = flash_window(lambda ui: True, FlashBridge([], board_port=detected))
    assert ui.port == port and ev == [] and w.open_log == []                        # §6
    if text:
        assert ui.result == text


def settle(seconds, then):
    """Wait until `then(ui)` holds, then keep the window up `seconds` more (to catch auto-start)."""
    mark = []

    def script(ui):
        if not mark and then(ui):
            mark.append(time.monotonic())
        return bool(mark) and time.monotonic() - mark[0] >= seconds

    return script


def test_flash_port_auto_scans_then_starts(flash_window, w):
    w.add("COM7", reply=GOOD)
    ui, ev = flash_window(lambda ui: "Flash succeeded" in ui.result, port="auto")
    assert ev == [("flash", "COM7")] and ui.port == "COM7"                          # §11.9
    assert "Detected board on COM7" in ui.log                                       # §6
    assert w.all_closed()                                                           # §6 handle closed


def test_flash_without_port_only_fills_the_field(flash_window, w):
    w.add("COM7", reply=GOOD)
    ui, ev = flash_window(settle(0.4, lambda ui: ui.port == "COM7"))
    assert ev == [] and w.all_closed()                                              # §11.9
    assert ui.button("Flash").options.get("state") == "normal"


def test_flash_port_auto_not_found_does_not_start(flash_window, w):
    w.add("COM3")
    text = "Board not detected — choose a port"
    ui, ev = flash_window(settle(0.3, lambda ui: ui.result == text), port="auto")
    assert ev == [] and ui.port == "" and w.all_closed()                            # §6
    assert ui.button("Flash").options.get("state") == "normal"
    assert ui.port_box.options.get("state") == "normal"


def test_flash_scan_excludes_serial_host_ports(flash_window, w):
    w.ports = [info("COM21"), info("COM23")]
    text = "Board not detected — choose a port"
    ui, ev = flash_window(lambda ui: ui.result == text, port="auto")
    assert w.open_log == []                                                         # §3.1


def test_flash_window_disabled_while_scanning_and_close_cancels(flash_window, w):
    w.add("COM3")
    w.add("COM4", reply=GOOD)
    seen = {}

    def script(ui):
        if w.dev("COM3").is_open_now:
            seen["states"] = (ui.button("Flash").options.get("state"),
                              ui.port_box.options.get("state"))
            ui.close()
        return False

    flash_window(script, port="auto")
    assert seen["states"] == ("disabled", "disabled")                               # §11.12
    assert wait_for(lambda: not w.dev("COM3").is_open_now, timeout=0.6)             # §11.12 cancel
    time.sleep(1.2)
    assert w.dev("COM4").open_count == 0


# ============================================================== tray §5/§11.11
class FakeIcon:
    last = None

    def __init__(self, name, icon=None, title=None, menu=None, **kw):
        self.name, self.icon, self.title, self.menu = name, icon, title or "", menu
        self.visible = False
        FakeIcon.last = self

    def run(self, setup=None):
        setup(self)

    def stop(self):
        pass

    def update_menu(self):
        pass


@pytest.fixture
def tray(monkeypatch):
    from tools.bridge import tray as traymod
    monkeypatch.setattr(traymod.pystray, "Icon", FakeIcon)
    threads = []

    def _start(b):
        FakeIcon.last = None
        t = threading.Thread(target=traymod.run_tray, args=(b, lambda: None, lambda: None), daemon=True)
        t.start()
        assert wait_for(lambda: FakeIcon.last is not None and FakeIcon.last.menu is not None)
        icon = FakeIcon.last
        threads.append((t, icon))
        return icon

    yield _start
    for t, icon in threads:
        for item in icon.menu:
            if item.text == "Quit":
                item(icon)
        t.join(timeout=2)


def board_row(icon):
    return next(item.text for item in icon.menu if item.text.startswith("Board"))


def shows(icon, row, tip=None):
    ok = wait_for(lambda: board_row(icon) == row and (tip or row) in icon.title, timeout=2.5)
    assert ok, (board_row(icon), icon.title)


def test_tray_auto_connected_paused_stopped(w, bridge, tray):
    w.add("COM7", reply=GOOD)
    b = bridge()
    assert found(b, "COM7")
    icon = tray(b)
    shows(icon, "Board: Auto → COM7 ok")                            # §5
    b.pause_board("COM7")
    shows(icon, "Board: Auto — paused")                             # §11.11
    b.resume_board()
    assert found(b, "COM7")
    b.stop()
    shows(icon, "Board: Auto — stopped")                            # §11.11


def test_tray_auto_searching(w, bridge, tray):
    w.add("COM3")
    b = bridge(probe=10.0)
    assert wait_for(lambda: b.status()["board_search"] == "searching")
    shows(tray(b), "Board: Auto (searching…)")                      # §5


def test_tray_auto_not_found(w, bridge, tray):
    b = bridge()
    assert not_found(b)
    shows(tray(b), "Board: Auto — not found")                       # §5


def test_tray_fixed_port_unchanged(w, bridge, tray):
    w.add("COM5", listed=False)
    b = bridge(board="COM5")
    assert found(b, "COM5")
    shows(tray(b), "Board COM5: connected", "Board: COM5 ok")       # §5 "as before" (HEAD tray.py)


# ================================================================ CLI §6/§11.10
@pytest.fixture
def cli(monkeypatch):
    from tools.bridge import config
    main_mod = importlib.import_module("tools.bridge.__main__")
    seen = []

    class FakeBridge:
        def __init__(self, cfg, *a, **k):
            seen.append(dict(cfg))

        def start(self):
            pass

        def stop(self):
            pass

        def status(self):
            side = {"lines_in": 0}
            return {"running": True, "board_connected": False, "board_auto": True, "board_port": None,
                    "board_search": "searching", "board_error": None, "sys": side, "ai": side}

    def interrupt(_):
        raise KeyboardInterrupt

    monkeypatch.setattr(main_mod, "Bridge", FakeBridge)

    def run(*argv, saved_board="COM5", host_mode="serial"):
        config.save({**config.DEFAULTS, "board": saved_board, "host_mode": host_mode}, None)
        with monkeypatch.context() as m:
            m.setattr(main_mod.time, "sleep", interrupt)
            main_mod.main(["--no-tray", *argv])
        return seen, get(config.load(None), "board")

    run.seen = seen
    return run


@pytest.mark.parametrize("value", ["auto", "AUTO", " Auto "])
def test_cli_board_auto_for_this_run_only(cli, value):
    seen, on_disk = cli("--board", value)
    assert seen[-1]["board"] == "auto"                              # §6, §11.10
    assert on_disk == "COM5"


@pytest.mark.parametrize("value", ["", "   "])
def test_cli_blank_board_is_still_an_error(cli, value):
    with pytest.raises(SystemExit) as e:
        cli("--board", value)
    assert e.value.code == 2 and cli.seen == []                     # §11.10


@pytest.mark.parametrize("extra", [
    ("--sys", "COM31", "--ai", "COM33"),
    ("--sys", "auto"),                      # §5: "auto" is not a port name, so it cannot clash
])
def test_cli_board_auto_is_never_a_duplicate_in_serial_mode(cli, extra):
    seen, _ = cli("--board", "auto", *extra, host_mode="serial")
    assert seen[-1]["board"] == "auto"


def test_cli_duplicate_fixed_ports_still_rejected(cli):
    with pytest.raises(SystemExit) as e:
        cli("--board", "COM31", "--sys", "com31")
    assert e.value.code == 2


def test_cli_fixed_board_overrides_saved_auto(cli):
    seen, on_disk = cli("--board", "COM9", saved_board="auto")
    assert seen[-1]["board"] == "COM9" and on_disk == "auto"
