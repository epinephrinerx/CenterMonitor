"""PHASE13 (R-CM-023): Quit really ends the bridge.

Written from docs/specs/PHASE13.md (§3, §5, §11 decisions 1-6, 8, 13-17) only; the Phase 13
implementation was not read. No real COM port, named mutex, tray icon, Tk dialog or os._exit.
"""
import ctypes
import importlib
import inspect
import os
import threading
import time
import tkinter.messagebox
from types import SimpleNamespace

import pytest

from conftest import FakePort, make_cfg, wait_for
from test_phase9_main import FakeKernel32, app, main_mod  # noqa: F401  (fixtures)

from tools.bridge import flash_ui, tray as traymod
from tools.bridge import ui_thread, updater as updater_mod

FLASH_MESSAGE = "Firmware flashing is in progress. Quit after it finishes."
CANCEL_MESSAGE = "Bridge is quitting. Flash cancelled."
REAL_FLASH_WINDOW = flash_ui.FlashWindow                # captured before `app` swaps in its fake
# captured before any fixture swaps the classes for fakes
CHECKER_STOP_DEFAULT = inspect.signature(updater_mod.UpdateChecker.stop).parameters["timeout"].default
UI_STOP_DEFAULT = inspect.signature(ui_thread.UiThread.stop).parameters["timeout"].default


def shutdown_mod():
    return importlib.import_module("tools.bridge.shutdown")


# ====================================================== arm_quit_watchdog §11.4, §11.13
class FakeTimer:
    """threading.Timer stand-in: nothing runs until fire()."""

    made = []

    def __init__(self, interval, function, args=None, kwargs=None):
        self.interval, self.function = interval, function
        self.args, self.kwargs = args or (), kwargs or {}
        self.daemon = False
        self.daemon_at_start = None
        self.started = self.cancelled = 0
        FakeTimer.made.append(self)

    def start(self):
        self.started += 1
        self.daemon_at_start = self.daemon

    def cancel(self):
        self.cancelled += 1

    def fire(self):
        if not self.cancelled:
            self.function(*self.args, **self.kwargs)


def arm(calls, **kw):
    FakeTimer.made = []
    cancel = shutdown_mod().arm_quit_watchdog(lambda: calls.append(1), timer_factory=FakeTimer, **kw)
    assert len(FakeTimer.made) == 1
    return cancel, FakeTimer.made[0]


def test_deadline_constant():
    assert shutdown_mod().QUIT_DEADLINE_S == 4.0


def test_watchdog_starts_a_daemon_timer_with_the_deadline():
    calls = []
    cancel, timer = arm(calls)
    assert callable(cancel)
    assert timer.interval == 4.0 and timer.started == 1 and timer.daemon_at_start is True
    assert calls == []                                  # not before the deadline
    timer.fire()
    assert calls == [1]


def test_watchdog_custom_deadline():
    assert arm([], deadline=1.25)[1].interval == 1.25


def test_watchdog_cancel_before_deadline_and_cancel_twice():
    calls = []
    cancel, timer = arm(calls)
    cancel()
    cancel()
    assert timer.cancelled >= 1
    timer.fire()
    assert calls == []


def test_watchdog_cancel_after_firing_is_harmless():
    calls = []
    cancel, timer = arm(calls)
    timer.fire()
    cancel()
    cancel()
    assert calls == [1]


def test_watchdog_with_the_real_timer():
    mod = shutdown_mod()
    fired, cancelled = [], []
    mod.arm_quit_watchdog(lambda: fired.append(1), deadline=0.05)
    mod.arm_quit_watchdog(lambda: cancelled.append(1), deadline=0.2)()
    assert wait_for(lambda: fired)
    time.sleep(0.4)
    assert fired == [1] and cancelled == []


# ====================================================== tray.quit_app §11.3, §11.5, §11.6
def tray_status():
    side = {"mode": "tcp", "port": 7781, "client": False, "connected": True, "lines_in": 0,
            "last_rx": None, "error": None}
    return {"running": True, "board_connected": False, "board_auto": False,
            "sys": side, "ai": dict(side)}


