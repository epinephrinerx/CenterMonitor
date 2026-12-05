"""PHASE2B §5, §11: overall_color(status, now) — pure function on plain status dicts."""
import time

import pytest

from tools.bridge import core, routing
import tools.bridge as pkg


def _find():
    for m in (core, routing, pkg):
        f = getattr(m, "overall_color", None)
        if f is not None:
            return f
    pytest.fail("overall_color not found in tools.bridge.core / routing / package")


NOW = 1000.0


def side(port="COM21", open_=True, last_rx=NOW - 1, error=None):
    return dict(port=port, open=open_, error=error, lines_in=0, lines_out=0, dropped=0, last_rx=last_rx)


def st(running=True, board=True, sys_=None, ai=None):
    return dict(running=running, board_connected=board, board_error=None,
                board_dropped=0,
                sys=sys_ if sys_ is not None else side("COM21"),
                ai=ai if ai is not None else side("COM23"))


def off():
    return side(port="", open_=False, last_rx=None)


def color(s, now=NOW):
    return _find()(s, now)


# ---- red
def test_red_when_bridge_stopped():
    assert color(st(running=False)) == "red"


def test_red_when_board_not_connected():
    assert color(st(board=False)) == "red"


def test_red_when_stopped_and_board_down():
    assert color(st(running=False, board=False)) == "red"


def test_red_beats_active_sides():
    assert color(st(running=False, board=True)) == "red"
    assert color(st(board=False, sys_=side(), ai=side())) == "red"


# ---- green
def test_green_both_active():
    assert color(st()) == "green"


def test_green_only_sys_configured_and_active():
    assert color(st(ai=off())) == "green"


def test_green_only_ai_configured_and_active():
    assert color(st(sys_=off())) == "green"


# ---- yellow
def test_yellow_no_side_configured():
    assert color(st(sys_=off(), ai=off())) == "yellow"


def test_yellow_one_configured_side_idle_never_received():
    assert color(st(ai=side("COM23", last_rx=None))) == "yellow"


def test_yellow_configured_side_not_open():
    assert color(st(ai=side("COM23", open_=False, last_rx=NOW - 1))) == "yellow"


def test_yellow_one_side_active_other_idle():
    assert color(st(sys_=side(last_rx=NOW - 5), ai=side("COM23", last_rx=NOW - 500))) == "yellow"


def test_yellow_all_idle():
    assert color(st(sys_=side(last_rx=None), ai=side("COM23", last_rx=None))) == "yellow"


def test_yellow_single_configured_side_idle_other_off():
    assert color(st(sys_=side(last_rx=NOW - 500), ai=off())) == "yellow"


# ---- active window edge: now - last_rx <= 120
def test_active_edge_120_seconds_inclusive():
    assert color(st(sys_=side(last_rx=NOW - 120), ai=off())) == "green"
    assert color(st(sys_=side(last_rx=NOW - 119.9), ai=off())) == "green"
    assert color(st(sys_=side(last_rx=NOW - 120.1), ai=off())) == "yellow"
    assert color(st(sys_=side(last_rx=NOW - 121), ai=off())) == "yellow"


def test_now_parameter_is_used_not_wall_clock():
    s = st(sys_=side(last_rx=50.0), ai=off())
    assert color(s, now=100.0) == "green"
    assert color(s, now=170.0) == "green"
    assert color(s, now=171.0) == "yellow"


def test_returns_only_known_colors():
    for s in (st(), st(running=False), st(sys_=off(), ai=off())):
        assert color(s) in ("red", "yellow", "green")


def test_overall_color_defined_in_core_accepts_plain_dict():
    assert hasattr(core, "overall_color")
    plain = st()
    assert type(plain) is dict and type(plain["sys"]) is dict and type(plain["ai"]) is dict
    assert core.overall_color(plain, NOW) == "green"


def test_overall_color_with_real_bridge_status(world, running):
    from conftest import wait_for

    b = running(ai="", start=False)
    st0 = b.status()
    assert type(st0) is dict and type(st0["sys"]) is dict
    assert core.overall_color(st0, time.monotonic()) == "red"

    b.start()
    assert wait_for(lambda: b.status()["board_connected"] and b.status()["sys"]["open"])
    st_idle = b.status()
    assert core.overall_color(st_idle, time.monotonic()) == "yellow"

    world.dev("COM21").feed(b'{"k":"live"}\n')
    assert wait_for(lambda: b.status()["sys"]["lines_in"] == 1)
    st_active = b.status()
    assert core.overall_color(st_active, time.monotonic()) == "green"
    assert core.overall_color(st_active, st_active["sys"]["last_rx"] + 120.0) == "green"
    assert core.overall_color(st_active, st_active["sys"]["last_rx"] + 120.1) == "yellow"

    b.stop()
    assert core.overall_color(b.status(), time.monotonic()) == "red"
