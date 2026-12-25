"""PHASE7 (R-CM-008) tray, Settings and __main__ wiring. Written from docs/specs/PHASE7.md only.

pystray.Icon, UpdateChecker, UiThread (for __main__) and messageboxes are fakes.
"""
import threading
import time
import tkinter as tk
import tkinter.messagebox
from types import SimpleNamespace

import pytest

from conftest import wait_for
from test_phase9_main import app, main_mod  # noqa: F401  (fixtures)
from test_phase9_ui import on_ui, press, tops, walk

TITLE = "CenterMonitor Bridge"
NOTIFY = "Version {} is available. Right-click the tray icon to update."
DAMAGED = ("The downloaded installer is damaged (SHA-256 mismatch). "
           "It was deleted; try again later.")


def release(version):
    return SimpleNamespace(version=version)


class Updater:
    def __init__(self, **state):
        self.values = {"current": "0.3.1", "available": None, "last_check": None,
                       "last_error": None, "downloading": False, "progress": None,
                       "download_error": None, **state}

    def state(self):
        return dict(self.values)


# ================================================================ tray §8, §14.7, §14.17
class Icon:
    def __init__(self, *a, **k):
        self.made = True
        self.menu, self.title, self.visible = None, "", False
        self.notes, self.images, self.menu_updates, self.stopped = [], 0, 0, 0
        self.notify_error = None
        Icon.last = self

    def __setattr__(self, name, value):
        if name == "icon":
            self.__dict__["images"] = self.__dict__.get("images", 0) + 1
        object.__setattr__(self, name, value)

    def run(self, setup=None):
        setup(self)

    def stop(self):
        self.stopped += 1

    def update_menu(self):
        self.menu_updates += 1

    def notify(self, message, title=None):
        self.notes.append((message, title))
        if self.notify_error:
            raise self.notify_error


def status(sys_port=7781):
    side = {"mode": "tcp", "port": sys_port, "client": False, "connected": True, "lines_in": 0,
            "last_rx": None, "error": None}
    return {"running": True, "board_connected": False, "board_auto": False,
            "sys": side, "ai": dict(side)}


@pytest.fixture
def tray(monkeypatch):
    from tools.bridge import tray as traymod
    monkeypatch.setattr(traymod.pystray, "Icon", Icon)
    started = []

    def start(board="COM5", flash=True, **kw):
        bridge = SimpleNamespace(config={"board": board}, status=status)
        quits, errors = [], []
        Icon.last = None

        def run():
            try:
                traymod.run_tray(bridge, lambda: None, lambda: quits.append(1),
                                 (lambda: None) if flash else None, **kw)
            except BaseException as exc:
                errors.append(repr(exc))

        thread = threading.Thread(target=run, daemon=True)
        thread.start()
        assert wait_for(lambda: Icon.last is not None and Icon.last.title.startswith(
            "CenterMonitor bridge — ")), errors
        icon = Icon.last
        started.append((thread, icon))
        return SimpleNamespace(icon=icon, quits=quits, thread=thread, errors=errors)

    yield start
    for thread, icon in started:
        if thread.is_alive():
            item(icon, "Quit")(icon)
            thread.join(3)


def texts(icon):
    return [i.text for i in icon.menu.items]


def item(icon, text):
    return next(i for i in icon.menu.items if i.text == text)


def update_item(icon):
    return next(i for i in icon.menu.items if i.text == "Update" or i.text.startswith("Update to"))


def test_tray_without_updater_is_unchanged(tray):
    t = tray()
    assert texts(t.icon)[3:] == ["Flash firmware…", "Settings…", "Stop bridge", "Quit"]
    assert len(texts(t.icon)) == 7 and "Update" not in t.icon.title and t.icon.notes == []


