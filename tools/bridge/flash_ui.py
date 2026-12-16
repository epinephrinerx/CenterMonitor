"""Flash firmware window. All tkinter operations stay on its owning thread."""
import threading
import queue
import ctypes
import os
import tkinter as tk
from tkinter import filedialog, messagebox, ttk
from pathlib import Path

from serial.tools import list_ports

from . import flash


def _flash_marker():
    """Let setup distinguish an active flash from an idle tray process."""
    if os.name != "nt":
        return None
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.CreateMutexW.argtypes = (ctypes.c_void_p, ctypes.c_int, ctypes.c_wchar_p)
    kernel.CreateMutexW.restype = ctypes.c_void_p
    kernel.CloseHandle.argtypes = (ctypes.c_void_p,)
    handle = kernel.CreateMutexW(None, False, "CenterMonitorFlashMutex")
    if not handle:
        raise flash.FlashError("Cannot mark firmware flash as active")
    if ctypes.get_last_error() == 183:
        kernel.CloseHandle(handle)
        raise flash.FlashError("Another firmware flash is in progress")
    return kernel, handle


class FlashWindow:
    def __init__(self, bridge, config, firmware_dir):
        self.bridge = bridge
        self.config = config
        self.firmware_dir = Path(firmware_dir)
        self._lock = threading.Lock()
        self._thread = None
        self._raise = threading.Event()
        self.result = None

    def show(self, port=None, firmware=None):
        with self._lock:
            if self._thread and self._thread.is_alive():
                self._raise.set()
                return
            self.result = None
            self._raise.clear()
            self._thread = threading.Thread(target=self._run, args=(port, firmware),
                                            name="BridgeFlash", daemon=True)
            self._thread.start()

    def _run(self, port, firmware):
        root = tk.Tk()
        current = self.bridge.config if self.bridge else self.config
        if current.get("board_mode") == "wifi":
            root.withdraw()
            try:
                messagebox.showinfo("Flash firmware", "USB only", parent=root)
            finally:
                root.destroy()
            return
        root.title("Flash CenterMonitor firmware")
        state = {"running": False, "close_when_done": False}
        events = queue.Queue()
        port_value = tk.StringVar(master=root, value=port or current.get("board", "COM5"))
        firmware_value = tk.StringVar(master=root, value=str(firmware or self.firmware_dir))
        result = tk.StringVar(master=root, value="Ready")
        ttk.Label(root, text="Board port").pack(anchor="w", padx=10, pady=(10, 0))
        ports = ttk.Combobox(root, textvariable=port_value, width=58)
        ports.pack(fill="x", padx=10)

        def refresh():
            ports["values"] = [f"{item.device} — {item.description}" for item in list_ports.comports()]

        refresh_button = ttk.Button(root, text="Refresh", command=refresh)
        refresh_button.pack(anchor="e", padx=10, pady=4)
        ttk.Label(root, text="Firmware folder or .bin file").pack(anchor="w", padx=10)
        path_row = ttk.Frame(root)
        path_row.pack(fill="x", padx=10)
        path_entry = ttk.Entry(path_row, textvariable=firmware_value)
        path_entry.pack(side="left", fill="x", expand=True)

        def browse():
            selected = filedialog.askopenfilename(parent=root, filetypes=[("Firmware image", "*.bin")])
            if selected:
                firmware_value.set(selected)

        browse_button = ttk.Button(path_row, text="Browse .bin…", command=browse)
        browse_button.pack(side="left", padx=5)
        ttk.Label(root, text="Close SystemMonitor/AIMonitor serial apps using the board port",
                  wraplength=520).pack(fill="x", padx=10, pady=4)
        # Reserve two rows for a full line plus theme padding. Only the log takes extra height.
        log = tk.Text(root, width=1, height=2, state="disabled")
        log.pack(fill="both", expand=True, padx=10, pady=8)
        ttk.Label(root, textvariable=result, width=1).pack(fill="x", padx=10)
        actions = ttk.Frame(root)
        actions.pack(fill="x", padx=10, pady=8)
        flash_button = ttk.Button(actions, text="Flash")
        flash_button.pack(side="right")
        controls = (ports, path_entry, refresh_button, browse_button, flash_button)

        def append(text):
            log.configure(state="normal")
            log.insert("end", text + "\n")
            log.see("end")
            log.configure(state="disabled")

        def poll_events():
            if self._raise.is_set():
                self._raise.clear()
                root.deiconify()
                root.lift()
                root.focus_force()
            try:
                while True:
                    action, value = events.get_nowait()
                    if action == "line":
                        append(value)
                    else:
                        finish(value[0], value[1])
                        if state["close_when_done"]:
                            return
            except queue.Empty:
                pass
            if root.winfo_exists():
                root.after(50, poll_events)

        def finish(ok, error=None):
            state["running"] = False
            self.result = bool(ok)
            for control in controls:
                control.configure(state="normal")
            # Keep the status on one line. The log contains the full error.
            detail = " ".join(error.splitlines()) if error else ""
            result.set("✓ Flash succeeded" if ok else f"✗ Flash failed{': ' + detail if detail else ''}")
            if state["close_when_done"]:
                root.destroy()

        def worker(selected_port, selected_path):
            paused = False
            ok = False
            error = None
            marker = None
            try:
                marker = _flash_marker()
                if self.bridge and selected_port.casefold() == str(self.bridge.config.get("board", "")).casefold():
                    paused = True
                    self.bridge.pause_board(selected_port)
                manifest = flash.load_manifest(selected_path)
                args = flash.esptool_args(manifest, Path(selected_path) if Path(selected_path).is_dir()
                                          else Path(selected_path).parent, selected_port)
                ok = flash.run_flash(args, lambda line: events.put(("line", line)))
            except Exception as exc:
                error = str(exc)
                events.put(("line", error))
            finally:
                try:
                    if paused:
                        self.bridge.resume_board()
                except Exception as exc:
                    ok, error = False, str(exc)
                finally:
                    if marker:
                        marker[0].CloseHandle(marker[1])
                    events.put(("done", (ok, error)))

        def start(automatic=False):
            if state["running"]:
                return
            selected_port = port_value.get().split()[0] if port_value.get().strip() else ""
            selected_path = firmware_value.get().strip()
            if not selected_port:
                messagebox.showerror("Flash", "Choose a board port.", parent=root)
                return
            if not automatic and not messagebox.askokcancel("Before flashing",
                    "Close SystemMonitor/AIMonitor serial apps using the board port", parent=root):
                return
            state["running"] = True
            for control in controls:
                control.configure(state="disabled")
            result.set("Flashing…")
            threading.Thread(target=worker, args=(selected_port, selected_path), daemon=True).start()

        def close():
            if state["running"]:
                if messagebox.askyesno("Flash in progress",
                        "Close after the current flash finishes? The board will be resumed first.", parent=root):
                    state["close_when_done"] = True
                return
            root.destroy()

        flash_button.configure(command=start)
        ttk.Button(actions, text="Close", command=close).pack(side="left")
        root.update_idletasks()
        min_width = max(560, actions.winfo_reqwidth() + 20, path_row.winfo_reqwidth() + 20)
        min_height = root.winfo_reqheight()
        root.minsize(min_width, min_height)
        root.geometry(f"{min_width}x{max(430, min_height + 100)}")
        root.protocol("WM_DELETE_WINDOW", close)
        refresh()
        poll_events()
        if port:
            root.after(150, lambda: start(automatic=True))
        root.mainloop()
