"""PHASE3 §4.2, §11.6: Bridge.pause_board / resume_board on fake ports.

ASSUMED: pause_board(port=None) / resume_board() ; port (if given) compared case-insensitively with the
configured board; a non-board port => no pause. pause_board() with no arg pauses the board.
"""
import time

import pytest

from conftest import get, wait_for


def up(b):
    return wait_for(lambda: get(b.status(), "board_connected")
                    and get(b.status(), "sys", "open") and get(b.status(), "ai", "open"))


def test_pause_returns_with_port_closed_and_stays_closed(world, running):
    b = running()
    assert up(b)
    dev = world.dev("COM5")
    b.pause_board()
    assert dev.is_open_now is False              # closed by the time pause returns
    n = dev.open_count
    time.sleep(0.25)                             # >> reconnect interval (0.02)
    assert dev.open_count == n and dev.is_open_now is False
    assert get(b.status(), "board_connected") is False
    assert get(b.status(), "running") is True


def test_host_lines_dropped_while_paused_count_in_side_dropped(world, running):
    b = running()
    assert up(b)
    st0 = b.status()
    bd0 = get(st0, "board_dropped")
    d0 = get(st0, "sys", "dropped")
    li0 = get(st0, "sys", "lines_in")
    b.pause_board()
    world.dev("COM21").feed(b'{"k":"live"}\n{"k":"live2"}\n')
    assert wait_for(lambda: get(b.status(), "sys", "dropped") == d0 + 2)
    st = b.status()
    assert get(st, "board_dropped") == bd0
    assert get(st, "sys", "lines_in") == li0
    assert world.dev("COM5").written() == b""
    # AI side counts in its own dropped
    a0 = get(st, "ai", "dropped")
    world.dev("COM23").feed(b'{"v":1,"p":[]}\n')
    assert wait_for(lambda: get(b.status(), "ai", "dropped") == a0 + 1)
    assert get(b.status(), "board_dropped") == bd0


def test_host_ports_stay_open_while_paused(world, running):
    b = running()
    assert up(b)
    b.pause_board()
    time.sleep(0.1)
    st = b.status()
    assert get(st, "sys", "open") and get(st, "ai", "open")


def test_resume_reconnects_and_forwards_again(world, running):
    b = running()
    assert up(b)
    dev = world.dev("COM5")
    b.pause_board()
    n = dev.open_count
    b.resume_board()
    assert wait_for(lambda: get(b.status(), "board_connected"))
    assert dev.open_count == n + 1
    world.dev("COM21").feed(b'{"k":"live"}\n')
    assert wait_for(lambda: dev.written() == b'{"k":"live"}\n')


def test_pause_name_case_insensitive(world, running):
    b = running()
    assert up(b)
    b.pause_board("com5")
    assert world.dev("COM5").is_open_now is False
    b.resume_board()
    assert wait_for(lambda: get(b.status(), "board_connected"))


def test_pause_for_other_port_does_not_pause(world, running):
    b = running()
    assert up(b)
    n = world.dev("COM5").close_count
    b.pause_board("COM9")
    time.sleep(0.1)
    assert get(b.status(), "board_connected") is True
    assert world.dev("COM5").close_count == n


def test_pause_resume_noop_when_stopped(world, running):
    b = running(start=False)
    b.pause_board()
    b.resume_board()
    assert get(b.status(), "running") is False
    assert world.created == [] or all(not p.is_open for p in world.created)
    b2 = running()
    assert up(b2)
    b2.stop()
    b2.pause_board()
    b2.resume_board()
    assert get(b2.status(), "running") is False
    time.sleep(0.1)
    assert world.dev("COM5").is_open_now is False


def test_resume_without_pause_is_harmless(world, running):
    b = running()
    assert up(b)
    b.resume_board()
    assert get(b.status(), "board_connected") is True


def test_double_pause_then_one_resume_reconnects(world, running):
    b = running()
    assert up(b)
    b.pause_board()
    b.pause_board()
    b.resume_board()
    assert wait_for(lambda: get(b.status(), "board_connected"))


# ------------------------------------------------ Inspector B additions
def test_pause_when_board_currently_disconnected(world, running):
    world.dev("COM5").available = False
    b = running()
    assert wait_for(lambda: get(b.status(), "running"))
    time.sleep(0.1)
    assert get(b.status(), "board_connected") is False
    b.pause_board()                                  # must not raise / hang
    world.dev("COM5").available = True
    time.sleep(0.2)
    assert get(b.status(), "board_connected") is False   # stays paused
    b.resume_board()
    assert wait_for(lambda: get(b.status(), "board_connected"))


def test_pause_timeout_raises_and_bridge_not_stuck_paused(world, tmp_path):
    from tools.bridge import core
    from conftest import make_cfg, FakePort
    stuck = {"on": True}

    class StickyPort(FakePort):
        def close(self):
            if stuck["on"] and self.port == "COM5":
                return                               # close never completes
            super().close()

    b = core.Bridge(make_cfg(tmp_path, board="COM5", sys="COM21", ai="COM23", host_mode="serial"),
                    port_factory=lambda: StickyPort(world.devices, world.created),
                    reconnect_interval=0.02)
    b.start()
    try:
        assert up(b)
        t0 = time.monotonic()
        with pytest.raises(RuntimeError):
            b.pause_board()
        assert 2.0 <= time.monotonic() - t0 < 8.0
        stuck["on"] = False
        assert wait_for(lambda: get(b.status(), "board_connected"), timeout=5)
        world.dev("COM21").feed(b'{"k":"live"}\n')
        assert wait_for(lambda: world.dev("COM5").written() == b'{"k":"live"}\n')
    finally:
        stuck["on"] = False
        b.stop()