class Icon:
    """Records every write the tray makes; run() does not call setup unless asked to."""

    def __init__(self, *a, **k):
        self.__dict__.update(log=[], fail=set(), menu=None, run_setup=False)
        Icon.made.append(self)

    def __setattr__(self, name, value):
        if name in ("visible", "icon", "title"):
            self.log.append((name, value))
            if name in self.fail:
                raise OSError(name)
        self.__dict__[name] = value

    def stop(self):
        self.log.append(("stop",))
        if "stop" in self.fail:
            raise OSError("stop")

    def update_menu(self):
        self.log.append(("update_menu",))

    def notify(self, *a, **k):
        self.log.append(("notify",))

    def run(self, setup=None):
        if Icon.auto_setup:
            setup(self)


@pytest.fixture
def quitter(monkeypatch):
    """run_tray with a fake icon; returns quit() (the menu item) and the shared log."""
    Icon.made, Icon.auto_setup = [], False
    monkeypatch.setattr(traymod.pystray, "Icon", Icon)

    def make(quit_callback=None, **kw):
        bridge = SimpleNamespace(config={"board": "COM5"}, status=tray_status)
        holder = {}

        def callback():
            holder["icon"].log.append(("quit_callback",))
            if quit_callback:
                quit_callback()

        traymod.run_tray(bridge, lambda: None, callback, None, **kw)
        icon = holder["icon"] = Icon.made[-1]
        entry = next(i for i in icon.menu if i.text == "Quit")
        return SimpleNamespace(icon=icon, quit=lambda: entry(icon), log=icon.log)

    return make


ORDER = [("visible", False), ("stop",), ("quit_callback",)]


def test_quit_hides_and_stops_the_icon_before_the_callback(quitter):
    q = quitter(can_quit=lambda: q_log.append(("can_quit",)) or True)
    q_log = q.log
    q.quit()
    assert q.log == [("can_quit",)] + ORDER


def test_quit_without_can_quit(quitter):
    q = quitter()
    q.quit()
    assert q.log == ORDER


def test_repeated_quit_is_a_noop(quitter):
    q = quitter()
    q.quit()
    q.quit()
    assert q.log == ORDER


def test_quit_again_from_inside_the_callback_is_a_noop(quitter):
    q = quitter(quit_callback=lambda: q.quit())
    q.quit()
    assert q.log == ORDER


def test_refused_quit_leaves_the_icon_and_can_be_retried(quitter):
    allowed, refused = [False], []
    q = quitter(can_quit=lambda: allowed[0], on_quit_refused=lambda: refused.append(1))
    q.quit()
    q.quit()
    assert q.log == [] and refused == [1, 1]
    allowed[0] = True
    q.quit()                                            # `stopping` was never set
    assert q.log == ORDER and refused == [1, 1]


def test_refused_quit_without_a_handler(quitter):
    q = quitter(can_quit=lambda: False)
    q.quit()
    assert q.log == []


@pytest.mark.parametrize("fail", [{"visible"}, {"stop"}, {"visible", "stop"}])
def test_icon_errors_are_swallowed_and_the_callback_still_runs(quitter, fail):
    q = quitter()
    q.icon.fail.update(fail)
    q.quit()
    assert q.log == ORDER                               # stop is still tried after visible fails


def test_callback_exception_propagates_after_the_icon_stopped(quitter):
    def boom():
        raise RuntimeError("stop failed")

    q = quitter(quit_callback=boom)
    with pytest.raises(RuntimeError, match="stop failed"):
        q.quit()
    assert q.log == ORDER
    q.quit()
    assert q.log == ORDER


def test_setup_loop_stops_writing_to_the_icon_once_quit_started(monkeypatch):
    """§11.3: quit arrives while the loop is reading status; nothing is drawn afterwards."""
    Icon.made, Icon.auto_setup = [], True
    monkeypatch.setattr(traymod.pystray, "Icon", Icon)
    calls = [0]

    def status():
        calls[0] += 1
        if calls[0] == 2:                               # 1st call is run_tray's initial colour
            icon = Icon.made[-1]
            next(i for i in icon.menu if i.text == "Quit")(icon)
        return tray_status()

    bridge = SimpleNamespace(config={"board": "COM5"}, status=status)
    thread = threading.Thread(target=lambda: traymod.run_tray(bridge, lambda: None, lambda: None),
                              daemon=True)
    thread.start()
    thread.join(3)
    assert not thread.is_alive()
    log = Icon.made[-1].log
    assert log[log.index(("stop",)) + 1:] == []


