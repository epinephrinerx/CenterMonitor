"""PHASE9 (R-CM-012): UiThread and the Toplevel windows. Written from docs/specs/PHASE9.md only.

Real Tk runs only on the BridgeUI thread. Helpers return plain values (never widgets or
tracebacks) so nothing on the test thread keeps the Tk interpreter alive.
"""
import re
import subprocess
import sys
import threading
import time
import tkinter as tk
import traceback
from io import StringIO
from pathlib import Path
from types import SimpleNamespace

import pytest

from conftest import wait_for

SETTINGS_TITLE = "CenterMonitor bridge settings"
FLASH_TITLE = "Flash CenterMonitor firmware"


# ================================================================ crash regression §8.1/§11.13
def test_open_close_windows_with_gc_on_main_thread_does_not_crash():
    child = Path(__file__).with_name("ui_crash_child.py")
    proc = subprocess.run([sys.executable, str(child)], capture_output=True, text=True,
                          errors="replace", timeout=60)
    if proc.returncode == 77:
        pytest.skip("no usable Tk/display")
    assert "Tcl_AsyncDelete" not in proc.stderr, proc.stderr
    assert proc.returncode == 0, (proc.returncode, proc.stdout, proc.stderr)
    found = re.search(r"OPENED (\d+)", proc.stdout)
    assert found and int(found.group(1)) >= 5, proc.stdout


# ================================================================ helpers
def on_ui(ui, fn):
    done, box = threading.Event(), {}

    def wrapped(root):
        try:
            box["value"] = fn(root)
        except BaseException:
            box["error"] = traceback.format_exc()
        finally:
            done.set()

    assert ui.call(wrapped) is True
    if not done.wait(5):
        frame = sys._current_frames().get(ui.thread.ident)      # where is BridgeUI stuck?
        stack = "".join(traceback.format_stack(frame)) if frame else "thread gone"
        pytest.fail("BridgeUI did not run the function; its stack:\n" + stack)
    assert "error" not in box, box["error"]
    return box["value"]


def make_ui():
    from tools.bridge.ui_thread import UiThread
    ui = UiThread()
    ui.start()
    if not ui.call(lambda root: None):
        ui.stop()
        pytest.skip("no usable Tk/display")
    return ui


# ================================================================ UiThread §3, §8.2, §11.8
def test_fn_runs_on_daemon_thread_bridgeui_with_hidden_root(ui):
    seen = on_ui(ui, lambda root: (threading.current_thread().name,
                                   threading.current_thread() is ui.thread, root.state()))
    assert seen == ("BridgeUI", True, "withdrawn")
    assert ui.thread.daemon is True


def test_call_before_start_returns_false_and_never_runs():
    from tools.bridge.ui_thread import UiThread
    ran = []
    u = UiThread()
    assert u.call(lambda root: ran.append(1)) is False
    u.stop()                                                    # §11.8 no-op before start
    u.start()
    try:
        if not u.call(lambda root: None):
            pytest.skip("no usable Tk/display")
        on_ui(u, lambda root: None)
        assert ran == []
    finally:
        u.stop()


def test_stop_ends_thread_is_repeatable_and_is_single_use():
    u = make_ui()
    thread = u.thread
    u.stop()
    u.stop()
    assert not thread.is_alive()
    ran = []
    assert u.call(lambda root: ran.append(1)) is False
    u.start()                                                   # §11.8 no-op after stop
    assert u.call(lambda root: ran.append(1)) is False
    assert ran == [] and not thread.is_alive()


def test_start_twice_while_running_is_noop(ui):
    thread = ui.thread
    ui.start()
    assert ui.thread is thread
    assert len([t for t in threading.enumerate() if t.name == "BridgeUI"]) == 1


