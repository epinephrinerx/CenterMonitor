"""PHASE2B §2, §3, §4, §5 (status fields), §6 (CLI overrides), §9, §11: Bridge against fake serial ports."""
import copy
import importlib
import json
import random
import runpy
import sys
import threading
import time

import pytest
import serial

from tools.bridge import config, core

from conftest import get, wait_for

LIMIT = 16384


def wait_all_open(b, sys_open=True, ai_open=True):
    """Wait until board_connected and every enabled host side is open."""
    return wait_for(
        lambda: get(b.status(), "board_connected")
        and (not sys_open or get(b.status(), "sys", "open"))
        and (not ai_open or get(b.status(), "ai", "open"))
    )


def sys_line(i, pad=0):
    return (b'{"k":"live","n":%d,"pad":"' % i) + b"s" * pad + b'"}\n'


def ai_line(i, pad=0):
    return (b'{"v":1,"p":[],"n":%d,"pad":"' % i) + b"a" * pad + b'"}\n'


def feed_chunks(dev, data, rnd, lo=1, hi=7):
    pos = 0
    while pos < len(data):
        n = rnd.randint(lo, hi)
        dev.feed(data[pos:pos + n])
        pos += n


def board_lines(world):
    """Complete lines written to the board; asserts each write() call is exactly one line."""
    out = []
    for w in world.dev("COM5").writes:
        assert w.endswith(b"\n"), "write must carry a whole line incl. \\n"
        assert w.count(b"\n") == 1, "one write() == one line (no merging of two lines)"
        out.append(w)
    return out


# ------------------------------------------------------------------ §2 / §3
def test_board_opened_with_dtr_rts_false_before_open(world, running):
    b = running()
    assert wait_for(lambda: get(b.status(), "board_connected"))
    snap = world.dev("COM5").open_snapshots[0]
    assert snap["dtr"] is False and snap["rts"] is False   # set before open() (anti-reset)
    assert snap["port"] == "COM5"
    assert snap["baudrate"] == 115200
    assert snap["timeout"] is not None and snap["timeout"] <= 0.05


def test_host_ports_opened_at_115200(world, running):
    b = running()
    assert wait_for(lambda: get(b.status(), "sys", "open") and get(b.status(), "ai", "open"))
    for name in ("COM21", "COM23"):
        s = world.dev(name).open_snapshots[0]
        assert s["port"] == name and s["baudrate"] == 115200


def test_factory_called_without_arguments(tmp_path, world):
    calls = []

    def factory(*a, **k):
        calls.append((a, k))
        return world.factory()

    from conftest import make_cfg
    b = core.Bridge(make_cfg(tmp_path, board="COM5", sys="COM21", ai="COM23", host_mode="serial"),
                    port_factory=factory, reconnect_interval=0.02)
    b.start()
    try:
        assert wait_for(lambda: get(b.status(), "board_connected"))
    finally:
        b.stop()
    assert calls and all(a == () and k == {} for a, k in calls)


def test_status_shape_and_initial_values(world, running):
    b = running(start=False)
    st = b.status()
    assert isinstance(st, dict)
    for k in ("running", "board_connected", "board_error", "board_dropped"):
        get(st, k)  # must exist
    assert get(st, "running") is False
    assert get(st, "board_connected") is False
    assert get(st, "board_dropped") == 0
    for side in ("sys", "ai"):
        assert isinstance(get(st, side), dict)
        for f in ("port", "open", "error", "lines_in", "lines_out", "dropped", "last_rx"):
            get(st, side, f)  # must exist
        assert get(st, side, "lines_in") == 0
        assert get(st, side, "lines_out") == 0
        assert get(st, side, "dropped") == 0
        assert get(st, side, "last_rx") is None
    assert get(st, "sys", "port") == "COM21"
    assert get(st, "ai", "port") == "COM23"