def test_quit_event_is_subject_to_can_quit(monkeypatch):
    """§11.5, §11.17: a refused quit_event leaves the tray fully working, and warns once."""
    Icon.made, Icon.auto_setup = [], True
    monkeypatch.setattr(traymod.pystray, "Icon", Icon)
    allowed, refused, quits = [False], [], []
    event = threading.Event()
    event.set()
    state = tray_status()
    bridge = SimpleNamespace(config={"board": "COM5"}, status=lambda: state)
    thread = threading.Thread(
        target=lambda: traymod.run_tray(bridge, lambda: None, lambda: quits.append(1),
                                        quit_event=event, can_quit=lambda: allowed[0],
                                        on_quit_refused=lambda: refused.append(1)),
        daemon=True)
    thread.start()
    try:
        assert wait_for(lambda: refused)
        icon = Icon.made[-1]
        time.sleep(1.5)                                 # several loop passes
        assert thread.is_alive(), "the setup loop ended after a refused quit_event"
        assert refused == [1], f"warned {len(refused)} times"
        assert quits == [] and ("stop",) not in icon.log and ("visible", False) not in icon.log
        state["sys"] = dict(state["sys"], client=True)  # the loop still refreshes the icon
        assert wait_for(lambda: "System: TCP 7781 connected" in getattr(icon, "title", ""))
        allowed[0] = True
        next(i for i in icon.menu if i.text == "Quit")(icon)
        thread.join(3)
        assert not thread.is_alive() and quits == [1] and refused == [1]
        assert ("stop",) in icon.log
    finally:
        allowed[0] = True
        if thread.is_alive():
            next(i for i in Icon.made[-1].menu if i.text == "Quit")(Icon.made[-1])
            thread.join(3)


# ====================================================== Bridge.stop §11.1, §11.2, §11.13
class Block:
    """Ports whose close() hangs (10 s) once armed."""

    def __init__(self, world):
        self.world, self.names = world, set()
        self.gate, self.entered = threading.Event(), threading.Event()

    def factory(self):
        block = self

        class Port(FakePort):
            def close(self):
                if self._open and self.port in block.names:
                    block.entered.set()
                    block.gate.wait(10)
                super().close()

        return Port(self.world.devices, self.world.created)


@pytest.fixture
def blocked(world, tmp_path):
    from tools.bridge import core
    block = Block(world)
    bridge = core.Bridge(make_cfg(tmp_path, board="COM5", sys="COM21", ai="COM23",
                                  host_mode="serial"),
                         port_factory=block.factory, reconnect_interval=0.02)
    bridge.start()
    assert wait_for(lambda: all(world.dev(n).is_open_now for n in ("COM5", "COM21", "COM23")))
    yield SimpleNamespace(bridge=bridge, block=block, world=world)
    block.gate.set()
    bridge.stop()


def timed(fn, limit=12.0):
    """Run fn on a daemon thread; returns (seconds, thread still alive)."""
    errors = []

    def run():
        try:
            fn()
        except BaseException as exc:
            errors.append(exc)

    started = time.monotonic()
    thread = threading.Thread(target=run, daemon=True)
    thread.start()
    thread.join(limit)
    assert errors == []
    return time.monotonic() - started, thread.is_alive()


def status_time(bridge):
    elapsed, alive = timed(bridge.status, limit=1.0)
    assert not alive, "status() is blocked"
    return elapsed


@pytest.mark.parametrize("names", [{"COM5"}, {"COM21"}, {"COM5", "COM21", "COM23"}])
def test_stop_is_bounded_when_close_hangs(blocked, names):
    bridge = blocked.bridge
    blocked.block.names = names
    took, worst = [], []
    stopper = threading.Thread(target=lambda: took.append(timed(bridge.stop)), daemon=True)
    stopper.start()
    while stopper.is_alive():
        worst.append(status_time(bridge))
        time.sleep(0.03)
    stopper.join()
    seconds, alive = took[0]
    assert not alive and seconds <= 1.2, seconds
    assert blocked.block.entered.is_set()               # the hanging close was really reached
    assert max(worst + [status_time(bridge)]) <= 0.2
    assert not bridge.status()["running"]