def test_call_does_not_block_and_pending_fns_are_dropped_on_stop():
    u = make_ui()
    thread = u.thread
    entered, release, ran = threading.Event(), threading.Event(), []

    def block(root):
        entered.set()
        release.wait(5)

    assert u.call(block)
    assert entered.wait(5)
    assert u.call(lambda root: ran.append(1)) is True           # returns while UI is busy
    stopper = threading.Thread(target=u.stop, daemon=True)
    stopper.start()
    wait_for(lambda: u.call(lambda root: None) is False, timeout=0.5)
    release.set()
    stopper.join(5)
    assert not stopper.is_alive() and not thread.is_alive()
    assert ran == []                                            # §3.3


def test_exception_in_fn_does_not_stop_later_fns_even_without_stderr(ui, monkeypatch):
    monkeypatch.setattr(sys, "stderr", None)

    def boom(root):
        raise RuntimeError("boom")

    assert ui.call(boom)
    assert on_ui(ui, lambda root: 42) == 42


def test_report_callback_exception_writes_nothing(ui, monkeypatch):
    err, out = StringIO(), StringIO()
    monkeypatch.setattr(sys, "stderr", err)
    monkeypatch.setattr(sys, "stdout", out)
    on_ui(ui, lambda root: root.report_callback_exception(ValueError, ValueError("x"), None))
    assert err.getvalue() == "" and out.getvalue() == ""        # §11.8
    monkeypatch.setattr(sys, "stderr", None)
    on_ui(ui, lambda root: root.report_callback_exception(ValueError, ValueError("x"), None))


def test_stop_from_bridgeui_itself_does_not_join_itself():
    u = make_ui()
    thread = u.thread
    failures, done = [], threading.Event()

    def stop_inside(root):
        try:
            u.stop()
        except BaseException as exc:
            failures.append(repr(exc))
        finally:
            done.set()

    assert u.call(stop_inside)
    assert done.wait(5)
    assert failures == []
    assert wait_for(lambda: not thread.is_alive(), timeout=5)
    u.stop()


def test_stop_destroys_open_windows_on_bridgeui():
    u = make_ui()
    destroyed = []

    def open_window(root):
        win = tk.Toplevel(root)
        win.attributes("-alpha", 0)
        win.bind("<Destroy>", lambda e: destroyed.append(threading.current_thread().name)
                 if e.widget is win else None)

    on_ui(u, open_window)
    u.stop()
    assert destroyed == ["BridgeUI"]                            # §11.2


@pytest.mark.parametrize("error", [tk.TclError, RuntimeError])
def test_tk_init_failure_start_returns_and_call_false(monkeypatch, error):
    from tools.bridge import ui_thread

    def fail(*a, **k):
        raise error("no display")

    monkeypatch.setattr(tk, "Tk", fail)
    if hasattr(ui_thread, "Tk"):
        monkeypatch.setattr(ui_thread, "Tk", fail)
    u = ui_thread.UiThread()
    u.start()                                                   # §3.4, §11.8: no raise
    ran = []
    assert u.call(lambda root: ran.append(1)) is False
    u.stop()
    assert ran == []
    assert u.thread is None or wait_for(lambda: not u.thread.is_alive())


# ================================================================ windows §4, §8.3
@pytest.fixture
def spy(monkeypatch):
    """Record which thread creates Tk objects and who raises windows; keep windows invisible."""
    rec = SimpleNamespace(threads=set(), raised=[], toplevels=[])
    top_init, base_init, var_init = tk.Toplevel.__init__, tk.BaseWidget.__init__, tk.Variable.__init__

    def toplevel(self, *a, **k):
        rec.threads.add(threading.current_thread().name)
        top_init(self, *a, **k)
        self.attributes("-alpha", 0)
        rec.toplevels.append(1)

    def widget(self, *a, **k):
        rec.threads.add(threading.current_thread().name)
        base_init(self, *a, **k)

    def variable(self, *a, **k):
        rec.threads.add(threading.current_thread().name)
        var_init(self, *a, **k)

    monkeypatch.setattr(tk.Toplevel, "__init__", toplevel)
    monkeypatch.setattr(tk.BaseWidget, "__init__", widget)
    monkeypatch.setattr(tk.Variable, "__init__", variable)
    for cls, name in ((tk.Wm, "deiconify"), (tk.Misc, "lift"), (tk.Misc, "focus_force")):
        monkeypatch.setattr(cls, name, lambda self, *a, _n=name, **k: rec.raised.append(
            (_n, threading.current_thread().name)))
    return rec


