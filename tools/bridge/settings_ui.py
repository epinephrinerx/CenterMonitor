import threading
import sys
import tkinter as tk
from tkinter import messagebox, ttk

from serial.tools import list_ports

from . import autostart


class SettingsWindow:
    def __init__(self, initial, on_save):
        """initial: dict or a zero-argument callable returning the current config."""
        self._initial = initial
        self.on_save = on_save
        self._lock = threading.Lock()
        self._thread = None
        self._ready = threading.Event()
        self._raise_requested = threading.Event()

    def _current(self):
        return dict(self._initial() if callable(self._initial) else self._initial)

    def show(self):
        with self._lock:
            if self._thread and self._thread.is_alive():
                # The UI thread polls this flag; no tk calls from other threads.
                self._raise_requested.set()
                return
            self._ready.clear()
            self._raise_requested.clear()
            self._thread = threading.Thread(target=self._run, name="BridgeSettings", daemon=True)
            self._thread.start()

    def _run(self):
        try:
            self._build_and_loop()
        except tk.TclError:
            pass
        finally:
            self._ready.set()

    def _build_and_loop(self):
        initial = self._current()
        root = tk.Tk()
        root.title("CenterMonitor bridge settings")
        root.resizable(False, False)

        def poll_raise():
            if self._raise_requested.is_set():
                self._raise_requested.clear()
                root.deiconify()
                root.lift()
                root.focus_force()
            root.after(200, poll_raise)

        fields = {}
        for row, (key, label) in enumerate((("board", "Board"), ("sys", "System"), ("ai", "AI"))):
            ttk.Label(root, text=label).grid(row=row, column=0, padx=10, pady=6, sticky="w")
            box = ttk.Combobox(root, width=42)
            box.grid(row=row, column=1, padx=10, pady=6)
            box.set(initial.get(key, ""))
            fields[key] = box

        auto_value = tk.BooleanVar(master=root, value=autostart.is_enabled() if getattr(sys, "frozen", False)
                                   else bool(initial.get("autostart", True)))
        ttk.Checkbutton(root, text="Start with Windows", variable=auto_value).grid(
            row=3, column=0, columnspan=2, padx=10, sticky="w")

        error = tk.StringVar(master=root)
        ttk.Label(root, textvariable=error, foreground="red", wraplength=380).grid(
            row=4, column=0, columnspan=2, padx=10, sticky="w")

        def refresh():
            ports = [f"{p.device} — {p.description}" for p in list_ports.comports()]
            fields["board"]["values"] = ports
            for key in ("sys", "ai"):
                fields[key]["values"] = [""] + ports  # blank = side disabled

        def save():
            values = {k: box.get().split()[0] if box.get().strip() else "" for k, box in fields.items()}
            values["autostart"] = auto_value.get()
            if not values["board"]:
                error.set("Board port cannot be blank.")
                return
            used = [values[k].casefold() for k in ("board", "sys", "ai") if values[k]]
            if len(used) != len(set(used)):
                error.set("Each configured port must be different.")
                return
            try:
                self.on_save(values)
            except Exception as exc:
                error.set(str(exc))
                return
            root.destroy()

        ttk.Button(root, text="Refresh ports", command=refresh).grid(row=5, column=0, padx=10, pady=10)
        actions = ttk.Frame(root)
        actions.grid(row=5, column=1, padx=10, pady=10, sticky="e")
        ttk.Button(actions, text="Save", command=save).pack(side="left", padx=4)
        ttk.Button(actions, text="Cancel", command=root.destroy).pack(side="left", padx=4)
        root.protocol("WM_DELETE_WINDOW", root.destroy)
        refresh()
        self._ready.set()
        poll_raise()
        root.mainloop()