def test_second_stop_returns_at_once(blocked):
    blocked.block.names = {"COM5", "COM21", "COM23"}
    assert timed(blocked.bridge.stop)[0] <= 1.2
    assert timed(blocked.bridge.stop)[0] <= 0.2


def test_two_concurrent_stops_are_safe_and_bounded(blocked):
    blocked.block.names = {"COM5", "COM21", "COM23"}
    took = []
    threads = [threading.Thread(target=lambda: took.append(timed(blocked.bridge.stop)), daemon=True)
               for _ in range(2)]
    for t in threads:
        t.start()
    for t in threads:
        t.join(13)
    assert len(took) == 2 and all(not alive and s <= 1.2 for s, alive in took), took


@pytest.mark.parametrize("name", ["COM5", "COM21", "COM23"])
def test_status_is_not_blocked_while_a_failed_port_closes(blocked, name):
    """§11.1: _failed_board / side failure must not close() under the bridge lock."""
    blocked.block.names = {name}
    blocked.world.dev(name).inject_read_error = OSError("unplugged")
    assert blocked.block.entered.wait(3)
    assert status_time(blocked.bridge) <= 0.2
    assert timed(blocked.bridge.stop)[0] <= 1.2


def test_status_is_not_blocked_while_pause_closes_the_board(blocked):
    blocked.block.names = {"COM5"}
    pauser = threading.Thread(target=blocked.bridge.pause_board, daemon=True)
    pauser.start()
    try:
        assert blocked.block.entered.wait(3)
        assert status_time(blocked.bridge) <= 0.2
    finally:
        blocked.block.gate.set()
        pauser.join(12)


# ====================================================== main() wiring §11.2, §11.4, §11.5
@pytest.fixture
def wiring(app, main_mod, monkeypatch):  # noqa: F811
    """Phase 9 `app` plus a fake watchdog, fake os._exit and a controllable flash marker."""
    mod = shutdown_mod()
    w = SimpleNamespace(app=app, log=app.log, armed=[], flashing=False)

    def fake_arm(on_timeout, deadline=mod.QUIT_DEADLINE_S, timer_factory=None):
        w.armed.append((on_timeout, deadline))
        app.log.append(("arm",))
        return lambda: app.log.append(("cancel",))

    for module, name, fake in ((mod, "arm_quit_watchdog", fake_arm),
                               (updater_mod, "flash_mutex_active", lambda: w.flashing)):
        monkeypatch.setattr(module, name, fake)
        if hasattr(main_mod, name):
            monkeypatch.setattr(main_mod, name, fake)
    monkeypatch.setattr(os, "_exit", lambda code: app.log.append(("_exit", code)))

    def run(body):
        errors = []

        def during():
            try:
                body()
            except BaseException as exc:
                errors.append(exc)

        app.during = during
        app.run("--autostart")
        if errors:
            raise errors[0]

    w.run = run
    return w


def names(log, *wanted):
    return [e[0] for e in log if e[0] in wanted]


def test_timely_quit_arms_then_cancels_and_never_forces_exit(wiring, main_mod, monkeypatch):
    forced = []
    monkeypatch.setattr(main_mod, "_force_exit", lambda: forced.append(1))
    wiring.run(lambda: wiring.app.quit_args.quit_callback())
    assert len(wiring.armed) == 1 and wiring.armed[0][1] == 4.0
    tail = [e[0] for e in wiring.log[[e[0] for e in wiring.log].index("run_tray") + 1:]]
    tail = [n for n in tail if n not in ("set", "close")]
    assert tail == ["arm", "bridge.stop", "ui.stop", "bridge.stop", "release", "cancel"]
    assert forced == [] and names(wiring.log, "_exit") == []


def test_timeout_releases_the_mutex_then_exits(wiring, main_mod, monkeypatch):
    def stuck_stop(self):
        wiring.log.append(("bridge.stop",))
        if len(wiring.armed) == 1 and not names(wiring.log, "_exit"):
            wiring.armed[0][0]()                        # the deadline passes while stop is stuck

    monkeypatch.setattr(main_mod.Bridge, "stop", stuck_stop)
    wiring.run(lambda: wiring.app.quit_args.quit_callback())
    seen = names(wiring.log, "arm", "bridge.stop", "release", "_exit")
    assert seen[:4] == ["arm", "bridge.stop", "release", "_exit"], seen
    assert ("_exit", 0) in wiring.log