def test_tray_menu_order_visibility_and_callbacks(tray):
    updater, checks, updates = Updater(), [], []
    t = tray(updater=updater, on_check=lambda: checks.append(1), on_update=lambda: updates.append(1))
    assert texts(t.icon)[3:] == ["Flash firmware…", "Settings…", "Check for updates…", "Update",
                                 "Stop bridge", "Quit"]
    assert [i.text for i in t.icon.menu.items if i.default] == ["Settings…"]
    assert not update_item(t.icon).visible
    before = t.icon.menu_updates
    updater.values["available"] = release("0.4.0")
    assert update_item(t.icon).text == "Update to 0.4.0" and update_item(t.icon).visible
    assert wait_for(lambda: t.icon.menu_updates > before, timeout=2.5)
    item(t.icon, "Check for updates…")(t.icon)
    update_item(t.icon)(t.icon)
    assert checks == [1] and updates == [1]
    before = t.icon.menu_updates
    updater.values["downloading"] = True
    assert not update_item(t.icon).visible
    assert wait_for(lambda: t.icon.menu_updates > before, timeout=2.5)


@pytest.mark.parametrize("kw,expected", [
    (dict(on_update=lambda: None), ["Update"]),
    (dict(on_check=lambda: None), ["Check for updates…"]),
    (dict(), []),
])
def test_tray_items_exist_only_with_their_callback(tray, kw, expected):
    t = tray(updater=Updater(), **kw)
    assert [x for x in texts(t.icon) if x.startswith(("Update", "Check"))] == expected


def test_tray_no_update_item_without_updater(tray):
    t = tray(on_update=lambda: None)
    assert not [x for x in texts(t.icon) if x.startswith("Update")]


@pytest.mark.parametrize("board", ["COM5", "X" * 150])
def test_tray_tooltip_keeps_the_update_suffix_within_127(tray, board):
    updater = Updater(available=release("0.4.0"))
    t = tray(board=board, updater=updater)
    assert wait_for(lambda: t.icon.title.endswith(" · Update 0.4.0"), timeout=2.5), t.icon.title
    assert len(t.icon.title) <= 127
    if len(board) > 100:
        assert len(t.icon.title) == 127


@pytest.mark.parametrize("progress,percent", [
    ((50, 200), 25), (None, 0), ((5, 0), 0), ((300, 200), 100), ((199, 200), 99)])
def test_tray_tooltip_downloading_replaces_available(tray, progress, percent):
    updater = Updater(available=release("0.4.0"), downloading=True, progress=progress)
    t = tray(board="X" * 150, updater=updater)
    suffix = f" · Downloading update {percent}%"
    assert wait_for(lambda: t.icon.title.endswith(suffix), timeout=2.5), t.icon.title
    assert "Update 0.4.0" not in t.icon.title and len(t.icon.title) == 127


@pytest.mark.parametrize("fail", [False, True])
def test_tray_notifies_once_per_version_and_keeps_icon_colour(tray, fail):
    updater = Updater()
    t = tray(updater=updater)
    if fail:
        t.icon.notify_error = RuntimeError("no balloon")
    images = t.icon.images

    def loop_saw(predicate):
        assert wait_for(lambda: predicate(t.icon.title), timeout=2.5), t.icon.title

    updater.values["available"] = release("0.4.0")
    loop_saw(lambda x: x.endswith("Update 0.4.0"))
    assert wait_for(lambda: t.icon.notes == [(NOTIFY.format("0.4.0"), TITLE)], timeout=2.5)
    updater.values["available"] = None
    loop_saw(lambda x: "Update" not in x)
    updater.values["available"] = release("0.4.0")
    loop_saw(lambda x: x.endswith("Update 0.4.0"))
    updater.values["available"] = release("0.5.0")
    loop_saw(lambda x: x.endswith("Update 0.5.0"))
    assert wait_for(lambda: len(t.icon.notes) == 2, timeout=2.5)
    assert t.icon.notes[1] == (NOTIFY.format("0.5.0"), TITLE)
    assert t.icon.images == images and t.thread.is_alive()


