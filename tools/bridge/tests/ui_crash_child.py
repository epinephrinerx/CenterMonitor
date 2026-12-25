"""Child process for the R-CM-012 crash regression (PHASE9 §8.1, §11.13). Real Tk, no real COM.

Run with sys.executable by test_phase9_ui.py. Exit 0 = survived, 77 = no usable Tk (skip).
"""
import gc
import sys
import threading
import time
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parents[3]))

ROUNDS = 6


def main():
    from tools.bridge import config, flash_ui, settings_ui
    from tools.bridge.ui_thread import UiThread

    ports = SimpleNamespace(comports=lambda *a, **k: [])
    settings_ui.list_ports = ports
    flash_ui.list_ports = ports

    ui = UiThread()
    ui.start()
    if not ui.call(lambda root: None):
        return 77

    cfg = {**config.DEFAULTS, "board": "COM5"}
    windows = [
        settings_ui.SettingsWindow(dict(cfg), lambda values: None, bridge=None, ui=ui),
        flash_ui.FlashWindow(None, dict(cfg), Path(__file__).parent, ui=ui),
    ]
    opened = []

    def run_on_ui(fn):
        done = threading.Event()

        def wrapped(root):
            try:
                fn(root)
            finally:
                done.set()

        assert ui.call(wrapped) is True
        assert done.wait(10), "BridgeUI did not run the function"

    def count(root):
        if any(w.winfo_class() == "Toplevel" and w.winfo_exists() for w in root.winfo_children()):
            opened.append(1)

    def garbage():
        for _ in range(2000):
            a, b = [], []
            a.append(b)
            b.append(a)
        gc.collect()

    for i in range(ROUNDS):
        assert windows[i % 2].show() is True
        run_on_ui(count)
        time.sleep(0.15)                      # let the window's after() polls run
        garbage()
        run_on_ui(lambda root: [w.destroy() for w in root.winfo_children()])
        garbage()

    # last round: stop() while both windows are open
    for window in windows:
        assert window.show() is True
    run_on_ui(count)
    ui.stop()
    garbage()
    del windows, window
    garbage()
    print(f"OPENED {len(opened)}", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