def test_force_exit_releases_then_exits(main_mod, monkeypatch):
    log = []
    monkeypatch.setattr(main_mod, "_release_mutex", lambda: log.append("release"))
    monkeypatch.setattr(os, "_exit", lambda code: log.append(("_exit", code)))
    main_mod._force_exit()
    assert log == ["release", ("_exit", 0)]


def test_can_quit_follows_the_flash_marker(wiring):
    def body():
        args = wiring.app.quit_args
        assert callable(args.can_quit) and callable(args.on_quit_refused)
        assert args.can_quit() is True
        wiring.flashing = True
        assert args.can_quit() is False
        wiring.flashing = False
        assert args.can_quit() is True

    wiring.run(body)
    assert wiring.armed == []                           # asking does not start the deadline


def test_refused_quit_warns_the_user(wiring, monkeypatch):
    shown = []
    monkeypatch.setattr(tkinter.messagebox, "showwarning",
                        lambda title, message, **k: shown.append(message))
    root = SimpleNamespace(after=lambda ms, fn=None, *a: fn and fn(*a))

    def body():
        wiring.app.uis[0].call = lambda fn: (fn(root), True)[1]
        wiring.flashing = True
        wiring.app.quit_args.on_quit_refused()

    wiring.run(body)
    assert shown == [FLASH_MESSAGE] and wiring.armed == []


def test_shutdown_waits_stay_within_budget(wiring):
    """§11.2: checker.stop <= 0.8 s, ui.stop <= 1.0 s (argument, or the class default)."""
    waits = {}

    def record(key, default):
        def stop(*a, **k):
            waits[key] = a[0] if a else k.get("timeout", default)
        return stop

    def body():
        wiring.app.settings_updater.stop = record("checker", CHECKER_STOP_DEFAULT)
        wiring.app.uis[0].stop = record("ui", UI_STOP_DEFAULT)

    wiring.run(body)
    assert waits["checker"] is not None and waits["checker"] <= 0.8, waits
    assert waits["ui"] is not None and waits["ui"] <= 1.0, waits


def test_show_watcher_stop_waits_at_most_half_a_second(main_mod, monkeypatch):
    kernel = FakeKernel32()
    monkeypatch.setattr(main_mod, "_kernel32", lambda: kernel)
    entered, release = threading.Event(), threading.Event()

    def stuck():
        entered.set()
        release.wait(5)

    thread, stop = main_mod._start_show_watcher(0x1234, stuck)
    kernel.event.set()
    assert entered.wait(3)
    try:
        started = time.monotonic()
        stop()
        assert time.monotonic() - started <= 0.75
    finally:
        release.set()
        thread.join(3)


# ====================================================== _release_mutex §11.8
@pytest.mark.parametrize("threads", [1, 8])
def test_release_mutex_closes_the_handle_once(main_mod, monkeypatch, threads):
    closed = []

    def close(handle):
        time.sleep(0.05)                                # widen the race window
        closed.append(handle)
        return 1

    kernel = SimpleNamespace(CloseHandle=close)
    monkeypatch.setattr(ctypes, "WinDLL", lambda *a, **k: kernel, raising=False)
    monkeypatch.setattr(main_mod, "_kernel32", lambda: kernel)
    monkeypatch.setattr(main_mod, "_MUTEX", 0x55)
    workers = [threading.Thread(target=main_mod._release_mutex) for _ in range(threads)]
    for t in workers:
        t.start()
    for t in workers:
        t.join(3)
    main_mod._release_mutex()
    assert closed == [0x55]


# ====================================================== worker already dead §11.17
def dead_worker_bridge(world, tmp_path, block):
    """A bridge whose worker ended without closing anything: the ports are still held."""
    from tools.bridge import core
    bridge = core.Bridge(make_cfg(tmp_path, board="COM5", sys="COM21", ai="COM23",
                                  host_mode="serial"),
                         port_factory=block.factory, reconnect_interval=0.02)
    real_run = bridge._run
    bridge._run = lambda stop_ev: bridge._loop(stop_ev)     # no closing `finally`
    bridge.start()
    assert wait_for(lambda: all(world.dev(n).is_open_now for n in ("COM5", "COM21", "COM23")))
    bridge._stop_ev.set()
    bridge._thread.join(3)
    assert not bridge._thread.is_alive()
    assert all(p.is_open for p in world.created)
    bridge._run = real_run
    return bridge