def test_tray_quit_event_quits_once_and_quickly(tray):
    event = threading.Event()
    t = tray(quit_event=event)
    time.sleep(0.05)
    event.set()
    started = time.monotonic()
    t.thread.join(2)
    assert not t.thread.is_alive() and time.monotonic() - started < 0.6     # §14.17 (0.2 s)
    assert t.quits == [1] and t.icon.stopped == 1
    item(t.icon, "Quit")(t.icon)
    assert t.quits == [1] and t.icon.stopped == 1


def test_tray_menu_quit_then_quit_event_is_single(tray):
    event = threading.Event()
    t = tray(quit_event=event)
    item(t.icon, "Quit")(t.icon)
    event.set()
    t.thread.join(3)
    assert not t.thread.is_alive() and t.quits == [1] and t.icon.stopped == 1


# ================================================================ Settings §10, §14.6
@pytest.fixture
def settings(ui, monkeypatch):
    from tools.bridge import config, settings_ui
    monkeypatch.setattr(settings_ui, "list_ports", SimpleNamespace(comports=lambda: []))
    init = tk.Toplevel.__init__

    def hidden(self, *a, **k):
        init(self, *a, **k)
        self.attributes("-alpha", 0)

    monkeypatch.setattr(tk.Toplevel, "__init__", hidden)

    def open_(initial=None, **kw):
        saved = []
        values = {**config.DEFAULTS, "board": "COM5", **(initial or {})}
        window = settings_ui.SettingsWindow(values, saved.append, bridge=None, ui=ui, **kw)
        assert window.show() is True
        on_ui(ui, lambda root: None)
        return saved

    return open_


def set_version(monkeypatch, value):
    from tools.bridge import settings_ui, updater
    monkeypatch.setattr(updater, "current_version", lambda: value)
    if hasattr(settings_ui, "current_version"):
        monkeypatch.setattr(settings_ui, "current_version", lambda: value)


def layout(ui):
    """[(widget class, text, grid row)] for every widget; row = that of its direct child."""
    def read(root):
        win = tops(root)[0]
        out = []
        for top_child in win.winfo_children():
            row = int(top_child.grid_info().get("row", -1))
            for w in [top_child, *walk(top_child)]:
                keys = w.keys()
                text = str(w.cget("text")) if "text" in keys else ""
                if not text and "textvariable" in keys and w.winfo_class() == "TLabel":
                    name = str(w.cget("textvariable"))
                    text = str(w.getvar(name)) if name else ""
                out.append((w.winfo_class(), text, row))
        return out

    return on_ui(ui, read)


def version_label(ui):
    found = [t for c, t, _ in layout(ui) if c == "TLabel" and t.startswith("Version ")]
    return found[0] if len(found) == 1 else found


def row_of(rows, text):
    return next(r for _, t, r in rows if t == text or (text == "Version " and t.startswith(text)))


def box_selected(ui):
    def read(root):
        box = next(w for w in walk(tops(root)[0]) if w.winfo_class() == "TCheckbutton"
                   and str(w.cget("text")) == "Check for updates automatically")
        return str(box.getvar(str(box.cget("variable")))) in ("1", "True")

    return on_ui(ui, read)


def test_settings_new_rows_follow_autostart_and_others_are_unchanged(ui, settings):
    settings(updater=Updater())
    rows = layout(ui)
    for text in ("Board", "System", "AI", "Board destination", "WiFi host / TCP port",
                 "Board WiFi SSID / password", "Apps connect via", "System port", "AI port",
                 "Start with Windows", "Refresh SSIDs", "Send to board", "Board status",
                 "Refresh ports", "Save", "Cancel"):
        assert any(t == text for _, t, _ in rows), text
    order = [row_of(rows, t) for t in ("Apps connect via", "Start with Windows",
                                       "Check for updates automatically", "Version ",
                                       "Refresh ports")]
    assert order == sorted(order) and len(set(order)) == 5, order
    assert row_of(rows, "Save") == row_of(rows, "Refresh ports")
    assert row_of(rows, "Refresh ports") - row_of(rows, "Version ") >= 2    # error row between


@pytest.mark.parametrize("initial,expected", [({}, True), ({"update_check": True}, True),
                                              ({"update_check": False}, False)])