def test_core_does_not_import_gui_or_tray_modules(monkeypatch):
    """PHASE2B §2: core.py must never import pystray, tkinter, or PIL."""
    orig = sys.modules["tools.bridge.core"]
    try:
        for prefix in ("pystray", "tkinter", "_tkinter", "PIL"):
            for name in [m for m in list(sys.modules) if m == prefix or m.startswith(prefix + ".")]:
                monkeypatch.setitem(sys.modules, name, None)
            monkeypatch.setitem(sys.modules, prefix, None)
        sys.modules.pop("tools.bridge.core", None)
        fresh = importlib.import_module("tools.bridge.core")
        assert hasattr(fresh, "Bridge") and hasattr(fresh, "overall_color")
    finally:
        sys.modules["tools.bridge.core"] = orig
        if "tools.bridge" in sys.modules:
            setattr(sys.modules["tools.bridge"], "core", orig)


def test_status_running_and_connected_after_start(world, running):
    b = running()
    assert wait_all_open(b)
    st = b.status()
    assert get(st, "running") is True
    assert get(st, "board_error") is None
    assert get(st, "sys", "open") is True and get(st, "ai", "open") is True


def test_stop_is_fast_and_closes_everything(world, running):
    b = running()
    assert wait_all_open(b)
    t0 = time.monotonic()
    b.stop()
    assert time.monotonic() - t0 < 1.0
    st = b.status()
    assert get(st, "running") is False
    assert get(st, "board_connected") is False
    for n in ("COM5", "COM21", "COM23"):
        assert world.dev(n).is_open_now is False, f"{n} must be released after stop()"


def test_stop_while_board_unavailable_is_fast(world, running):
    world.dev("COM5").available = False
    b = running(interval=5.0)
    assert wait_for(lambda: get(b.status(), "board_error"))
    t0 = time.monotonic()
    b.stop()
    assert time.monotonic() - t0 < 1.0
    assert get(b.status(), "running") is False


def test_stop_start_cycle_does_not_leave_duplicate_workers(world, running):
    b = running(interval=0.02)
    assert wait_all_open(b)
    assert world.dev("COM5").open_count == 1
    assert world.dev("COM21").open_count == 1
    assert world.dev("COM23").open_count == 1
    world.dev("COM21").feed(sys_line(1))
    assert wait_for(lambda: world.dev("COM5").writes == [sys_line(1)])

    for cycle in (2, 3):
        b.stop()
        st_stopped = b.status()
        assert get(st_stopped, "running") is False
        assert get(st_stopped, "board_connected") is False
        assert get(st_stopped, "sys", "open") is False
        assert get(st_stopped, "ai", "open") is False

        b.start()
        assert wait_all_open(b)
        time.sleep(0.06)
        st_running = b.status()
        assert get(st_running, "running") is True
        assert get(st_running, "board_connected") is True
        assert get(st_running, "board_error") is None
        assert get(st_running, "sys", "open") is True
        assert get(st_running, "ai", "open") is True
        assert world.dev("COM5").open_count == cycle
        assert world.dev("COM21").open_count == cycle
        assert world.dev("COM23").open_count == cycle

        world.dev("COM21").feed(sys_line(cycle))
        assert wait_for(lambda: len(world.dev("COM5").writes) == cycle)
        assert world.dev("COM5").writes[-1] == sys_line(cycle)


# ---------------------------------------------------------------- §4 host->board
def test_interleaved_chunked_lines_arrive_whole_and_ordered(world, running):
    b = running()
    assert wait_for(lambda: get(b.status(), "board_connected"))
    n = 60
    sys_lines = [sys_line(i, pad=i * 3) for i in range(n)]
    ai_lines = [ai_line(i, pad=i * 5) for i in range(n)]
    rs, ra = random.Random(1), random.Random(2)
    ts = threading.Thread(target=feed_chunks, args=(world.dev("COM21"), b"".join(sys_lines), rs))
    ta = threading.Thread(target=feed_chunks, args=(world.dev("COM23"), b"".join(ai_lines), ra))
    ts.start(); ta.start(); ts.join(); ta.join()
    assert wait_for(lambda: len(world.dev("COM5").writes) == 2 * n, timeout=5)
    got = board_lines(world)
    assert [l for l in got if b'"k":"live"' in l] == sys_lines     # per-side order kept
    assert [l for l in got if b'"v":1' in l] == ai_lines
    assert sorted(got) == sorted(sys_lines + ai_lines)             # nothing mixed, nothing lost
    st = b.status()
    assert get(st, "sys", "lines_in") == n and get(st, "ai", "lines_in") == n
    assert get(st, "sys", "dropped") == 0 and get(st, "ai", "dropped") == 0


