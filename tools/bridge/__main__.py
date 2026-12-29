import argparse
import ctypes
import os
import sys
import threading
import time
from pathlib import Path

from . import autostart, config
from .core import Bridge, overall_color
from .shutdown import arm_quit_watchdog, quitting

_MUTEX = None
_MUTEX_LOCK = threading.Lock()


def _parser():
    parser = argparse.ArgumentParser(description="CenterMonitor serial bridge")
    parser.add_argument("--board")
    parser.add_argument("--sys")
    parser.add_argument("--ai")
    parser.add_argument("--no-tray", action="store_true", help="run in console mode")
    parser.add_argument("--flash", action="store_true")
    parser.add_argument("--port")
    parser.add_argument("--firmware")
    parser.add_argument("--autostart", action="store_true", help="started by Windows at login")
    parser.add_argument("--set-autostart", choices=("on", "off"))
    parser.add_argument("--esptool-worker", action="store_true", help=argparse.SUPPRESS)
    return parser


def _describe(status):
    return (f"Bridge {'running' if status['running'] else 'stopped'} · "
            f"Board {'connected' if status['board_connected'] else 'disconnected'} · "
            f"System {status['sys']['lines_in']} lines · AI {status['ai']['lines_in']} lines")


def _validate(parser, cfg):
    if not cfg.get("board", "").strip():
        parser.error("board port cannot be blank")
    if cfg["board"].strip().casefold() == "auto":
        cfg["board"] = "auto"
    names = ("board", "sys", "ai") if cfg.get("host_mode") == "serial" else ("board",)
    used = [cfg.get(k, "").strip().casefold() for k in names
            if cfg.get(k, "").strip() and not (k == "board" and cfg["board"] == "auto")]
    if len(used) != len(set(used)):
        parser.error("board, sys and ai ports must all be different")


def _tray_running():
    if os.name != "nt":
        return False
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.OpenMutexW.argtypes = (ctypes.c_uint32, ctypes.c_int, ctypes.c_wchar_p)
    kernel.OpenMutexW.restype = ctypes.c_void_p
    kernel.CloseHandle.argtypes = (ctypes.c_void_p,)
    handle = kernel.OpenMutexW(0x00100000, False, "CenterMonitorBridgeMutex")
    if not handle:
        return False
    kernel.CloseHandle(handle)
    return True


_SHOW_EVENT = "CenterMonitorBridgeShowSettings"


def _kernel32():
    return ctypes.WinDLL("kernel32", use_last_error=True) if os.name == "nt" else None


def _create_show_event():
    kernel = _kernel32()
    if kernel is None:
        return None
    kernel.CreateEventW.argtypes = (ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_wchar_p)
    kernel.CreateEventW.restype = ctypes.c_void_p
    kernel.CloseHandle.argtypes = (ctypes.c_void_p,)
    kernel.CloseHandle.restype = ctypes.c_int
    return kernel.CreateEventW(None, False, False, _SHOW_EVENT) or None


def _signal_show_event(timeout=1.0):
    kernel = _kernel32()
    if kernel is None:
        return False
    kernel.OpenEventW.argtypes = (ctypes.c_uint32, ctypes.c_int, ctypes.c_wchar_p)
    kernel.OpenEventW.restype = ctypes.c_void_p
    kernel.SetEvent.argtypes = (ctypes.c_void_p,)
    kernel.SetEvent.restype = ctypes.c_int
    kernel.CloseHandle.argtypes = (ctypes.c_void_p,)
    kernel.CloseHandle.restype = ctypes.c_int
    deadline = time.monotonic() + timeout
    handle = None
    while time.monotonic() <= deadline:
        handle = kernel.OpenEventW(0x0002, False, _SHOW_EVENT)
        if handle:
            break
        time.sleep(min(0.05, max(0, deadline - time.monotonic())))
    if not handle:
        return False
    try:
        return bool(kernel.SetEvent(handle))
    finally:
        kernel.CloseHandle(handle)