@pytest.mark.parametrize("toggle", [False, True])
def test_settings_checkbox_initial_value_and_save(ui, settings, initial, expected, toggle):
    saved = settings(initial=initial, updater=Updater())
    assert box_selected(ui) is expected
    if toggle:
        on_ui(ui, lambda root: next(
            w for w in walk(tops(root)[0]) if w.winfo_class() == "TCheckbutton"
            and str(w.cget("text")) == "Check for updates automatically").invoke())
    press(ui, "Save")
    assert len(saved) == 1 and saved[0]["update_check"] is (expected != toggle)


def test_settings_version_label_and_refresh_after_a_check(ui, settings):
    updater = Updater()
    settings(updater=updater)
    assert version_label(ui) == "Version 0.3.1 · not checked yet"
    moment = 1_790_000_000.0
    updater.values["last_check"] = moment
    stamp = time.strftime("%Y-%m-%d %H:%M", time.localtime(moment))
    assert wait_for(lambda: version_label(ui) == f"Version 0.3.1 · last checked {stamp}",
                    timeout=2.5)


def test_settings_version_label_unknown_with_updater(ui, settings):
    settings(updater=Updater(current=None))
    assert version_label(ui) == "Version unknown · not checked yet"


@pytest.mark.parametrize("version,text", [("0.3.1", "Version 0.3.1"), (None, "Version unknown")])
def test_settings_version_label_without_updater(ui, settings, monkeypatch, version, text):
    set_version(monkeypatch, version)
    settings()
    assert version_label(ui) == text


# ================================================================ __main__ §9, §14
class Dialogs:
    """Fake messageboxes. `block` keeps one open the way a real modal does: with a nested loop."""

    def __init__(self):
        self.calls, self.answer, self.block = [], False, None

    def make(self, kind):
        def show(title, message, parent=None, **kw):
            where = (parent.winfo_class(), threading.current_thread().name)
            self.calls.append((kind, title, message, where))
            if self.block:
                deadline = time.monotonic() + 8
                while not self.block.is_set() and time.monotonic() < deadline:
                    parent.update()
                    time.sleep(0.005)
            return self.answer if kind == "askyesno" else "ok"

        return show


ON_ROOT = ("Tk", "BridgeUI")          # parent is the hidden root, dialog opened on BridgeUI


@pytest.fixture
def wired(app, ui, monkeypatch):  # noqa: F811
    """Phase 9 `app` plus a fake UpdateChecker, fake messageboxes and the shared real BridgeUI."""
    from tools.bridge import config, settings_ui, ui_thread, updater
    w = SimpleNamespace(app=app, ui=ui, call_ok=True, checkers=[], dialogs=Dialogs(),
                        result=None, check_gate=None, check_threads=[], installs=0, checks=0)

    class Checker(Updater):
        def __init__(self, config_getter, on_change=None, **kw):
            super().__init__()
            self.config_getter, self.on_change, self.kw = config_getter, on_change, kw
            w.checkers.append(self)
            app.log.append(("checker",))

        def start(self):
            app.log.append(("checker.start",))

        def stop(self, *a, **k):
            app.log.append(("checker.stop",))

        def check_now(self):
            w.checks += 1
            w.check_threads.append(threading.current_thread().name)
            if w.check_gate:
                w.check_gate.wait(5)
            return w.result

        def download_and_install(self):
            w.installs += 1

    def call(self, fn):
        return ui.call(fn) if w.call_ok else False

    monkeypatch.setattr(updater, "UpdateChecker", Checker)
    monkeypatch.setattr(ui_thread.UiThread, "call", call)       # the fake class from `app`
    for kind in ("askyesno", "showinfo", "showwarning", "showerror"):
        monkeypatch.setattr(tkinter.messagebox, kind, w.dialogs.make(kind))

    def run(body, *argv):
        errors = []

        def during():
            try:
                body()
            except BaseException as exc:          # surface assertion errors after shutdown
                errors.append(exc)

        app.during = during
        app.run(*(argv or ("--autostart",)))
        if errors:
            raise errors[0]

    w.run = run
    w.settings_ui, w.config = settings_ui, config
    yield w
    if w.check_gate:
        w.check_gate.set()
    if w.dialogs.block:
        w.dialogs.block.set()
    idle()
    settle(ui)


