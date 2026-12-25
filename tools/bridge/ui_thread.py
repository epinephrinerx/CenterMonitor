"""Own the process-wide Tk interpreter on one dedicated thread."""
import gc
import queue
import threading
import tkinter as tk


class UiThread:
    def __init__(self):
        self._lock = threading.Lock()
        self._queue = queue.Queue()
        self._thread = None
        self._ready = threading.Event()
        self._stopped = False
        self._failed = False

    @property
    def thread(self):
        return self._thread

    def start(self):
        with self._lock:
            if self._thread is not None or self._stopped:
                return
            self._thread = threading.Thread(target=self._run, name="BridgeUI", daemon=True)
            self._thread.start()
        if not self._ready.wait(5):
            with self._lock:
                self._failed = True

    def call(self, fn):
        if threading.current_thread() is self._thread:
            if self._stopped or self._failed or not self._ready.is_set():
                return False
            self._queue.put(fn)
            return True
        with self._lock:
            if self._thread is None or self._stopped or self._failed or not self._ready.is_set():
                return False
            self._queue.put(fn)
            return True

    def _run(self):
        root = None
        try:
            root = tk.Tk()
            root.withdraw()
            root.report_callback_exception = lambda *args: None

            def poll():
                while True:
                    stopping = self._stopped
                    if stopping:
                        while True:
                            try:
                                self._queue.get_nowait()
                            except queue.Empty:
                                break
                        break
                    try:
                        fn = self._queue.get_nowait()
                    except queue.Empty:
                        break
                    try:
                        fn(root)
                    except Exception:
                        pass
                stopping = self._stopped
                if stopping:
                    while True:
                        try:
                            self._queue.get_nowait()
                        except queue.Empty:
                            break
                    for window in root.winfo_children():
                        window.destroy()
                    root.destroy()
                    return
                root.after(50, poll)

            root.after(50, poll)
            self._ready.set()
            root.mainloop()
        except Exception:
            self._failed = True
        finally:
            self._ready.set()
            while True:
                try:
                    self._queue.get_nowait()
                except queue.Empty:
                    break
            if root is not None:
                try:
                    root.destroy()
                except Exception:
                    pass
                root = None
            gc.collect()

    def stop(self, timeout=2.0):
        if threading.current_thread() is self._thread:
            if self._thread is None or self._stopped:
                return
            self._stopped = True
            return
        with self._lock:
            if self._thread is None or self._stopped:
                return
            self._stopped = True
            thread = self._thread
        if thread is not threading.current_thread():
            thread.join(timeout)