def _start_show_watcher(handle, on_signal):
    kernel = _kernel32()
    stop = threading.Event()
    kernel.WaitForSingleObject.argtypes = (ctypes.c_void_p, ctypes.c_uint32)
    kernel.WaitForSingleObject.restype = ctypes.c_uint32
    kernel.SetEvent.argtypes = (ctypes.c_void_p,)
    kernel.SetEvent.restype = ctypes.c_int
    kernel.CloseHandle.argtypes = (ctypes.c_void_p,)
    kernel.CloseHandle.restype = ctypes.c_int
    done = threading.Event()

    def watch():
        try:
            while not stop.is_set():
                result = kernel.WaitForSingleObject(handle, 500)
                if stop.is_set():
                    return
                if result == 0:
                    on_signal()
                elif result != 0x102:
                    return
        finally:
            done.set()

    thread = threading.Thread(target=watch, name="SettingsSignal", daemon=True)
    thread.start()
    closed = [False]

    def stop_fn():
        if closed[0]:
            return
        stop.set()
        kernel.SetEvent(handle)
        thread.join(0.5)
        if not thread.is_alive():
            kernel.CloseHandle(handle)
            closed[0] = True

    return thread, stop_fn


def _acquire_mutex():
    global _MUTEX
    if os.name != "nt":
        return True
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.CreateMutexW.argtypes = (ctypes.c_void_p, ctypes.c_int, ctypes.c_wchar_p)
    kernel.CreateMutexW.restype = ctypes.c_void_p
    with _MUTEX_LOCK:
        _MUTEX = kernel.CreateMutexW(None, False, "CenterMonitorBridgeMutex")
        return bool(_MUTEX and ctypes.get_last_error() != 183)


def _release_mutex():
    global _MUTEX
    with _MUTEX_LOCK:    # the main thread and the quit watchdog may both release
        handle, _MUTEX = _MUTEX, None
    if handle:
        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel.CloseHandle.argtypes = (ctypes.c_void_p,)
        kernel.CloseHandle(handle)


def _force_exit():
    """Clean-up overran QUIT_DEADLINE_S: free the mutex and end the process."""
    _release_mutex()
    os._exit(0)


def _firmware_dir():
    if getattr(sys, "frozen", False):
        return Path(sys.executable).parent / "firmware"
    return Path(__file__).resolve().parents[2] / "dist" / "firmware"


def _worker_output():
    # Windowed PyInstaller sets sys.stdout/stderr to None. The worker still has
    # the pipe handles inherited from Popen and must expose them to esptool.
    if os.name != "nt" or sys.stdout is not None:
        return
    import msvcrt
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.GetStdHandle.argtypes = (ctypes.c_uint32,)
    kernel.GetStdHandle.restype = ctypes.c_void_p
    handle = kernel.GetStdHandle(-11 & 0xFFFFFFFF)
    if handle and handle != ctypes.c_void_p(-1).value:
        fd = msvcrt.open_osfhandle(handle, os.O_WRONLY | os.O_BINARY)
        sys.stdout = os.fdopen(fd, "w", encoding="utf-8", errors="replace", buffering=1)
        sys.stderr = sys.stdout


def _flash_mode(args):
    from .flash_ui import FlashWindow
    if _tray_running():
        import tkinter as tk
        from tkinter import messagebox
        root = tk.Tk()
        root.withdraw()
        messagebox.showwarning("CenterMonitor Bridge",
                               "Another bridge is running. Use its tray menu or close it first.")
        root.destroy()
        return 1
    from .ui_thread import UiThread
    ui = UiThread()
    ui.start()
    window = FlashWindow(None, config.load(), _firmware_dir(), ui=ui)
    try:
        if not window.show(args.port, args.firmware):
            return 1
        while not window.closed.is_set() and ui.thread is not None and ui.thread.is_alive():
            window.closed.wait(0.5)
        return 0 if window.result is True else 1
    finally:
        ui.stop()