def settle(ui):
    """Two round trips: a queued fn, then the after(0) it scheduled, have both run."""
    for _ in range(2):
        on_ui(ui, lambda root: None)
        time.sleep(0.02)


def kw(w):
    return w.app.tray_kw


def manual_threads():
    return [t for t in threading.enumerate() if t.name == "UpdateManual" and t.is_alive()]


def idle():
    assert wait_for(lambda: not manual_threads(), timeout=3)


def error(kind, message="boom"):
    from tools.bridge.updater import UpdateError
    return UpdateError(kind, message)


def result(status, **k):
    return SimpleNamespace(status=status, release=k.get("release"), error=k.get("error"))


def test_tray_mode_creates_starts_and_stops_the_checker(wired):
    def body():
        checker, = wired.checkers
        assert checker.config_getter is wired.config.load
        assert callable(checker.on_change) and callable(checker.kw["on_installed"])
        assert kw(wired)["updater"] is checker
        assert callable(kw(wired)["on_check"]) and callable(kw(wired)["on_update"])
        assert isinstance(kw(wired)["quit_event"], threading.Event)
        assert wired.app.settings_updater is checker
        assert not kw(wired)["quit_event"].is_set()
        kw(wired)["on_update"]()
        assert wired.installs == 1

    wired.run(body)
    names = [e[0] for e in wired.app.log]
    assert names.index("ui.start") < names.index("checker") < names.index("checker.start")
    assert names.index("checker.start") < names.index("run_tray")
    assert names.index("run_tray") < names.index("checker.stop") < names.index("ui.stop")
    assert wired.dialogs.calls == [] and wired.checks == 0


def test_on_installed_requests_quit(wired):
    def body():
        wired.checkers[0].kw["on_installed"]()
        assert kw(wired)["quit_event"].is_set()

    wired.run(body)


@pytest.mark.parametrize("argv", [["--no-tray"], ["--set-autostart", "on"], ["--flash"],
                                  [], ["--autostart"]])
def test_other_modes_create_no_checker(wired, main_mod, monkeypatch, argv):  # noqa: F811
    from tools.bridge import autostart, flash_ui
    if not argv or argv == ["--autostart"]:
        wired.app.first = False                       # second instance
    monkeypatch.setattr(autostart, "set_enabled", lambda *a, **k: True)
    monkeypatch.setattr(main_mod, "_tray_running", lambda: False)

    class Window:
        def __init__(self, *a, **k):
            self.result, self.closed = True, threading.Event()
            self.closed.set()

        def show(self, *a, **k):
            return True

    monkeypatch.setattr(flash_ui, "FlashWindow", Window)

    def interrupt(_):
        raise KeyboardInterrupt

    with monkeypatch.context() as m:
        if argv == ["--no-tray"]:
            m.setattr(main_mod.time, "sleep", interrupt)
        main_mod.main(argv)
    assert wired.checkers == []


def check(wired, res, answer=False):
    wired.result, wired.dialogs.answer = res, answer
    kw(wired)["on_check"]()
    assert wait_for(lambda: wired.dialogs.calls)
    idle()
    settle(wired.ui)
    return wired.dialogs.calls


@pytest.mark.parametrize("answer", [True, False])
def test_manual_check_available_asks_and_installs_on_yes(wired, answer):
    def body():
        calls = check(wired, result("available", release=release("0.4.0")), answer)
        assert calls == [("askyesno", TITLE, "Version 0.4.0 is available (installed 0.3.1). "
                                             "Download and install now?", ON_ROOT)]
        assert wired.installs == (1 if answer else 0)
        assert wired.check_threads == ["UpdateManual"]

    wired.run(body)