def test_alternating_single_threaded_chunks(world, running):
    """Deterministic interleave: 1..7 byte pieces taken alternately from each side."""
    b = running()
    assert wait_for(lambda: get(b.status(), "board_connected"))
    n = 25
    sd, ad = b"".join(sys_line(i, 10) for i in range(n)), b"".join(ai_line(i, 10) for i in range(n))
    si = ai = 0
    k = 0
    while si < len(sd) or ai < len(ad):
        c = (k % 7) + 1
        world.dev("COM21").feed(sd[si:si + c]); si += c
        world.dev("COM23").feed(ad[ai:ai + (8 - c)]); ai += 8 - c
        k += 1
    assert wait_for(lambda: len(world.dev("COM5").writes) == 2 * n, timeout=5)
    got = board_lines(world)
    assert [l for l in got if b"live" in l] == [sys_line(i, 10) for i in range(n)]
    assert [l for l in got if b'"v":1' in l] == [ai_line(i, 10) for i in range(n)]


def test_content_not_modified_cr_kept_nothing_added(world, running):
    b = running()
    assert wait_for(lambda: get(b.status(), "board_connected"))
    lines = [b'{"k":"live"}\r\n', b"ping\r\n", b"  ping  \n", b"\n", b"\r\n", b"garbage \xff\xfe\n"]
    for l in lines:
        world.dev("COM21").feed(l)
    assert wait_for(lambda: len(world.dev("COM5").writes) == len(lines))
    assert world.dev("COM5").writes == lines


def test_partial_line_is_held_until_newline(world, running):
    b = running()
    assert wait_for(lambda: get(b.status(), "board_connected"))
    world.dev("COM21").feed(b'{"k":"li')
    time.sleep(0.1)
    assert world.dev("COM5").writes == []
    assert get(b.status(), "sys", "lines_in") == 0
    world.dev("COM21").feed(b've"}\n')
    assert wait_for(lambda: world.dev("COM5").writes == [b'{"k":"live"}\n'])


def test_partial_lines_of_two_sides_do_not_mix(world, running):
    b = running()
    assert wait_for(lambda: get(b.status(), "board_connected"))
    world.dev("COM21").feed(b'{"k":"live",')
    world.dev("COM23").feed(b'{"v":1,')
    time.sleep(0.05)
    world.dev("COM21").feed(b'"n":1}\n')
    world.dev("COM23").feed(b'"n":2}\n')
    assert wait_for(lambda: len(world.dev("COM5").writes) == 2)
    assert sorted(world.dev("COM5").writes) == sorted([b'{"k":"live","n":1}\n', b'{"v":1,"n":2}\n'])


def test_status_counters_and_last_rx(world, running):
    b = running()
    assert wait_for(lambda: get(b.status(), "board_connected"))
    t0 = time.monotonic()
    for i in range(3):
        world.dev("COM21").feed(sys_line(i))
    assert wait_for(lambda: get(b.status(), "sys", "lines_in") == 3)
    st = b.status()
    t1 = time.monotonic()
    assert get(st, "ai", "lines_in") == 0 and get(st, "ai", "last_rx") is None
    lr = get(st, "sys", "last_rx")
    assert lr is not None and t0 <= lr <= t1                       # monotonic clock
    world.dev("COM23").feed(ai_line(0))
    assert wait_for(lambda: get(b.status(), "ai", "lines_in") == 1)
    assert get(b.status(), "ai", "last_rx") is not None


# ----------------------------------------------------------------- limits
def test_6kb_line_passes(world, running):
    b = running()
    assert wait_for(lambda: get(b.status(), "board_connected"))
    line = b'{"k":"minute","pad":"' + b"m" * 6000 + b'"}\n'
    feed_chunks(world.dev("COM21"), line, random.Random(3), 1, 500)
    assert wait_for(lambda: world.dev("COM5").writes == [line])
    assert get(b.status(), "sys", "dropped") == 0