@pytest.fixture
def no_ports(monkeypatch):
    from tools.bridge import flash_ui, settings_ui
    ports = SimpleNamespace(comports=lambda *a, **k: [])
    monkeypatch.setattr(settings_ui, "list_ports", ports)
    monkeypatch.setattr(flash_ui, "list_ports", ports)


def make_window(kind, ui, tmp_path, saved=None, **cfg):
    from tools.bridge import config
    from tools.bridge.flash_ui import FlashWindow
    from tools.bridge.settings_ui import SettingsWindow
    values = {**config.DEFAULTS, "board": "COM5", **cfg}
    if kind == "settings":
        sink = saved if saved is not None else []
        return SettingsWindow(values, sink.append, bridge=None, ui=ui)
    return FlashWindow(None, values, tmp_path, ui=ui)


def tops(root):
    return [w for w in root.winfo_children() if w.winfo_class() == "Toplevel"]


def titles(ui):
    return on_ui(ui, lambda root: [w.title() for w in tops(root)])


def walk(widget):
    for child in widget.winfo_children():
        yield child
        yield from walk(child)


def press(ui, text):
    def invoke(root):
        next(w for w in walk(tops(root)[0])
             if w.winfo_class() == "TButton" and str(w.cget("text")) == text).invoke()

    on_ui(ui, invoke)


def press_x(ui):
    def close(root):
        win = tops(root)[0]
        win.tk.call(win.protocol("WM_DELETE_WINDOW"))

    on_ui(ui, close)


def pending_afters(ui):
    return on_ui(ui, lambda root: len(root.tk.splitlist(root.tk.call("after", "info"))))


@pytest.mark.parametrize("kind,title", [("settings", SETTINGS_TITLE), ("flash", FLASH_TITLE)])
def test_second_show_raises_the_same_toplevel(ui, spy, no_ports, tmp_path, kind, title):
    window = make_window(kind, ui, tmp_path)
    assert window.show() is True
    assert titles(ui) == [title]
    spy.raised.clear()
    assert window.show() is True
    assert titles(ui) == [title] and len(spy.toplevels) == 1
    assert {name for name, _ in spy.raised} == {"deiconify", "lift", "focus_force"}
    assert {thread for _, thread in spy.raised} == {"BridgeUI"}
    assert spy.threads == {"BridgeUI"}                          # §8.3


@pytest.mark.parametrize("kind,how", [("settings", "Cancel"), ("settings", "Save"), ("settings", "X"),
                                      ("flash", "Close"), ("flash", "X"),
                                      ("settings", "destroy"), ("flash", "destroy")])
def test_close_cleans_up_and_show_opens_a_new_window(ui, spy, no_ports, tmp_path, kind, how):
    saved, errors = [], []
    on_ui(ui, lambda root: setattr(root, "report_callback_exception",
                                   lambda *a: errors.append(str(a[1]))))
    baseline = pending_afters(ui)
    window = make_window(kind, ui, tmp_path, saved)
    window.show()
    assert len(titles(ui)) == 1
    if how == "X":
        press_x(ui)
    elif how == "destroy":
        on_ui(ui, lambda root: tops(root)[0].destroy())
    else:
        press(ui, how)
    assert titles(ui) == []
    assert window._win is None                                  # §11.1
    on_ui(ui, lambda root: None)                                # let after_idle(gc.collect) run
    assert pending_afters(ui) == baseline                       # §11.3 every after() cancelled
    if how == "Save":
        assert len(saved) == 1 and saved[0]["board"] == "COM5"
    if kind == "flash":
        assert window.closed.is_set()                           # §4.2
    assert window.show() is True
    assert len(titles(ui)) == 1 and len(spy.toplevels) == 2
    assert errors == []