def test_manual_check_latest(wired):
    def body():
        assert check(wired, result("latest")) == [
            ("showinfo", TITLE, "CenterMonitor Bridge 0.3.1 is the latest version.", ON_ROOT)]
        assert wired.installs == 0

    wired.run(body)


def test_manual_check_error(wired):
    def body():
        calls = check(wired, result("error", error=error("offline", "No connection")))
        assert calls == [("showwarning", TITLE, "Could not check for updates: No connection",
                          ON_ROOT)]

    wired.run(body)


@pytest.mark.parametrize("stage", ["checking", "dialog"])
def test_manual_check_is_not_stacked(wired, stage):
    def body():
        wired.result = result("latest")
        gate = threading.Event()
        if stage == "checking":
            wired.check_gate = gate
        else:
            wired.dialogs.block = gate
        started = time.monotonic()
        kw(wired)["on_check"]()
        assert time.monotonic() - started < 1.0                 # tray callback does not block
        assert wait_for(lambda: wired.checks == 1 if stage == "checking"
                        else wired.dialogs.calls)
        kw(wired)["on_check"]()
        time.sleep(0.1)
        assert wired.checks == 1
        gate.set()
        idle()
        settle(wired.ui)
        wired.check_gate = wired.dialogs.block = None
        kw(wired)["on_check"]()                                 # allowed again afterwards
        assert wait_for(lambda: wired.checks == 2)
        idle()

    wired.run(body)


def test_manual_guard_released_when_ui_call_fails(wired):
    def body():
        wired.result, wired.call_ok = result("latest"), False
        for n in (1, 2):
            kw(wired)["on_check"]()
            assert wait_for(lambda: wired.checks == n)
            idle()
        settle(wired.ui)
        assert wired.dialogs.calls == []

    wired.run(body)


@pytest.mark.parametrize("kind,message,expected", [
    ("checksum", "x", ("showerror", "Update failed: " + DAMAGED)),
    ("offline", "No connection", ("showerror", "Update failed: No connection")),
    ("too_large", "Too large", ("showerror", "Update failed: Too large")),
    ("flash_active", "Finish the firmware flash before updating.",
     ("showwarning", "Finish the firmware flash before updating.")),
    ("cancelled", "x", None),
])
def test_download_error_dialog_once_per_error_object(wired, kind, message, expected):
    def body():
        checker = wired.checkers[0]
        checker.on_change()
        settle(wired.ui)
        assert wired.dialogs.calls == []
        checker.values["download_error"] = error(kind, message)
        checker.on_change()
        checker.on_change()
        want = [] if expected is None else [(expected[0], TITLE, expected[1], ON_ROOT)]
        assert wait_for(lambda: len(wired.dialogs.calls) >= len(want))
        settle(wired.ui)
        assert wired.dialogs.calls == want
        checker.values["download_error"] = error(kind, message)          # a new object
        checker.on_change()
        assert wait_for(lambda: len(wired.dialogs.calls) >= 2 * len(want))
        settle(wired.ui)
        assert wired.dialogs.calls == want + want

    wired.run(body)


@pytest.mark.parametrize("which", ["manual-latest", "manual-available", "download-error"])
def test_ui_queue_is_served_while_an_update_dialog_is_open(wired, which):
    def body():
        gate = threading.Event()
        wired.dialogs.block = gate
        if which == "download-error":
            checker = wired.checkers[0]
            checker.values["download_error"] = error("offline", "No connection")
            checker.on_change()
        else:
            wired.result = (result("latest") if which == "manual-latest"
                            else result("available", release=release("0.4.0")))
            kw(wired)["on_check"]()
        assert wait_for(lambda: wired.dialogs.calls)
        served = threading.Event()
        try:
            assert wired.ui.call(lambda root: served.set())
            assert served.wait(2), "BridgeUI queue blocked by the open dialog"      # §14.21
            assert not gate.is_set()
        finally:
            gate.set()
        idle()
        settle(wired.ui)

    wired.run(body)