def test_20kb_line_dropped_then_next_line_passes(world, running):
    b = running()
    assert wait_for(lambda: get(b.status(), "board_connected"))
    big = b'{"k":"minute","pad":"' + b"x" * 20000 + b'"}\n'
    ok = sys_line(1)
    feed_chunks(world.dev("COM21"), big + ok, random.Random(4), 1, 700)
    assert wait_for(lambda: world.dev("COM5").writes == [ok])
    st = b.status()
    assert get(st, "sys", "dropped") == 1
    assert get(st, "sys", "lines_in") == 1
    assert get(st, "ai", "dropped") == 0


def test_ai_side_20kb_line_dropped_counts_on_ai(world, running):
    b = running()
    assert wait_for(lambda: get(b.status(), "board_connected"))
    big = b'{"v":1,"pad":"' + b"x" * 20000 + b'"}\n'
    ok = ai_line(7)
    world.dev("COM23").feed(big + ok)
    assert wait_for(lambda: world.dev("COM5").writes == [ok])
    st = b.status()
    assert get(st, "ai", "dropped") == 1 and get(st, "sys", "dropped") == 0


def test_limit_boundary_16384_ok_16385_dropped(world, running):
    b = running()
    assert wait_for(lambda: get(b.status(), "board_connected"))
    prefix = b'{"k":"p","pad":"'
    suffix = b'"}'
    def mk(total):
        return prefix + b"z" * (total - len(prefix) - len(suffix)) + suffix
    exact, over = mk(LIMIT), mk(LIMIT + 1)         # sizes exclude the trailing \n
    assert len(exact) == LIMIT and len(over) == LIMIT + 1
    tail = sys_line(9)
    world.dev("COM21").feed(exact + b"\n" + over + b"\n" + tail)
    assert wait_for(lambda: len(world.dev("COM5").writes) == 2)
    assert world.dev("COM5").writes == [exact + b"\n", tail]
    assert get(b.status(), "sys", "dropped") == 1


def test_one_dropped_line_not_counted_twice_across_chunks(world, running):
    b = running()
    assert wait_for(lambda: get(b.status(), "board_connected"))
    for _ in range(40):
        world.dev("COM21").feed(b"q" * 1000)       # 40 KB without newline
    time.sleep(0.2)
    world.dev("COM21").feed(b"\n" + sys_line(2))
    assert wait_for(lambda: world.dev("COM5").writes == [sys_line(2)])
    assert get(b.status(), "sys", "dropped") == 1


def test_board_to_host_line_over_limit_dropped(world, running):
    b = running()
    assert wait_all_open(b)
    big = b"err " + b"y" * (LIMIT + 10) + b"\n"
    world.dev("COM5").feed(big + b"ok\n")
    assert wait_for(lambda: world.dev("COM23").written() == b"ok\n")
    assert world.dev("COM21").written() == b""
    assert get(b.status(), "board_dropped") == 1


def test_board_to_host_limit_boundary_16384_ok_16385_dropped(world, running):
    b = running()
    assert wait_all_open(b)
    exact = b"ok " + b"y" * (LIMIT - 3)
    over = b"err " + b"y" * (LIMIT + 1 - 4)
    assert len(exact) == LIMIT and len(over) == LIMIT + 1
    tail = b"pong\n"
    world.dev("COM5").feed(exact + b"\n" + over + b"\n" + tail)
    assert wait_for(lambda: world.dev("COM23").written() == exact + b"\n" + tail)
    assert world.dev("COM21").written() == b""
    assert get(b.status(), "board_dropped") == 1
    assert get(b.status(), "ai", "lines_out") == 2


def test_board_to_host_chunked_over_limit_counted_once(world, running):
    b = running()
    assert wait_all_open(b)
    for _ in range(10):
        world.dev("COM5").feed(b"z" * 4000)       # 40 KB across chunks without \n
        assert wait_for(lambda: len(world.dev("COM5").rx) == 0)
    world.dev("COM5").feed(b"\n" + b'{"k":"diag"}\n')
    assert wait_for(lambda: world.dev("COM21").written() == b'{"k":"diag"}\n')
    assert world.dev("COM23").written() == b""
    assert get(b.status(), "board_dropped") == 1