@pytest.mark.parametrize("kind", ["settings", "flash"])
def test_show_without_ui_returns_false_and_starts_no_thread(monkeypatch, tmp_path, kind):
    window = make_window(kind, None, tmp_path)
    before = set(threading.enumerate())
    monkeypatch.setattr(tk, "Tk", lambda *a, **k: pytest.fail("show() created Tk"))
    assert window.show() is False                               # §4.1, §11.4
    assert set(threading.enumerate()) == before


class QueueUi:
    """Duck-typed UiThread (§11.4) that only records what was queued."""

    def __init__(self, ok=True):
        self.ok, self.queued, self.on_call = ok, [], None

    def call(self, fn):
        if self.on_call:
            self.on_call()
        if self.ok:
            self.queued.append(fn)
        return self.ok


@pytest.mark.parametrize("kind", ["settings", "flash"])
@pytest.mark.parametrize("ok", [True, False])
def test_show_only_queues_and_touches_no_tk(monkeypatch, tmp_path, kind, ok):
    q = QueueUi(ok)
    window = make_window(kind, q, tmp_path)

    def forbidden(*a, **k):
        raise AssertionError("show() touched Tk")

    for cls in (tk.Tk, tk.Toplevel, tk.BaseWidget, tk.Variable):
        monkeypatch.setattr(cls, "__init__", forbidden)
    before = set(threading.enumerate())
    assert window.show() is ok                                  # §4.1, §11.4
    assert set(threading.enumerate()) == before
    assert len(q.queued) == (1 if ok else 0)


# ================================================================ flash closed/result §11.5
def test_flash_closed_and_result_lifecycle(ui, spy, no_ports, tmp_path):
    window = make_window("flash", ui, tmp_path)
    assert window.closed.is_set() and window.result is None     # created set
    window.result = True
    assert window.show() is True
    assert titles(ui) == [FLASH_TITLE]
    assert not window.closed.is_set() and window.result is None
    window.result = True
    window.show("COM9")                                         # already open: raise only
    on_ui(ui, lambda root: None)
    assert window.result is True and not window.closed.is_set()
    press(ui, "Close")
    assert window.closed.wait(2) and window.result is True


def test_flash_closed_is_cleared_before_ui_call(tmp_path):
    q = QueueUi()
    window = make_window("flash", q, tmp_path)
    seen = []
    q.on_call = lambda: seen.append(window.closed.is_set())
    assert window.show() is True
    assert seen == [False] and not window.closed.is_set()


def test_flash_show_when_ui_call_fails_sets_closed(tmp_path):
    window = make_window("flash", QueueUi(ok=False), tmp_path)
    assert window.show() is False
    assert window.closed.is_set()


def test_flash_stop_of_ui_thread_sets_closed(spy, no_ports, tmp_path):
    u = make_ui()
    window = make_window("flash", u, tmp_path)
    window.show()
    on_ui(u, lambda root: None)
    assert not window.closed.is_set()
    u.stop()
    assert window.closed.is_set() and window._win is None       # §11.1, §11.2
    assert window.show() is False and window.closed.is_set()


def test_flash_browse_dialog_parent_is_the_toplevel(ui, spy, no_ports, monkeypatch, tmp_path):
    from tools.bridge import flash_ui
    parents = []
    monkeypatch.setattr(flash_ui.filedialog, "askopenfilename",
                        lambda **k: parents.append(k["parent"].winfo_class()) or "")
    window = make_window("flash", ui, tmp_path)
    window.show()
    press(ui, "Browse .bin…")
    assert parents == ["Toplevel"]                              # §4.1


