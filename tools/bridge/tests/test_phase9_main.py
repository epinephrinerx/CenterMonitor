"""PHASE9 (R-CM-013): __main__ show-settings flow, --flash, tray default item.

Written from docs/specs/PHASE9.md only. kernel32, the mutex, windows, tray and UiThread are fakes:
no real Win32 named object, registry or Tk is touched.
"""
import ctypes
import importlib
import os
import threading
import time
from types import SimpleNamespace

import pytest

from conftest import wait_for

EVENT_NAME = "CenterMonitorBridgeShowSettings"
EVENT = 0x1234


@pytest.fixture
def main_mod():
    return importlib.import_module("tools.bridge.__main__")


class FakeKernel32:
    """Plain functions as attributes so argtypes/restype can be assigned like on a WinDLL."""

    def __init__(self, log=None):
        self.log = log if log is not None else []
        self.event = threading.Event()
        self.create_result, self.open_results, self.set_result = EVENT, [EVENT], 1
        self.wait_result = None               # override for WaitForSingleObject
        self.wait_ms = []

        def CreateEventW(security, manual, initial, name):
            self.log.append(("create", security, manual, initial, name))
            return self.create_result

        def OpenEventW(access, inherit, name):
            self.log.append(("open", access, inherit, name))
            return self.open_results.pop(0) if len(self.open_results) > 1 else self.open_results[0]

        def SetEvent(handle):
            self.log.append(("set", handle))
            self.event.set()
            return self.set_result

        def WaitForSingleObject(handle, ms):
            self.wait_ms.append(ms)
            if self.wait_result is not None:
                return self.wait_result
            if self.event.wait(0.01):
                self.event.clear()
                return 0
            return 0x102

        def CloseHandle(handle):
            self.log.append(("close", handle))
            return 1

        self.CreateEventW, self.OpenEventW, self.SetEvent = CreateEventW, OpenEventW, SetEvent
        self.WaitForSingleObject, self.CloseHandle = WaitForSingleObject, CloseHandle

    def names(self):
        return [entry[0] for entry in self.log]


def signal_threads():
    return [t for t in threading.enumerate() if t.name == "SettingsSignal" and t.is_alive()]


@pytest.fixture
def app(monkeypatch, main_mod):
    """Run main() with every external effect faked; `app.during` runs inside run_tray."""
    from tools.bridge import flash_ui, settings_ui, tray, ui_thread, updater as updater_mod
    log = []
    kernel = FakeKernel32(log)
    state = SimpleNamespace(log=log, kernel=kernel, first=True, during=lambda: None, shows=0,
                            uis=[], windows={}, tray_args=None, signal=[], tray_kw={},
                            settings_updater=None)

    class Checker:                            # PHASE7 §14.4: never the real one in these tests
        def __init__(self, *a, **k):
            pass

        def start(self):
            pass

        def stop(self, *a, **k):
            pass

        def check_now(self):
            raise AssertionError("not in Phase 9 tests")

        def download_and_install(self):
            raise AssertionError("not in Phase 9 tests")

        def state(self):
            return {"available": None, "downloading": False, "download_error": None,
                    "current": None, "progress": None, "last_check": None, "last_error": None}

    monkeypatch.setattr(updater_mod, "UpdateChecker", Checker)
    if hasattr(main_mod, "UpdateChecker"):
        monkeypatch.setattr(main_mod, "UpdateChecker", Checker)

    class Bridge:
        def __init__(self, cfg, *a, **k):
            self.config = cfg
            log.append(("bridge",))

        def start(self):
            log.append(("bridge.start",))

        def stop(self):
            log.append(("bridge.stop",))

        def reconfigure(self, cfg):
            pass

        def status(self):                     # used by --no-tray's console loop
            side = {"lines_in": 0}
            return {"running": True, "board_connected": False, "sys": side, "ai": side}

    class Ui:
        def __init__(self):
            state.uis.append(self)

        def start(self):
            log.append(("ui.start",))

        def call(self, fn):
            return True

        def stop(self, *a, **k):
            log.append(("ui.stop",))

    class Settings:
        def __init__(self, initial, on_save, bridge=None, ui=None, updater=None):
            state.windows["settings"] = (self, ui)
            state.settings_updater = updater

        def show(self):
            state.shows += 1
            log.append(("settings.show",))
            return True

    class Flash:
        def __init__(self, bridge, config, firmware_dir, ui=None):
            state.windows["flash"] = (self, ui)

        def show(self, port=None, firmware=None):
            return True

    def run_tray(bridge, open_settings, quit_callback, open_flash=None, updater=None,
                 on_check=None, on_update=None, quit_event=None, can_quit=None,
                 on_quit_refused=None):               # PHASE13 §11.5
        log.append(("run_tray",))
        state.quit_args = SimpleNamespace(quit_callback=quit_callback, can_quit=can_quit,
                                          on_quit_refused=on_quit_refused)
        state.tray_kw = dict(updater=updater, on_check=on_check, on_update=on_update,
                             quit_event=quit_event)
        state.tray_args = (open_settings, open_flash)
        state.signal = signal_threads()
        state.daemon = [t.daemon for t in state.signal]
        state.during()

    monkeypatch.setattr(main_mod, "Bridge", Bridge)
    monkeypatch.setattr(main_mod, "_kernel32", lambda: kernel)
    monkeypatch.setattr(main_mod, "_acquire_mutex", lambda: log.append(("acquire",)) or state.first)
    monkeypatch.setattr(main_mod, "_release_mutex", lambda: log.append(("release",)))
    for module, name, fake in ((settings_ui, "SettingsWindow", Settings),
                               (flash_ui, "FlashWindow", Flash), (tray, "run_tray", run_tray),
                               (ui_thread, "UiThread", Ui)):
        monkeypatch.setattr(module, name, fake)
        if hasattr(main_mod, name):
            monkeypatch.setattr(main_mod, name, fake)
    state.run = lambda *argv: main_mod.main(list(argv))
    yield state