# -------------------------------------------------------------- board failures
def test_board_write_failure_drops_line_and_disconnects(world, running):
    b = running()
    assert wait_for(lambda: get(b.status(), "board_connected"))
    dev = world.dev("COM5")
    dev.available = False                       # stays down after the write error
    dev.fail_write = OSError("device lost")
    world.dev("COM21").feed(sys_line(1))
    assert wait_for(lambda: get(b.status(), "sys", "dropped") == 1)
    st = b.status()
    assert get(st, "board_connected") is False
    assert get(st, "board_error")                # cause recorded
    assert get(st, "sys", "lines_in") == 0       # a dropped line is not counted in lines_in
    # not queued: after the board returns the old line is NOT replayed
    dev.fail_write = None
    dev.available = True
    assert wait_for(lambda: get(b.status(), "board_connected"))
    time.sleep(0.1)
    assert dev.written() == b""


def test_board_write_failure_serial_exception_same_behaviour(world, running):
    import serial
    b = running()
    assert wait_for(lambda: get(b.status(), "board_connected"))
    dev = world.dev("COM5")
    dev.available = False
    dev.fail_write = serial.SerialException("gone")
    world.dev("COM23").feed(ai_line(1))
    assert wait_for(lambda: get(b.status(), "ai", "dropped") == 1)
    assert get(b.status(), "board_connected") is False
    assert get(b.status(), "ai", "lines_in") == 0


def test_lines_dropped_while_board_not_connected_are_not_stored(world, running):
    world.dev("COM5").available = False
    b = running()
    assert wait_for(lambda: get(b.status(), "sys", "open") and get(b.status(), "ai", "open"))
    world.dev("COM21").feed(sys_line(1) + sys_line(2))
    world.dev("COM23").feed(ai_line(1))
    assert wait_for(lambda: get(b.status(), "sys", "dropped") == 2 and get(b.status(), "ai", "dropped") == 1)
    st = b.status()
    assert get(st, "board_connected") is False and get(st, "board_error")
    assert get(st, "sys", "lines_in") == 0 and get(st, "ai", "lines_in") == 0
    world.dev("COM5").available = True
    assert wait_for(lambda: get(b.status(), "board_connected"))
    time.sleep(0.1)
    assert world.dev("COM5").written() == b""
    # and the pipeline works again afterwards
    world.dev("COM21").feed(sys_line(3))
    assert wait_for(lambda: world.dev("COM5").writes == [sys_line(3)])


def test_board_read_exception_disconnects_then_reconnects(world, running):
    b = running(interval=0.03)
    assert wait_all_open(b)
    dev = world.dev("COM5")
    opens_before = dev.open_count
    dev.available = False
    dev.inject_read_error = OSError("usb unplugged")
    assert wait_for(lambda: get(b.status(), "board_connected") is False)
    assert get(b.status(), "board_error")
    assert dev.is_open_now is False              # port closed on error
    time.sleep(0.1)                              # still down -> retries keep failing, no crash
    assert get(b.status(), "board_connected") is False
    assert get(b.status(), "running") is True
    dev.available = True                          # factory/open succeeds again
    assert wait_for(lambda: get(b.status(), "board_connected"), timeout=2)
    assert get(b.status(), "board_error") is None
    assert dev.open_count > opens_before
    # the bridge works again
    world.dev("COM21").feed(sys_line(5))
    assert wait_for(lambda: world.dev("COM5").writes == [sys_line(5)])


def test_board_read_serial_exception_also_reconnects(world, running):
    b = running(interval=0.03)
    assert wait_all_open(b)
    dev = world.dev("COM5")
    dev.available = False
    dev.inject_read_error = serial.SerialException("ClearCommError")
    assert wait_for(lambda: get(b.status(), "board_connected") is False)
    dev.available = True
    assert wait_for(lambda: get(b.status(), "board_connected"), timeout=2)


def test_board_unavailable_at_start_connects_later_and_reopens_dtr_rts_false(world, running):
    dev = world.dev("COM5")
    dev.available = False
    b = running(interval=0.03)
    assert wait_for(lambda: get(b.status(), "board_error"))
    st = b.status()
    assert get(st, "board_connected") is False and get(st, "board_error")
    dev.available = True
    assert wait_for(lambda: get(b.status(), "board_connected"), timeout=2)
    assert get(b.status(), "board_error") is None
    for s in dev.open_snapshots:                 # every (re)open is DTR/RTS off
        assert s["dtr"] is False and s["rts"] is False