# ================================================================ wifi mode §11.6, §11.16
def test_flash_wifi_mode_message_on_hidden_root_then_closed(ui, spy, no_ports, monkeypatch,
                                                           tmp_path):
    from tools.bridge import flash_ui
    window = make_window("flash", ui, tmp_path, board_mode="wifi")
    shown = []

    def showinfo(title, text, parent=None, **k):
        shown.append((title, text, parent.winfo_class(), parent.state(),
                      threading.current_thread().name, window.closed.is_set()))

    monkeypatch.setattr(flash_ui.messagebox, "showinfo", showinfo)
    assert window.show() is True
    assert window.closed.wait(5)
    assert shown == [("Flash firmware", "USB only", "Tk", "withdrawn", "BridgeUI", False)]
    assert titles(ui) == [] and spy.toplevels == []             # root survives, no window


def test_flash_wifi_mode_dialog_is_not_duplicated(monkeypatch, tmp_path):
    from tools.bridge import flash_ui
    shown = []
    monkeypatch.setattr(flash_ui.messagebox, "showinfo", lambda *a, **k: shown.append(a))
    q = QueueUi()
    window = make_window("flash", q, tmp_path, board_mode="wifi")
    assert window.show() is True and window.show() is True      # second: no ui.call
    assert len(q.queued) == 1 and not window.closed.is_set()
    fake_root = SimpleNamespace(after_idle=lambda *a: None, after=lambda *a: None,
                                winfo_exists=lambda: True,
                                destroy=lambda: pytest.fail("root must not be destroyed"))
    q.queued.pop()(fake_root)
    assert len(shown) == 1 and window.closed.is_set()
    assert window.show() is True and len(q.queued) == 1         # flag cleared after the dialog
    assert not window.closed.is_set()


def test_flash_wifi_mode_failed_call_clears_the_dialog_flag(tmp_path):
    q = QueueUi(ok=False)
    window = make_window("flash", q, tmp_path, board_mode="wifi")
    assert window.show() is False and window.closed.is_set()
    q.ok = True
    assert window.show() is True and len(q.queued) == 1         # §11.16


# ================================================================ review round §11.21-§11.26
def timers(root):
    """Number of pending timer `after`s (idle callbacks such as after_idle(gc.collect) excluded)."""
    ids = root.tk.splitlist(root.tk.call("after", "info"))
    return sum(str(root.tk.splitlist(root.tk.call("after", "info", i))[-1]) == "timer" for i in ids)


def destroy_and_count_timers(root):
    tops(root)[0].destroy()
    return timers(root)                       # same callback: nothing had a chance to expire


@pytest.fixture
def flash_calls(monkeypatch):
    """No real flashing: record run_flash calls."""
    from tools.bridge import flash_ui
    calls = []
    monkeypatch.setattr(flash_ui, "_flash_marker", lambda: None)
    monkeypatch.setattr(flash_ui.flash, "load_manifest", lambda path: {})
    monkeypatch.setattr(flash_ui.flash, "esptool_args", lambda m, d, p: p)
    monkeypatch.setattr(flash_ui.flash, "run_flash", lambda args, line: calls.append(args) or True)
    monkeypatch.setattr(flash_ui.messagebox, "showerror", lambda *a, **k: None)
    return calls


@pytest.mark.parametrize("kind", ["settings", "flash"])
def test_no_timer_of_the_window_is_pending_right_after_destroy(ui, spy, no_ports, tmp_path, kind):
    baseline = on_ui(ui, timers)                                # §11.26(a)
    window = make_window(kind, ui, tmp_path)
    window.show()
    assert on_ui(ui, timers) > baseline
    assert on_ui(ui, destroy_and_count_timers) == baseline