@pytest.mark.parametrize("names", [{"COM5"}, {"COM21"}, {"COM5", "COM21", "COM23"}])
def test_stop_with_dead_worker_and_hanging_close_is_bounded(world, tmp_path, names):
    block = Block(world)
    bridge = dead_worker_bridge(world, tmp_path, block)
    block.names = names
    try:
        took, worst = [], []
        stopper = threading.Thread(target=lambda: took.append(timed(bridge.stop)), daemon=True)
        stopper.start()
        while stopper.is_alive():
            worst.append(status_time(bridge))
            time.sleep(0.03)
        seconds, alive = took[0]
        assert not alive and seconds <= 0.8, seconds
        assert block.entered.is_set()
        assert max(worst + [status_time(bridge)]) <= 0.2
    finally:
        block.gate.set()


# ====================================================== stop → start §11.16
@pytest.mark.parametrize("worker", ["alive", "dead"])
@pytest.mark.parametrize("name", ["COM5", "COM21"])
def test_late_closer_never_closes_the_new_ports(world, tmp_path, worker, name):
    from tools.bridge import core
    block = Block(world)
    if worker == "dead":
        bridge = dead_worker_bridge(world, tmp_path, block)
    else:
        bridge = core.Bridge(make_cfg(tmp_path, board="COM5", sys="COM21", ai="COM23",
                                      host_mode="serial"),
                             port_factory=block.factory, reconnect_interval=0.02)
        bridge.start()
        assert wait_for(lambda: all(world.dev(n).is_open_now for n in ("COM5", "COM21", "COM23")))
    old = list(world.created)
    block.names = {name}
    try:
        assert timed(bridge.stop)[0] <= 1.2
        block.names = set()
        started = bridge.start()
        if worker == "dead":
            assert started is True                      # nothing old is still running
        if started:
            assert wait_for(lambda: len(world.created) >= len(old) + 3
                            and all(p.is_open for p in world.created[len(old):]))
        block.gate.set()                                # the old close() returns only now
        if not started:                                 # old worker was still closing
            assert wait_for(bridge.start)
            assert wait_for(lambda: len(world.created) >= len(old) + 3)
        assert wait_for(lambda: not any(p.is_open for p in old))
        time.sleep(0.3)
        new = world.created[len(old):]
        assert len(new) == 3, "a new port was closed and reopened"
        assert all(p.is_open for p in new)
        assert bridge.status()["running"] and bridge.status()["board_connected"]
    finally:
        block.gate.set()
        bridge.stop()


def test_old_closer_does_not_report_the_new_board_as_paused(world, tmp_path):
    """§11.16: a late closer must not signal the new run's pause wait."""
    block = Block(world)
    bridge = dead_worker_bridge(world, tmp_path, block)
    old_gate, new_gate = block.gate, threading.Event()
    block.names = {"COM5"}
    result = []
    pauser = threading.Thread(target=lambda: result.append(bridge.pause_board()), daemon=True)
    try:
        assert timed(bridge.stop)[0] <= 1.2
        old = list(world.created)
        block.gate, block.names = new_gate, set()
        block.entered.clear()
        assert bridge.start() is True
        assert wait_for(lambda: len(world.created) >= len(old) + 3
                        and bridge.status()["board_connected"])
        new_board = next(p for p in world.created[len(old):] if p.port == "COM5")
        block.names = {"COM5"}
        pauser.start()
        assert block.entered.wait(3)                    # the new run is closing its board
        old_gate.set()                                  # ...and the old closer finishes now
        time.sleep(0.4)
        assert result == [] and new_board.is_open, "pause reported before the board was closed"
        new_gate.set()
        pauser.join(3)
        assert result == [True] and not new_board.is_open
    finally:
        old_gate.set()
        new_gate.set()
        bridge.stop()