def test_host_side_failure_does_not_stop_other_side(world, running):
    world.dev("COM21").available = False         # sys port cannot open
    b = running(interval=0.03)
    assert wait_for(lambda: get(b.status(), "board_connected") and get(b.status(), "ai", "open"))
    st = b.status()
    assert get(st, "sys", "open") is False and get(st, "sys", "error")
    world.dev("COM23").feed(ai_line(1))
    assert wait_for(lambda: world.dev("COM5").writes == [ai_line(1)])
    world.dev("COM5").feed(b"ok\n")
    assert wait_for(lambda: world.dev("COM23").written() == b"ok\n")
    # sys port shows up later -> opened by the retry loop
    world.dev("COM21").available = True
    assert wait_for(lambda: get(b.status(), "sys", "open"), timeout=2)
    world.dev("COM21").feed(sys_line(1))
    assert wait_for(lambda: sys_line(1) in world.dev("COM5").writes)


def test_host_side_read_error_closes_and_reopens_that_side_only(world, running):
    b = running(interval=0.03)
    assert wait_all_open(b)
    dev = world.dev("COM21")
    dev.available = False
    dev.inject_read_error = OSError("virtual port vanished")
    assert wait_for(lambda: get(b.status(), "sys", "open") is False)
    assert get(b.status(), "sys", "error")
    assert get(b.status(), "board_connected") is True
    assert get(b.status(), "ai", "open") is True
    dev.available = True
    assert wait_for(lambda: get(b.status(), "sys", "open"), timeout=2)
    assert get(b.status(), "sys", "error") is None


def test_host_partial_line_discarded_on_disconnect_not_glued(world, running):
    b = running(interval=0.03)
    assert wait_all_open(b)
    dev = world.dev("COM21")
    dev.feed(b'{"stale":"half_')
    assert wait_for(lambda: len(dev.rx) == 0)
    assert world.dev("COM5").writes == []

    dev.available = False
    dev.inject_read_error = OSError("port reset")
    assert wait_for(lambda: get(b.status(), "sys", "open") is False)

    dev.available = True
    assert wait_for(lambda: get(b.status(), "sys", "open"), timeout=2)
    fresh = sys_line(42)
    dev.feed(fresh)
    assert wait_for(lambda: len(world.dev("COM5").writes) == 1)
    assert world.dev("COM5").writes == [fresh]


def test_board_partial_reply_discarded_on_disconnect_not_glued(world, running):
    b = running(interval=0.03)
    assert wait_all_open(b)
    dev = world.dev("COM5")
    dev.feed(b'{"stale_partial":')               # would route to sys if glued onto next line
    assert wait_for(lambda: len(dev.rx) == 0)

    dev.available = False
    dev.inject_read_error = OSError("usb glitch")
    assert wait_for(lambda: get(b.status(), "board_connected") is False)

    dev.available = True
    assert wait_for(lambda: get(b.status(), "board_connected"), timeout=2)
    dev.feed(b"ok\n")
    assert wait_for(lambda: world.dev("COM23").written() == b"ok\n")
    assert world.dev("COM21").written() == b""


# --------------------------------------------------------------- board->host
def test_replies_routed_to_correct_side(world, running):
    b = running()
    assert wait_all_open(b)
    replies = [
        (b'{"k":"diag","ok":1}\n', "sys"),
        (b"pong aimonitor-cyd 1\n", "ai"),
        (b"# nvs aura=1051\n", "sys"),
        (b"ok\n", "ai"),
        (b"\n", "sys"),                                  # empty diag reply
        (b"hello sysmon-esp feed2\n", "sys"),
        (b"hello aimonitor-cyd 1\n", "ai"),
        (b"err json at 3\n", "ai"),
        (b"style 1\n", "ai"),
        (b"rotation 3\n", "ai"),
        (b"\xff\xfe junk\n", "ai"),
        (b"{\xff}\r\n", "sys"),
        (b"\tok\r\n", "ai"),
    ]
    for r, _ in replies:
        world.dev("COM5").feed(r)
    exp_sys = b"".join(r for r, s in replies if s == "sys")
    exp_ai = b"".join(r for r, s in replies if s == "ai")
    assert wait_for(lambda: len(world.dev("COM21").written()) == len(exp_sys)
                    and len(world.dev("COM23").written()) == len(exp_ai))
    assert world.dev("COM21").written() == exp_sys           # lines unchanged, order kept
    assert world.dev("COM23").written() == exp_ai
    st = b.status()
    assert get(st, "sys", "lines_out") == sum(1 for _, s in replies if s == "sys")
    assert get(st, "ai", "lines_out") == sum(1 for _, s in replies if s == "ai")