def main(argv=None):
    raw_args = list(sys.argv[1:] if argv is None else argv)
    if raw_args and raw_args[0] == "--esptool-worker":
        _worker_output()
        # Forward esptool flags unchanged; the bridge parser does not own them.
        from esptool import main as esptool_main
        try:
            esptool_main(raw_args[1:])
            return 0
        except SystemExit as exc:
            return exc.code
        except BaseException as exc:
            print(str(exc), file=sys.stderr, flush=True)
            return 1
    parser = _parser()
    args = parser.parse_args(raw_args)
    if args.set_autostart is not None:
        return 0 if autostart.set_enabled(args.set_autostart == "on", sys.executable) else 1
    if args.flash:
        return _flash_mode(args)
    file_cfg = config.load()
    cfg = dict(file_cfg)  # CLI overrides apply to this run only; never saved implicitly
    for key in ("board", "sys", "ai"):
        value = getattr(args, key)
        if value is not None:
            cfg[key] = value
    if cfg != file_cfg:
        _validate(parser, cfg)
    if not args.no_tray and not _acquire_mutex():
        _release_mutex()
        return 1 if args.autostart else (0 if _signal_show_event() else 1)
    show_event = _create_show_event() if not args.no_tray else None
    bridge = Bridge(cfg)
    bridge.start()
    if args.no_tray:
        try:
            while True:
                print(_describe(bridge.status()), flush=True)
                time.sleep(10)
        except KeyboardInterrupt:
            bridge.stop()
        return
    from .flash_ui import FlashWindow
    from .settings_ui import SettingsWindow
    from .tray import run_tray
    from .ui_thread import UiThread
    from .updater import CHECKSUM_MESSAGE, UpdateChecker, flash_mutex_active
    current = config.load()

    def save_settings(values):
        updated = dict(config.load())
        updated.update(values)
        bridge.reconfigure(updated)
        config.save(updated)
        autostart.set_enabled(updated["autostart"], sys.executable)

    ui = UiThread()
    ui.start()
    title = "CenterMonitor Bridge"
    quit_event = threading.Event()
    report_lock = threading.Lock()
    reported = [None]
    manual = threading.Lock()    # held until the manual check's dialog closes

    def show_download_error(root, error):
        from tkinter import messagebox
        if error.kind == "flash_active":
            messagebox.showwarning(title, error.message, parent=root)
            return
        message = CHECKSUM_MESSAGE if error.kind == "checksum" else error.message
        messagebox.showerror(title, "Update failed: " + message, parent=root)

    def on_change():
        error = checker.state()["download_error"]
        with report_lock:
            if error is None or error is reported[0]:
                return
            reported[0] = error
        if error.kind != "cancelled":
            # after(): the dialog must not hold up the BridgeUI queue.
            ui.call(lambda root: root.after(0, lambda: show_download_error(root, error)))

    def show_check_result(root, result):
        from tkinter import messagebox
        try:
            installed = checker.state()["current"]
            if result.status == "available":
                if messagebox.askyesno(title, f"Version {result.release.version} is available "
                                              f"(installed {installed}). Download and install now?",
                                       parent=root):
                    checker.download_and_install()
            elif result.status == "latest":
                messagebox.showinfo(title, f"CenterMonitor Bridge {installed} is the latest version.",
                                    parent=root)
            else:
                messagebox.showwarning(title, f"Could not check for updates: {result.error.message}",
                                       parent=root)
        finally:
            manual.release()

    def check_worker():
        queued = False
        try:
            result = checker.check_now()
            queued = ui.call(lambda root: root.after(0, lambda: show_check_result(root, result)))
        finally:
            if not queued:
                manual.release()

    def on_check():
        if manual.acquire(blocking=False):
            threading.Thread(target=check_worker, name="UpdateManual", daemon=True).start()

    watchdogs = []

    def quit_bridge():
        watchdogs.append(arm_quit_watchdog(_force_exit))
        bridge.stop()

    def can_quit():
        quitting.set()    # first: a flash starting right now must see it
        if flash_mutex_active():
            quitting.clear()
            return False
        return True

    def quit_refused():
        from tkinter import messagebox
        ui.call(lambda root: root.after(0, lambda: messagebox.showwarning(
            title, "Firmware flashing is in progress. Quit after it finishes.", parent=root)))

    checker = UpdateChecker(config.load, on_change=on_change, on_installed=quit_event.set)
    settings = SettingsWindow(config.load, save_settings, bridge, ui=ui, updater=checker)
    flash_window = FlashWindow(bridge, current, _firmware_dir(), ui=ui)
    stop_watcher = None
    if show_event:
        _, stop_watcher = _start_show_watcher(show_event, settings.show)
    try:
        checker.start()
        if not args.autostart:
            settings.show()
        run_tray(bridge, settings.show, quit_bridge, flash_window.show, updater=checker,
                 on_check=on_check, on_update=lambda: checker.download_and_install(), quit_event=quit_event,
                 can_quit=can_quit, on_quit_refused=quit_refused)
    finally:
        if stop_watcher:
            stop_watcher()
        checker.stop(timeout=0.8)
        ui.stop(timeout=1.0)
        bridge.stop()
        _release_mutex()
        for cancel in watchdogs:
            cancel()


if __name__ == "__main__":
    raise SystemExit(main())