def index(log, name):
    return next(i for i, entry in enumerate(log) if entry[0] == name)


# ================================================================ first instance §5.2, §8.5
def test_first_instance_opens_settings_once_before_tray(app):
    app.run()
    names = [e[0] for e in app.log]
    assert app.shows == 1 and index(app.log, "settings.show") < index(app.log, "run_tray")
    assert index(app.log, "acquire") < index(app.log, "create") < index(app.log, "bridge.start")
    assert index(app.log, "bridge.start") < index(app.log, "ui.start") < index(app.log, "run_tray")
    assert app.log[index(app.log, "create")] == ("create", None, False, False, EVENT_NAME)
    assert len(app.uis) == 1
    assert app.windows["settings"][1] is app.uis[0] and app.windows["flash"][1] is app.uis[0]
    settings, flash = app.windows["settings"][0], app.windows["flash"][0]
    assert app.tray_args == (settings.show, flash.show)
    assert names.count("open") == 0


def test_first_instance_autostart_stays_quiet(app):
    app.run("--autostart")
    assert app.shows == 0 and "run_tray" in [e[0] for e in app.log]


def test_shutdown_order_and_signal_thread_stops(app):
    app.run("--autostart")
    assert len(app.signal) == 1 and app.daemon == [True]        # "SettingsSignal", daemon
    assert not app.signal[0].is_alive()
    tail = [e[0] for e in app.log[index(app.log, "run_tray") + 1:]]
    assert tail == ["set", "close", "ui.stop", "bridge.stop", "release"]      # §5.2, §11.10
    assert ("close", EVENT) in app.log
    assert app.shows == 0                                       # the wake-up is not a request


def test_shutdown_runs_when_tray_raises(app):
    def boom():
        raise RuntimeError("tray died")

    app.during = boom
    with pytest.raises(RuntimeError):
        app.run("--autostart")
    names = [e[0] for e in app.log]
    for name in ("close", "ui.stop", "bridge.stop", "release"):
        assert name in names
    assert wait_for(lambda: not signal_threads())


def test_event_signaled_shows_settings(app):
    got = []

    def during():
        app.kernel.event.set()
        got.append(wait_for(lambda: app.shows == 1))

    app.during = during
    app.run("--autostart")
    assert got == [True] and app.shows == 1
    assert set(app.kernel.wait_ms) == {500}


def test_create_event_failure_has_no_signal_thread_and_no_close(app):
    app.kernel.create_result = None
    app.run()
    assert app.signal == [] and app.shows == 1
    assert "close" not in app.kernel.names()                    # §11.10


def test_non_windows_first_instance_still_opens_settings(app, main_mod, monkeypatch):
    monkeypatch.setattr(main_mod, "_kernel32", lambda: None)
    app.run()
    assert app.shows == 1 and app.signal == []
    assert not {"create", "open", "set", "close"} & {e[0] for e in app.log}


def test_no_tray_mode_creates_no_event(app, main_mod, monkeypatch):
    def interrupt(_):
        raise KeyboardInterrupt

    with monkeypatch.context() as m:
        m.setattr(main_mod.time, "sleep", interrupt)
        app.run("--no-tray")
    assert app.shows == 0 and not {"create", "open", "set"} & {e[0] for e in app.log}