def test_board_reply_in_chunks_is_reassembled(world, running):
    b = running()
    assert wait_all_open(b)
    data = b"pong aimonitor-cyd 1\n" + b'{"k":"diag"}\n' + b"ok\n"
    feed_chunks(world.dev("COM5"), data, random.Random(5), 1, 4)
    assert wait_for(lambda: world.dev("COM23").written() == b"pong aimonitor-cyd 1\nok\n")
    assert world.dev("COM21").written() == b'{"k":"diag"}\n'


def test_reply_for_closed_side_is_dropped_without_crash(world, running):
    b = running(ai="")                                   # AI side disabled
    assert wait_all_open(b, sys_open=True, ai_open=False)
    world.dev("COM5").feed(b"pong aimonitor-cyd 1\n" + b'{"k":"diag"}\n' + b"ok\n")
    assert wait_for(lambda: world.dev("COM21").written() == b'{"k":"diag"}\n')
    st = b.status()
    assert get(st, "running") is True and get(st, "board_connected") is True
    assert get(st, "ai", "open") is False
    assert world.dev("COM23").open_count == 0            # never opened
    # sys -> board still works
    world.dev("COM21").feed(sys_line(1))
    assert wait_for(lambda: world.dev("COM5").writes == [sys_line(1)])


def test_sys_side_disabled(world, running):
    b = running(sys_="")
    assert wait_all_open(b, sys_open=False, ai_open=True)
    world.dev("COM5").feed(b'{"k":"diag"}\n# log\nok\n')
    assert wait_for(lambda: world.dev("COM23").written() == b"ok\n")
    assert world.dev("COM21").open_count == 0
    assert get(b.status(), "sys", "open") is False
    assert get(b.status(), "running") is True


def test_both_host_sides_disabled_is_stable(world, running):
    b = running(sys_="", ai="")
    assert wait_all_open(b, sys_open=False, ai_open=False)
    world.dev("COM5").feed(b"ok\n{}\n# x\n")
    time.sleep(0.1)
    st = b.status()
    assert get(st, "running") is True and get(st, "board_connected") is True
    assert world.dev("COM21").open_count == 0 and world.dev("COM23").open_count == 0


def test_reply_to_side_whose_write_fails_does_not_kill_bridge(world, running):
    b = running(interval=0.03)
    assert wait_all_open(b)
    dev = world.dev("COM23")
    dev.available = False
    dev.fail_write = OSError("closed")
    world.dev("COM5").feed(b"ok\n")
    assert wait_for(lambda: get(b.status(), "ai", "open") is False)
    st = b.status()
    assert get(st, "ai", "lines_out") == 0
    assert get(st, "ai", "error")
    assert get(st, "board_connected") is True
    world.dev("COM5").feed(b'{"k":"diag"}\n')
    assert wait_for(lambda: world.dev("COM21").written() == b'{"k":"diag"}\n')


def test_write_timeout_on_one_host_side_does_not_stop_other_side(world, running):
    b = running(interval=0.03)
    assert wait_all_open(b)
    ai_dev = world.dev("COM23")
    ai_dev.available = False
    ai_dev.fail_write = serial.SerialTimeoutException("write timeout")

    world.dev("COM5").feed(b"ok\n")
    assert wait_for(lambda: get(b.status(), "ai", "open") is False)
    assert get(b.status(), "ai", "error")
    assert get(b.status(), "ai", "lines_out") == 0

    # Even while ai reopens and continues timing out on write, sys <-> board flows both ways
    ai_dev.available = True
    assert wait_for(lambda: get(b.status(), "ai", "open"), timeout=2)
    world.dev("COM5").feed(
        b"ok\n" + b'{"k":"diag","n":1}\n' + b"pong\n" + b'{"k":"diag","n":2}\n'
    )
    world.dev("COM21").feed(sys_line(1) + sys_line(2))

    assert wait_for(
        lambda: world.dev("COM21").written() == b'{"k":"diag","n":1}\n{"k":"diag","n":2}\n'
    )
    assert wait_for(lambda: world.dev("COM5").writes == [sys_line(1), sys_line(2)])
    assert get(b.status(), "board_connected") is True
    assert get(b.status(), "ai", "lines_out") == 0


