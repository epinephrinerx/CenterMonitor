"""Flash firmware window. All tkinter operations stay on its owning thread."""
import threading
import queue
import ctypes
import os
import tkinter as tk
from tkinter import filedialog, messagebox, ttk
from pathlib import Path

import serial
from serial.tools import list_ports

from . import flash, shutdown
from .detect import find_board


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
    def __init__(self, bridge, config, firmware_dir, ui=None):
        self.bridge = bridge
        self.config = config
        self.firmware_dir = Path(firmware_dir)
        self.ui = ui
        self._lock = threading.Lock()
        self._win = None
        self._after_ids = set()
        self._scan_cancel = None
        self._dialog_open = False
        self.result = None
        self.closed = threading.Event()
        self.closed.set()

    def show(self, port=None, firmware=None):
        with self._lock:
            current = self.bridge.config if self.bridge else self.config
            if current.get("board_mode") == "wifi":
                if self._dialog_open:
                    return True
                self._dialog_open = True
            if self._win is None:
                self.closed.clear()
        accepted = bool(self.ui and self.ui.call(lambda root: self._open(root, port, firmware)))
        if not accepted:
            self._dialog_open = False
            self.closed.set()
        return accepted

    def _after(self, win, delay, callback):
        holder = {}
        def run():
            self._after_ids.discard(holder.get("id"))
            callback()
        after_id = win.after(delay, run)
        holder["id"] = after_id
        self._after_ids.add(after_id)
        return after_id

    def _open(self, root, port, firmware):
        win = None
        try:
            current = self.bridge.config if self.bridge else self.config
            if current.get("board_mode") == "wifi":
                messagebox.showinfo("Flash firmware", "USB only", parent=root)
                self.closed.set()
                return
            if self._exists():
                self._win.deiconify(); self._win.lift(); self._win.focus_force()
                return
            win = tk.Toplevel(root)
            self._win = win
            self.result = None
            win.bind("<Destroy>", lambda event: self._cleanup(root, win)
                     if event.widget is win else None, add="+")
            self._build(root, win, current, port, firmware)
        except Exception:
            if win is not None:
                try: win.destroy()
                except tk.TclError: pass
            self._win = None
            self.closed.set()
        finally:
            self._dialog_open = False

    def _exists(self):
        try:
            return self._win is not None and bool(self._win.winfo_exists())
        except tk.TclError:
            return False

    def _cleanup(self, root, win):
        if self._win is not win:
            return
        for after_id in self._after_ids:
            try: win.after_cancel(after_id)
            except tk.TclError: pass
        self._after_ids.clear()
        if self._scan_cancel is not None:
            self._scan_cancel.set()
        self._win = None
        self._scan_cancel = None
        self.closed.set()
        root.after_idle(__import__("gc").collect)

    def _build(self, root, win, current, port, firmware):
        win.title("Flash CenterMonitor firmware")
        state = {"running": False, "scanning": False, "close_when_done": False}
        events = queue.Queue()
        scan_cancel = threading.Event()
        self._scan_cancel = scan_cancel
        is_auto_cfg = str(current.get("board", "")).strip().casefold() == "auto"
        port_arg_auto = port is not None and str(port).strip().casefold() == "auto"
        need_scan = self.bridge is None and (port_arg_auto or (port is None and is_auto_cfg))
        if port is not None and not port_arg_auto:
            initial_port = port
            initial_result = "Ready"
        elif need_scan:
            initial_port = ""
            initial_result = "Searching for board…"
        elif is_auto_cfg:
            detected = self.bridge.status().get("board_port") if self.bridge else None
            initial_port = detected or ""
            initial_result = "Ready" if detected else "Board not detected — choose a port"
        else:
            initial_port = current.get("board", "COM5")
            initial_result = "Ready"
        port_value = tk.StringVar(master=win, value=initial_port)
        firmware_value = tk.StringVar(master=win, value=str(firmware or self.firmware_dir))
        result = tk.StringVar(master=win, value=initial_result)
        ttk.Label(win, text="Board port").pack(anchor="w", padx=10, pady=(10, 0))
        ports = ttk.Combobox(win, textvariable=port_value, width=58)
        ports.pack(fill="x", padx=10)

        def refresh():
            ports["values"] = [f"{item.device} — {item.description}" for item in list_ports.comports()]

        refresh_button = ttk.Button(win, text="Refresh", command=refresh)
        refresh_button.pack(anchor="e", padx=10, pady=4)
        ttk.Label(win, text="Firmware folder or .bin file").pack(anchor="w", padx=10)
        path_row = ttk.Frame(win)
        path_row.pack(fill="x", padx=10)
        path_entry = ttk.Entry(path_row, textvariable=firmware_value)
        path_entry.pack(side="left", fill="x", expand=True)

        def browse():
            selected = filedialog.askopenfilename(parent=win, filetypes=[("Firmware image", "*.bin")])
            if selected:
                firmware_value.set(selected)

        browse_button = ttk.Button(path_row, text="Browse .bin…", command=browse)
        browse_button.pack(side="left", padx=5)
        ttk.Label(win, text="Close SystemMonitor/AIMonitor serial apps using the board port",
                  wraplength=520).pack(fill="x", padx=10, pady=4)
        # Reserve two rows for a full line plus theme padding. Only the log takes extra height.
        log = tk.Text(win, width=1, height=2, state="disabled")
        log.pack(fill="both", expand=True, padx=10, pady=8)
        ttk.Label(win, textvariable=result, width=1).pack(fill="x", padx=10)
        actions = ttk.Frame(win)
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
            try:
                while True:
                    action, value = events.get_nowait()
                    if action == "line":
                        append(value)
                    elif action == "scan_done":
                        state["scanning"] = False
                        for control in (ports, refresh_button, flash_button):
                            control.configure(state="normal")
                        device, auto_start = value
                        if device:
                            append(f"Detected board on {device}")
                            port_value.set(device)
                            if auto_start:
                                start(automatic=True)
                            else:
                                result.set("Ready")
                        else:
                            result.set("Board not detected — choose a port")
                    else:
                        finish(value[0], value[1])
                        if state["close_when_done"]:
                            return
            except queue.Empty:
                pass
            try:
                if win.winfo_exists():
                    self._after(win, 50, poll_events)
            except tk.TclError:
                return

        def finish(ok, error=None):
            state["running"] = False
            self.result = bool(ok)
            for control in controls:
                control.configure(state="normal")
            # Keep the status on one line. The log contains the full error.
            detail = " ".join(error.splitlines()) if error else ""
            result.set("✓ Flash succeeded" if ok else f"✗ Flash failed{': ' + detail if detail else ''}")
            if state["close_when_done"]:
                win.destroy()

        def worker(selected_port, selected_path):
            paused = False
            ok = False
            error = None
            marker = None
            try:
                marker = _flash_marker()
                if shutdown.quitting.is_set():    # after the marker (PHASE13 §11.15)
                    raise flash.FlashError("Bridge is quitting. Flash cancelled.")
                if self.bridge and (
                    str(self.bridge.config.get("board", "")).strip().casefold() == "auto" or
                    selected_port.casefold() == str(self.bridge.config.get("board", "")).casefold()
                ):
                    paused = self.bridge.pause_board(selected_port)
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
                messagebox.showerror("Flash", "Choose a board port.", parent=win)
                return
            if not automatic and not messagebox.askokcancel("Before flashing",
                    "Close SystemMonitor/AIMonitor serial apps using the board port", parent=win):
                return
            state["running"] = True
            for control in controls:
                control.configure(state="disabled")
            result.set("Flashing…")
            threading.Thread(target=worker, args=(selected_port, selected_path), daemon=True).start()

        def close():
            if state["running"]:
                if messagebox.askyesno("Flash in progress",
                        "Close after the current flash finishes? The board will be resumed first.", parent=win):
                    state["close_when_done"] = True
                return
            win.destroy()

        def scan_worker():
            device = None
            try:
                exclude = ((current.get("sys", "") or "", current.get("ai", "") or "")
                           if current.get("host_mode") == "serial" else ())
                found = find_board(list_ports.comports(), serial.Serial, exclude=exclude, cancel=scan_cancel)
                if found is not None:
                    device, handle, _ = found
                    try:
                        handle.close()
                    except Exception:
                        pass
            except Exception:
                device = None
            if not scan_cancel.is_set():
                events.put(("scan_done", (device, port_arg_auto)))

        flash_button.configure(command=start)
        ttk.Button(actions, text="Close", command=close).pack(side="left")
        win.update_idletasks()
        min_width = max(560, actions.winfo_reqwidth() + 20, path_row.winfo_reqwidth() + 20)
        min_height = win.winfo_reqheight()
        win.minsize(min_width, min_height)
        win.geometry(f"{min_width}x{max(430, min_height + 100)}")
        win.protocol("WM_DELETE_WINDOW", close)
        refresh()
        poll_events()
        if need_scan:
            state["scanning"] = True
            for control in (ports, refresh_button, flash_button):
                control.configure(state="disabled")
            threading.Thread(target=scan_worker, name="FlashDetect", daemon=True).start()
        elif port:
            self._after(win, 150, lambda: start(automatic=True))