def test_flash_closed_before_auto_start_has_no_timer_and_never_flashes(ui, spy, no_ports,
                                                                       flash_calls, tmp_path):
    baseline = on_ui(ui, timers)
    window = make_window("flash", ui, tmp_path)

    def open_then_close(root):
        window._open(root, "COM5", None)                        # §11.4; close well before 150 ms
        return destroy_and_count_timers(root)

    assert on_ui(ui, open_then_close) == baseline               # §11.26(b)
    time.sleep(0.4)
    on_ui(ui, lambda root: None)
    assert flash_calls == []


def test_flash_auto_start_does_flash_when_left_open(ui, spy, no_ports, flash_calls, tmp_path):
    """Control for the test above."""
    window = make_window("flash", ui, tmp_path)
    window.show(port="COM5")
    assert wait_for(lambda: flash_calls == ["COM5"] and window.result is True)


class SilentBridge:
    """send_cmd succeeds, the board never answers."""

    def __init__(self):
        self.config = {"board": "COM5", "board_mode": "usb"}
        self.sent = threading.Event()
        self.original = lambda line: None
        self.on_cmd_reply = self.original

    def status(self):
        return {"running": True, "board_connected": True, "board_auto": False}

    def send_cmd(self, cmd):
        self.sent.set()
        return True


def button_state(ui, text):
    return on_ui(ui, lambda root: str(next(
        w for w in walk(tops(root)[0])
        if w.winfo_class() == "TButton" and str(w.cget("text")) == text).cget("state")))


@pytest.mark.parametrize("how", ["Cancel", "X", "destroy"])
def test_closing_settings_ends_the_wifi_worker(ui, spy, no_ports, tmp_path, how):
    window = make_window("settings", ui, tmp_path)
    bridge = window.bridge = SilentBridge()
    window.show()
    assert wait_for(lambda: button_state(ui, "Board status") == "normal")
    press(ui, "Board status")
    assert bridge.sent.wait(2) and window._action_lock.locked()
    if how == "Cancel":
        press(ui, "Cancel")
    elif how == "X":
        press_x(ui)
    else:
        ui.call(lambda root: tops(root)[0].destroy())
    assert wait_for(lambda: not window._action_lock.locked(), timeout=0.5)    # §11.21, §11.26(c)
    assert bridge.on_cmd_reply is bridge.original
    window.show()
    assert wait_for(lambda: button_state(ui, "Board status") == "normal", timeout=1.0)


def test_reopening_in_the_same_callback_still_ends_the_old_wifi_worker(ui, spy, no_ports,
                                                                      tmp_path):
    window = make_window("settings", ui, tmp_path)
    bridge = window.bridge = SilentBridge()
    window.show()
    assert wait_for(lambda: button_state(ui, "Board status") == "normal")
    press(ui, "Board status")
    assert bridge.sent.wait(2) and window._action_lock.locked()

    def destroy_and_reopen(root):
        tops(root)[0].destroy()
        window._open(root)                                      # no event loop turn in between

    on_ui(ui, destroy_and_reopen)
    assert wait_for(lambda: not window._action_lock.locked(), timeout=0.5)    # §11.27
    assert bridge.on_cmd_reply is bridge.original
    assert len(titles(ui)) == 1 and len(spy.toplevels) == 2
    for name in ("Refresh SSIDs", "Send to board", "Board status"):
        assert wait_for(lambda: button_state(ui, name) == "normal", timeout=0.5), name


def test_uithread_ready_timeout_makes_call_false(monkeypatch):
    from tools.bridge import ui_thread
    release = threading.Event()
    real_wait = threading.Event.wait

    def hang(*a, **k):
        real_wait(release, 20)
        raise tk.TclError("too late")

    def short_wait(self, timeout=None):
        # The 5 s ready wait of start() is shortened; every other wait is untouched.
        if self is not release and timeout is not None and 4 <= timeout <= 5:
            timeout = 0.2
        return real_wait(self, timeout)

    monkeypatch.setattr(tk, "Tk", hang)
    if hasattr(ui_thread, "Tk"):
        monkeypatch.setattr(ui_thread, "Tk", hang)
    monkeypatch.setattr(threading.Event, "wait", short_wait)
    u = ui_thread.UiThread()
    try:
        started = time.monotonic()
        u.start()                                               # §11.8, §11.26(d)
        assert time.monotonic() - started < 7
        ran = []
        assert u.call(lambda root: ran.append(1)) is False and ran == []
    finally:
        release.set()
        u.stop()