# -------------------------------------------------------------- §6 CLI overrides
def test_cli_overrides_apply_for_run_without_persisting_to_disk(monkeypatch):
    saved = {"board": "COM5", "sys": "COM21", "ai": "COM23", "autostart": False}
    config.save(dict(saved), None)

    seen_configs = []

    class FakeBridge:
        def __init__(self, cfg, *args, **kwargs):
            self.cfg = copy.deepcopy(cfg)
            self.running = False
            seen_configs.append(self.cfg)

        def start(self):
            self.running = True

        def stop(self):
            self.running = False

        def status(self):
            return {
                "running": self.running,
                "board_connected": True,
                "board_error": None,
                "board_dropped": 0,
                "sys": {
                    "port": get(self.cfg, "sys"),
                    "open": bool(get(self.cfg, "sys")),
                    "error": None,
                    "lines_in": 0,
                    "lines_out": 0,
                    "dropped": 0,
                    "last_rx": None,
                },
                "ai": {
                    "port": get(self.cfg, "ai"),
                    "open": bool(get(self.cfg, "ai")),
                    "error": None,
                    "lines_in": 0,
                    "lines_out": 0,
                    "dropped": 0,
                    "last_rx": None,
                },
            }

    def _interrupt_sleep(_secs):
        raise KeyboardInterrupt()

    orig_event_wait = threading.Event.wait

    def _interrupt_event_wait(self, timeout=None):
        if timeout is not None and timeout > 0:
            raise KeyboardInterrupt()
        return orig_event_wait(self, timeout)

    import signal
    import tools.bridge as pkg

    monkeypatch.setattr(core, "Bridge", FakeBridge)
    if hasattr(pkg, "Bridge"):
        monkeypatch.setattr(pkg, "Bridge", FakeBridge)
    monkeypatch.setattr(time, "sleep", _interrupt_sleep)
    monkeypatch.setattr(threading.Event, "wait", _interrupt_event_wait)

    orig_sigint = signal.getsignal(signal.SIGINT)
    try:
        sys.modules.pop("tools.bridge.__main__", None)
        monkeypatch.setattr(
            sys, "argv",
            ["tools.bridge", "--no-tray", "--board", "COM9", "--sys", "COM31", "--ai", ""],
        )
        try:
            runpy.run_module("tools.bridge", run_name="__main__", alter_sys=True)
        except (KeyboardInterrupt, SystemExit):
            pass

        assert len(seen_configs) == 1
        assert get(seen_configs[0], "board") == "COM9"
        assert get(seen_configs[0], "sys") == "COM31"
        assert get(seen_configs[0], "ai") == ""
        assert get(seen_configs[0], "autostart") is False

        on_disk = config.load(None)
        assert (get(on_disk, "board"), get(on_disk, "sys"), get(on_disk, "ai"), get(on_disk, "autostart")) == (
            "COM5", "COM21", "COM23", False
        )

        seen_configs.clear()
        sys.modules.pop("tools.bridge.__main__", None)
        monkeypatch.setattr(sys, "argv", ["tools.bridge", "--no-tray", "--board", "COM12"])
        try:
            runpy.run_module("tools.bridge", run_name="__main__", alter_sys=True)
        except (KeyboardInterrupt, SystemExit):
            pass

        assert len(seen_configs) == 1
        assert (
            get(seen_configs[0], "board"),
            get(seen_configs[0], "sys"),
            get(seen_configs[0], "ai"),
        ) == ("COM12", "COM21", "COM23")
        assert get(config.load(None), "board") == "COM5"
    finally:
        signal.signal(signal.SIGINT, orig_sigint)