# ================================================================ second instance §5.2, §11.9/10
def test_second_instance_signals_and_returns_0(app):
    app.first = False
    assert app.run() == 0
    assert ("open", 0x0002, False, EVENT_NAME) in app.log
    assert ("set", EVENT) in app.log and ("close", EVENT) in app.log
    assert "release" in [e[0] for e in app.log]
    assert "bridge" not in [e[0] for e in app.log] and app.uis == [] and app.shows == 0


def test_second_instance_autostart_is_silent_and_returns_1(app):
    app.first = False
    assert app.run("--autostart") == 1
    assert not {"open", "set", "create"} & {e[0] for e in app.log}
    assert "release" in [e[0] for e in app.log] and app.uis == []


def test_second_instance_retries_until_event_exists(app):
    app.first = False
    app.kernel.open_results = [None, None, EVENT]
    assert app.run() == 0
    assert app.kernel.names().count("open") == 3 and app.kernel.names().count("set") == 1


def test_second_instance_without_event_returns_1(app):
    app.first = False
    app.kernel.open_results = [None]
    started = time.monotonic()
    assert app.run() == 1
    assert time.monotonic() - started < 3.0
    assert app.kernel.names().count("open") >= 2                # §11.9 retried
    assert "set" not in app.kernel.names() and "close" not in app.kernel.names()


def test_second_instance_setevent_failure_returns_1_and_closes(app):
    app.first = False
    app.kernel.set_result = 0
    assert app.run() == 1
    assert ("close", EVENT) in app.log


# ================================================================ helpers §5.3, §11.14, §11.17
@pytest.mark.skipif(os.name != "nt", reason="Windows kernel32")
def test_kernel32_helper_returns_a_dll_on_windows(main_mod):
    assert main_mod._kernel32() is not None


def test_helpers_declare_ctypes_signatures(main_mod, monkeypatch):
    kernel = FakeKernel32()
    monkeypatch.setattr(main_mod, "_kernel32", lambda: kernel)
    handle = main_mod._create_show_event()
    assert handle == EVENT
    assert main_mod._signal_show_event() is True
    thread, stop = main_mod._start_show_watcher(handle, lambda: None)
    assert wait_for(lambda: kernel.wait_ms)
    stop()
    for name in ("CreateEventW", "OpenEventW", "SetEvent", "WaitForSingleObject", "CloseHandle"):
        fn = getattr(kernel, name)
        assert getattr(fn, "argtypes", None), name
        assert hasattr(fn, "restype"), name
    assert kernel.CreateEventW.restype is ctypes.c_void_p
    assert kernel.OpenEventW.restype is ctypes.c_void_p
    for name in ("SetEvent", "WaitForSingleObject", "CloseHandle"):
        assert getattr(kernel, name).argtypes[0] is ctypes.c_void_p, name


def test_signal_show_event_gives_up_after_timeout(main_mod, monkeypatch):
    kernel = FakeKernel32()
    kernel.open_results = [None]
    monkeypatch.setattr(main_mod, "_kernel32", lambda: kernel)
    assert main_mod._signal_show_event(timeout=0.2) is False


def watcher(main_mod, monkeypatch, on_signal, **kernel_attrs):
    kernel = FakeKernel32()
    for key, value in kernel_attrs.items():
        setattr(kernel, key, value)
    monkeypatch.setattr(main_mod, "_kernel32", lambda: kernel)
    thread, stop = main_mod._start_show_watcher(EVENT, on_signal)
    return kernel, thread, stop


def test_watcher_calls_on_signal_each_time_and_stop_is_repeatable(main_mod, monkeypatch):
    calls = []
    kernel, thread, stop = watcher(main_mod, monkeypatch, lambda: calls.append(1))
    try:
        assert thread.name == "SettingsSignal" and thread.daemon
        for n in (1, 2):
            kernel.event.set()
            assert wait_for(lambda: len(calls) == n)
    finally:
        stop()
    assert not thread.is_alive() and len(calls) == 2
    assert kernel.names() == ["set", "close"]
    stop()
    assert kernel.names() == ["set", "close"]                   # §11.17


@pytest.mark.parametrize("code", [0xFFFFFFFF, 0x80])
def test_watcher_ends_on_unexpected_wait_result(main_mod, monkeypatch, code):
    calls = []
    kernel, thread, stop = watcher(main_mod, monkeypatch, lambda: calls.append(1), wait_result=code)
    assert wait_for(lambda: not thread.is_alive())
    assert calls == []                                          # §11.10
    stop()
    assert kernel.names().count("close") == 1


def test_watcher_does_not_close_handle_while_thread_still_alive(main_mod, monkeypatch):
    entered, release = threading.Event(), threading.Event()

    def stuck():
        entered.set()
        release.wait(5)

    kernel, thread, stop = watcher(main_mod, monkeypatch, stuck)
    kernel.event.set()
    assert entered.wait(3)
    try:
        stop()                                                  # join(1.0) times out
        assert thread.is_alive() and "close" not in kernel.names()
    finally:
        release.set()
        thread.join(3)
    assert not thread.is_alive()