@pytest.mark.parametrize("kind", ["settings", "flash"])
def test_variables_are_owned_by_the_toplevel(ui, spy, no_ports, monkeypatch, tmp_path, kind):
    masters, init = [], tk.Variable.__init__

    def variable(self, master=None, *a, **k):
        masters.append(None if master is None else master.winfo_class())
        init(self, master, *a, **k)

    monkeypatch.setattr(tk.Variable, "__init__", variable)
    make_window(kind, ui, tmp_path).show()
    on_ui(ui, lambda root: None)
    assert masters and set(masters) == {"Toplevel"}             # §4.1, §11.26(e)


@pytest.mark.parametrize("board,dialog", [("", "showerror"), ("COM5", "askokcancel")])
def test_flash_messagebox_parent_is_the_toplevel(ui, spy, no_ports, flash_calls, monkeypatch,
                                                 tmp_path, board, dialog):
    from tools.bridge import flash_ui
    parents = []
    monkeypatch.setattr(flash_ui.messagebox, dialog,
                        lambda *a, **k: parents.append(k["parent"].winfo_class()) and False)
    window = make_window("flash", ui, tmp_path, board=board)
    window.show()
    press(ui, "Flash")
    assert parents == ["Toplevel"] and flash_calls == []        # §4.1, §11.26(e)


def run_queued_wifi(q):
    fake_root = SimpleNamespace(after_idle=lambda *a: None, after=lambda *a: None,
                                winfo_exists=lambda: True)
    try:
        q.queued.pop()(fake_root)
    except tk.TclError:
        pass                        # whether _open swallows here is not what (f) asks


def test_flash_wifi_showinfo_raising_sets_closed_and_allows_next_show(monkeypatch, tmp_path):
    from tools.bridge import flash_ui

    def boom(*a, **k):
        raise tk.TclError("dialog failed")

    monkeypatch.setattr(flash_ui.messagebox, "showinfo", boom)
    q = QueueUi()
    window = make_window("flash", q, tmp_path, board_mode="wifi")
    window.show()
    run_queued_wifi(q)
    assert window.closed.is_set()                               # §11.26(f)
    assert window.show() is True and len(q.queued) == 1


@pytest.mark.parametrize("kind", ["settings", "flash"])
def test_stored_after_ids_do_not_grow(ui, spy, no_ports, flash_calls, monkeypatch, tmp_path, kind):
    after, cancel = tk.Misc.after, tk.Misc.after_cancel
    scheduled, one_shot, cancelled, closing = [], [], set(), []

    def fast_after(self, ms, func=None, *args):
        ident = after(self, 1 if isinstance(ms, int) else ms, func, *args)
        if ms == 150:
            one_shot.append(ident)
        scheduled.append(1)
        return ident

    def record_cancel(self, ident):
        if closing and ident:
            cancelled.add(str(ident))
        return cancel(self, ident)

    monkeypatch.setattr(tk.Misc, "after", fast_after)
    monkeypatch.setattr(tk.Misc, "after_cancel", record_cancel)
    window = make_window(kind, ui, tmp_path)
    window.show(port="COM5") if kind == "flash" else window.show()
    assert wait_for(lambda: len(scheduled) > 200)               # many poll cycles
    if kind == "flash":
        assert wait_for(lambda: window.result is True)
    closing.append(1)
    on_ui(ui, lambda root: tops(root)[0].destroy())
    pollers = 2 if kind == "settings" else 1
    assert 1 <= len(cancelled) <= pollers + 1, len(cancelled)   # §11.22, §11.26(g)
    assert not cancelled & {str(i) for i in one_shot}           # fired one-shot forgot its id