# ====================================================== quit vs. flash §11.15
@pytest.fixture
def flasher(monkeypatch, tmp_path):
    """The real FlashWindow with esptool, the manifest and the named mutex faked."""
    from serial.tools import list_ports
    f = SimpleNamespace(flashing=False, runs=[], released=0, boxes=[], windows=[],
                        finish=threading.Event())
    f.finish.set()

    def marker():
        f.flashing = True

        def close(handle):
            f.flashing = False
            f.released += 1

        return SimpleNamespace(CloseHandle=close), 0x77

    def run_flash(args, on_line):
        f.runs.append(args)
        f.finish.wait(5)
        return True

    monkeypatch.setattr(flash_ui, "_flash_marker", marker)
    monkeypatch.setattr(flash_ui.flash, "load_manifest", lambda path: {})
    monkeypatch.setattr(flash_ui.flash, "esptool_args", lambda m, d, p: p)
    monkeypatch.setattr(flash_ui.flash, "run_flash", run_flash)
    monkeypatch.setattr(list_ports, "comports", lambda *a, **k: [])
    for kind in ("showinfo", "showwarning", "showerror"):
        monkeypatch.setattr(tkinter.messagebox, kind,
                            lambda title, message="", **k: f.boxes.append(str(message)))

    def start(ui):
        window = REAL_FLASH_WINDOW(None, {"board": "COM5"}, tmp_path, ui=ui)
        assert window.show("COM9", None) is True        # starts by itself after 150 ms
        f.windows.append(window)
        return window

    f.start = start
    yield f
    f.finish.set()


def window_text(ui, window):
    from test_phase9_ui import on_ui

    def read(root):
        found, todo = [], [window._win] if window._win is not None else []
        while todo:
            widget = todo.pop()
            todo.extend(widget.winfo_children())
            if widget.winfo_class() == "Text":
                found.append(widget.get("1.0", "end"))
            elif widget.winfo_class() in ("Label", "TLabel"):
                name = str(widget.cget("textvariable"))
                found.append(str(widget.getvar(name) if name else widget.cget("text")))
        return "\n".join(found)

    return on_ui(ui, read)


def expect_cancelled(ui, flasher, window):
    assert wait_for(lambda: CANCEL_MESSAGE in window_text(ui, window) + "\n".join(flasher.boxes),
                    timeout=4, step=0.05), (flasher.runs, window_text(ui, window))
    assert flasher.runs == [], "esptool was started while the bridge is quitting"
    assert wait_for(lambda: flasher.released == 1 and not flasher.flashing)


def test_quit_first_cancels_the_flash(ui, wiring, flasher):
    def body():
        wiring.flashing = False
        assert wiring.app.quit_args.can_quit() is True
        expect_cancelled(ui, flasher, flasher.start(ui))

    wiring.run(body)


def test_flash_starting_during_the_quit_check_sees_quitting(ui, wiring, flasher, main_mod,  # noqa: F811
                                                            monkeypatch):
    """§11.15 set-then-check: the marker is taken just after Quit looked for it."""
    def racing_check():
        expect_cancelled(ui, flasher, flasher.start(ui))
        return False                                    # what Quit saw a moment earlier

    monkeypatch.setattr(updater_mod, "flash_mutex_active", racing_check)
    if hasattr(main_mod, "flash_mutex_active"):
        monkeypatch.setattr(main_mod, "flash_mutex_active", racing_check)

    def body():
        assert wiring.app.quit_args.can_quit() is True

    wiring.run(body)


def test_flash_first_refuses_quit_and_clears_the_flag(ui, wiring, flasher, main_mod,  # noqa: F811
                                                      monkeypatch):
    for module in (updater_mod, main_mod):
        if hasattr(module, "flash_mutex_active"):
            monkeypatch.setattr(module, "flash_mutex_active", lambda: flasher.flashing)

    def body():
        args = wiring.app.quit_args
        flasher.finish.clear()
        first = flasher.start(ui)
        assert wait_for(lambda: len(flasher.runs) == 1, timeout=4)
        assert args.can_quit() is False
        flasher.finish.set()
        assert wait_for(lambda: first.result is True and not flasher.flashing)
        second = flasher.start(ui)                      # quitting was cleared by the refusal
        assert wait_for(lambda: len(flasher.runs) == 2 and second.result is True, timeout=4), \
            window_text(ui, second)
        assert args.can_quit() is True

    wiring.run(body)
    assert wiring.armed == []