# ================================================================ --flash §4.3, §8.4
def flash_mode(main_mod, monkeypatch, result, shown=True):
    from tools.bridge import flash_ui, ui_thread
    log = []

    class Ui:
        thread = threading.current_thread()          # alive (§11.25)

        def start(self):
            log.append("ui.start")

        def call(self, fn):
            return shown

        def stop(self, *a, **k):
            log.append("ui.stop")

    class Window:
        def __init__(self, bridge, config, firmware_dir, ui=None):
            assert bridge is None and isinstance(ui, Ui)
            self.result = None
            self.closed = threading.Event()
            self.closed.set()

        def show(self, port=None, firmware=None):
            log.append(("show", port, firmware))
            if not shown:
                return False
            self.closed.clear()

            def finish():
                self.result = result
                log.append("closed")
                self.closed.set()

            threading.Timer(0.1, finish).start()
            return True

    for module, name, fake in ((flash_ui, "FlashWindow", Window), (ui_thread, "UiThread", Ui)):
        monkeypatch.setattr(module, name, fake)
        if hasattr(main_mod, name):
            monkeypatch.setattr(main_mod, name, fake)
    monkeypatch.setattr(main_mod, "_tray_running", lambda: False)
    return main_mod.main(["--flash", "--port", "COM9", "--firmware", "fw.bin"]), log


@pytest.mark.parametrize("result,code", [(True, 0), (False, 1), (None, 1)])
def test_flash_mode_waits_for_closed_and_maps_result(main_mod, monkeypatch, result, code):
    got, log = flash_mode(main_mod, monkeypatch, result)
    assert got == code
    assert log == ["ui.start", ("show", "COM9", "fw.bin"), "closed", "ui.stop"]


def test_flash_mode_returns_1_when_ui_unavailable(main_mod, monkeypatch):
    got, log = flash_mode(main_mod, monkeypatch, True, shown=False)
    assert got == 1 and log[-1] == "ui.stop"


@pytest.mark.parametrize("result,code", [(None, 1), (False, 1), (True, 0)])
def test_flash_mode_stops_waiting_when_ui_thread_dies(main_mod, monkeypatch, result, code):
    """§11.25: closed is never set, the BridgeUI thread is gone."""
    from tools.bridge import flash_ui, ui_thread
    dead = threading.Thread(target=lambda: None)
    dead.start()
    dead.join()
    closed = threading.Event()

    class Ui:
        thread = dead

        def start(self):
            pass

        def call(self, fn):
            return True

        def stop(self, *a, **k):
            pass

    class Window:
        def __init__(self, *a, **k):
            self.result, self.closed = result, closed

        def show(self, port=None, firmware=None):
            return True

    for module, name, fake in ((flash_ui, "FlashWindow", Window), (ui_thread, "UiThread", Ui)):
        monkeypatch.setattr(module, name, fake)
        if hasattr(main_mod, name):
            monkeypatch.setattr(main_mod, name, fake)
    monkeypatch.setattr(main_mod, "_tray_running", lambda: False)
    got = []
    runner = threading.Thread(target=lambda: got.append(main_mod.main(["--flash"])), daemon=True)
    runner.start()
    runner.join(3)
    hung = runner.is_alive()
    closed.set()                                     # let a stuck runner finish
    runner.join(3)
    assert not hung and got == [code]


# ================================================================ tray §7, §8.7
def test_tray_settings_is_default_item_and_opens_settings(monkeypatch):
    from tools.bridge import tray as traymod
    made, opened = [], []

    class Icon:
        def __init__(self, *a, **k):
            made.append(self)

        def run(self, setup=None):
            pass

    monkeypatch.setattr(traymod.pystray, "Icon", Icon)
    side = {"mode": "tcp", "port": 7781, "client": False, "connected": True, "lines_in": 0,
            "last_rx": None, "error": None}
    status = {"running": True, "board_connected": False, "board_auto": False, "sys": side,
              "ai": side}
    bridge = SimpleNamespace(config={"board": "COM5"}, status=lambda: status)
    traymod.run_tray(bridge, lambda: opened.append(1), lambda: None, lambda: None)
    icon = made[0]
    items = list(icon.menu)
    assert [i.text for i in items if i.default] == ["Settings…"]
    icon.menu(icon)                                             # left click = default item
    assert opened == [1]
    assert [i.text for i in items][3:] == ["Flash firmware…", "Settings…", "Stop bridge", "Quit"]