@pytest.mark.parametrize("kind", ["settings", "flash"])
@pytest.mark.parametrize("broken", ["Toplevel", "Button"])
def test_open_failure_cleans_up_and_next_show_works(ui, spy, no_ports, monkeypatch, tmp_path,
                                                    kind, broken):
    from tools.bridge import flash_ui, settings_ui
    module = flash_ui if kind == "flash" else settings_ui
    errors = []
    on_ui(ui, lambda root: setattr(root, "report_callback_exception",
                                   lambda *a: errors.append(str(a[1]))))
    window = make_window(kind, ui, tmp_path)

    def boom(*a, **k):
        raise tk.TclError("cannot create")

    with monkeypatch.context() as m:
        m.setattr(module.tk if broken == "Toplevel" else module.ttk, broken, boom)
        window.show()
        on_ui(ui, lambda root: None)
    assert titles(ui) == []                                     # partial window destroyed
    assert window._win is None and errors == []                 # §11.25
    if kind == "flash":
        assert window.closed.is_set() and not window._dialog_open            # §11.26(h)
    assert window.show() is True
    assert len(titles(ui)) == 1


class HeldUi:
    """Keeps the queued fn so config can change between show() and _open()."""

    def __init__(self):
        self.queued = []

    def call(self, fn):
        self.queued.append(fn)
        return True


@pytest.mark.parametrize("fail", [False, True])
def test_flash_dialog_flag_is_not_stuck_when_mode_changes(ui, spy, no_ports, monkeypatch,
                                                          tmp_path, fail):
    held, bridge = HeldUi(), SilentBridge()
    window = make_window("flash", held, tmp_path)
    window.bridge = bridge
    bridge.config["board_mode"] = "wifi"
    window.show()                                               # flag set on the caller thread
    bridge.config["board_mode"] = "usb"                         # changed before _open runs
    with monkeypatch.context() as m:
        if fail:
            def boom(*a, **k):
                raise tk.TclError("cannot create")
            m.setattr(tk, "Toplevel", boom)
        fn = held.queued.pop()
        on_ui(ui, fn)
    assert not window._dialog_open                              # §11.23, §11.26(i)
    on_ui(ui, lambda root: [w.destroy() for w in tops(root)] and None)
    bridge.config["board_mode"] = "wifi"
    assert window.show() is True and len(held.queued) == 1


@pytest.mark.parametrize("mode", ["usb", "wifi"])
def test_bridgeui_never_waits_for_the_flash_window_lock(ui, spy, no_ports, monkeypatch, tmp_path,
                                                        mode):
    from tools.bridge import flash_ui
    monkeypatch.setattr(flash_ui.messagebox, "showinfo", lambda *a, **k: None)
    window = make_window("flash", ui, tmp_path, board_mode=mode)
    done, errors = threading.Event(), []

    def open_and_close(root):
        try:
            window._open(root, None, None)
            for w in tops(root):
                w.destroy()
        except BaseException:
            errors.append(traceback.format_exc())     # a failure is not the same as blocking
        finally:
            done.set()

    window._lock.acquire()
    try:
        ui.call(open_and_close)
        finished = done.wait(3)
    finally:
        window._lock.release()
    assert finished, "BridgeUI blocked on FlashWindow._lock"    # §11.24
    assert errors == []


def test_bridgeui_never_waits_for_the_uithread_lock(ui):
    go, done = threading.Event(), threading.Event()
    assert ui.call(lambda root: go.wait(5))
    assert ui.call(lambda root: done.set())
    ui._lock.acquire()
    try:
        go.set()
        finished = done.wait(3)
    finally:
        ui._lock.release()
    assert finished, "BridgeUI blocked on UiThread._lock"       # §11.24
