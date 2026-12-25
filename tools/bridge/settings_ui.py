import threading
import queue
import locale
import subprocess
import os
import time
import sys
import tkinter as tk
from tkinter import messagebox, ttk

from serial.tools import list_ports

from . import autostart
from . import updater as updates


HOST_MODES = ("TCP (recommended)", "COM (com0com)")
AUTO_LABEL = "Auto (detect)"


def _board_status_text(bridge):
    if bridge is None:
        return ""
    status = bridge.status()
    if not status.get("board_auto"):
        return ""
    if not status.get("running", False):
        return "Stopped"
    if status.get("board_paused"):
        return "Paused"
    if status.get("board_connected") and status.get("board_port"):
        return f"Detected: {status['board_port']}"
    search = status.get("board_search")
    if search == "searching":
        return "Searching…"
    if search == "not_found":
        return "Not found"
    return "Searching…"


def _version_text(updater):
    if updater is None:
        return f"Version {updates.current_version() or 'unknown'}"
    state = updater.state()
    text = f"Version {state['current'] or 'unknown'}"
    if state["last_check"] is None:
        return f"{text} · not checked yet"
    return f"{text} · last checked {time.strftime('%Y-%m-%d %H:%M', time.localtime(state['last_check']))}"


class SettingsWindow:
    def __init__(self, initial, on_save, bridge=None, ui=None, updater=None):
        """initial: dict or a zero-argument callable returning the current config."""
        self._initial = initial
        self.on_save = on_save
        self.bridge = bridge
        self.ui = ui
        self.updater = updater
        self._lock = threading.Lock()
        self._action_lock = threading.Lock()
        self._win = None
        self._after_ids = set()
        self._closing = threading.Event()

    def _after(self, win, delay, callback):
        holder = {}
        def run():
            self._after_ids.discard(holder.get("id"))
            callback()
        after_id = win.after(delay, run)
        holder["id"] = after_id
        self._after_ids.add(after_id)
        return after_id

    def _current(self):
        return dict(self._initial() if callable(self._initial) else self._initial)

    def show(self):
        return bool(self.ui and self.ui.call(self._open))

    def _open(self, root):
        win = None
        try:
            if self._exists():
                self._win.deiconify(); self._win.lift(); self._win.focus_force()
                return
            self._closing = threading.Event()
            win = tk.Toplevel(root)
            self._win = win
            win.bind("<Destroy>", lambda event: self._cleanup(root, win)
                     if event.widget is win else None, add="+")
            self._build_and_loop(root, win)
        except Exception:
            if win is not None:
                try: win.destroy()
                except tk.TclError: pass
            self._win = None
            self._closing.set()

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
        self._closing.set()
        self._win = None
        root.after_idle(__import__("gc").collect)

    def _build_and_loop(self, root, win):
        initial = self._current()
        win.title("CenterMonitor bridge settings")
        win.resizable(False, False)

        fields = {}
        ttk.Label(win, text="Board").grid(row=0, column=0, padx=10, pady=(6, 0), sticky="w")
        board_box = ttk.Combobox(win, width=42)
        board_box.grid(row=0, column=1, padx=10, pady=(6, 0))
        init_board = initial.get("board", "")
        board_box.set(AUTO_LABEL if str(init_board).strip().casefold() == "auto" else init_board)
        fields["board"] = board_box

        board_status = tk.StringVar(master=win, value=_board_status_text(self.bridge))
        ttk.Label(win, textvariable=board_status).grid(row=1, column=1, padx=10, pady=(0, 4), sticky="w")

        for row, (key, label) in enumerate((("sys", "System"), ("ai", "AI")), start=2):
            ttk.Label(win, text=label).grid(row=row, column=0, padx=10, pady=6, sticky="w")
            box = ttk.Combobox(win, width=42)
            box.grid(row=row, column=1, padx=10, pady=6)
            box.set(initial.get(key, ""))
            fields[key] = box

        wifi_row = 4
        ttk.Label(win, text="Board destination").grid(row=wifi_row, column=0, padx=10, pady=6, sticky="w")
        mode = ttk.Combobox(win, width=42, values=("usb", "wifi"), state="readonly")
        mode.grid(row=wifi_row, column=1, padx=10, pady=6); mode.set(initial.get("board_mode", "usb"))
        ttk.Label(win, text="WiFi host / TCP port").grid(row=5, column=0, padx=10, pady=6, sticky="w")
        hostrow = ttk.Frame(win); hostrow.grid(row=5, column=1, sticky="w", padx=10, pady=6)
        host = ttk.Entry(hostrow, width=30); host.pack(side="left"); host.insert(0, initial.get("board_host", "centermonitor.local"))
        tcpport = ttk.Entry(hostrow, width=8); tcpport.pack(side="left", padx=5); tcpport.insert(0, str(initial.get("board_tcp_port", 7777)))
        ttk.Label(win, text="Board WiFi SSID / password").grid(row=6, column=0, padx=10, pady=6, sticky="w")
        wifirow = ttk.Frame(win); wifirow.grid(row=6, column=1, sticky="w", padx=10, pady=6)
        ssid = ttk.Combobox(wifirow, width=23); ssid.pack(side="left")
        password = tk.StringVar(master=win)
        passbox = ttk.Entry(wifirow, width=17, textvariable=password, show="*"); passbox.pack(side="left", padx=4)
        feedback = tk.StringVar(master=win, value="")
        ttk.Label(win, textvariable=feedback).grid(row=7, column=0, columnspan=2, padx=10, sticky="w")
        events = queue.Queue()
        pending = {"active": False}
        closing = self._closing

        def wifi_worker(action, selected_ssid="", selected_password=""):
            message = ""
            receive = None
            old = None
            try:
                if action == "scan":
                    try:
                        scan = subprocess.run(["netsh", "wlan", "show", "networks"], capture_output=True,
                                              timeout=8, check=False,
                                              creationflags=subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0)
                        output = scan.stdout.decode(locale.getpreferredencoding(), errors="replace")
                        names = [line.split(":", 1)[1].strip() for line in output.splitlines()
                                 if line.strip().startswith("SSID ") and ":" in line and line.split(":", 1)[1].strip()]
                        events.put(("networks", names if scan.returncode == 0 else []))
                    except Exception:
                        events.put(("networks", []))
                    return
                if self.bridge is None:
                    message = "Bridge unavailable"
                    return
                reply = threading.Event()
                result = [""]
                old = self.bridge.on_cmd_reply

                def receive(line):
                    text = (line.decode("utf-8", "replace") if isinstance(line, bytes) else str(line)).strip()
                    terminal = text.startswith(("cm err ", "cm wifi_set err "))
                    if action == "send" and "ssid=" not in text:
                        terminal = terminal or text.startswith("cm wifi connected ") or text in (
                            "cm wifi failed no_ssid", "cm wifi failed auth", "cm wifi failed timeout")
                    elif action == "status":
                        terminal = terminal or (text.startswith("cm wifi ") and "ssid=" in text)
                    if terminal and not reply.is_set():
                        result[0] = text
                        reply.set()
                    if callable(old):
                        try: old(line)
                        except Exception: pass

                self.bridge.on_cmd_reply = receive
                cmd = ({"cm": "wifi_status"} if action == "status" else
                       {"cm": "wifi_set", "ssid": selected_ssid, "pass": selected_password})
                if not self.bridge.send_cmd(cmd):
                    message = "Board is disconnected or USB mode is required"
                    return
                cmd.clear(); selected_password = ""
                deadline = time.monotonic() + (30 if action == "send" else 5)
                while not closing.is_set():
                    status = self.bridge.status()
                    if not status["running"] or not status["board_connected"]:
                        message = "Board disconnected"
                        break
                    if self.bridge.config.get("board_mode", "usb") != "usb":
                        message = "USB only"
                        break
                    left = deadline - time.monotonic()
                    if left <= 0:
                        message = "Timed out waiting for board"
                        break
                    if reply.wait(min(0.05, left)):
                        message = result[0]
                        break
            except Exception:
                message = "Board WiFi action failed"
            finally:
                if receive is not None and self.bridge.on_cmd_reply is receive:
                    self.bridge.on_cmd_reply = old
                self._action_lock.release()
                events.put(("done", message))

        def wifi_action(action):
            if pending["active"] or not self._action_lock.acquire(blocking=False):
                return
            pending["active"] = True
            update_wifi_actions()
            selected_ssid, selected_password = ssid.get(), password.get() if action == "send" else ""
            if action == "send": password.set("")
            threading.Thread(target=wifi_worker, args=(action, selected_ssid, selected_password), daemon=True).start()

        def poll_wifi():
            try:
                if not win.winfo_exists(): return
            except tk.TclError:
                return
            try:
                while True:
                    item = events.get_nowait()
                    if item[0] == "networks": ssid["values"] = item[1]
                    elif item[0] == "done":
                        pending["active"] = False
                        if item[1]: feedback.set(item[1])
            except queue.Empty: pass
            update_wifi_actions()
            if win.winfo_exists(): self._after(win, 100, poll_wifi)

        wifi_actions = ttk.Frame(win); wifi_actions.grid(row=7, column=1, sticky="e", padx=10)
        scan_button = ttk.Button(wifi_actions, text="Refresh SSIDs", command=lambda: wifi_action("scan")); scan_button.pack(side="left", padx=2)
        send_button = ttk.Button(wifi_actions, text="Send to board", command=lambda: wifi_action("send")); send_button.pack(side="left", padx=2)
        status_button = ttk.Button(wifi_actions, text="Board status", command=lambda: wifi_action("status")); status_button.pack(side="left", padx=2)

        def update_wifi_actions(*_):
            busy = pending["active"] or self._action_lock.locked()
            usable = (not busy and mode.get() == "usb" and self.bridge is not None and
                      self.bridge.config.get("board_mode", "usb") == "usb" and
                      self.bridge.status()["board_connected"])
            send_button.configure(state="normal" if usable else "disabled")
            status_button.configure(state="normal" if usable else "disabled")
            scan_button.configure(state="disabled" if busy else "normal")
            if mode.get() == "wifi": feedback.set("USB only")

        mode.bind("<<ComboboxSelected>>", update_wifi_actions)

        ttk.Label(win, text="Apps connect via").grid(row=8, column=0, padx=10, pady=6, sticky="w")
        hostrow2 = ttk.Frame(win); hostrow2.grid(row=8, column=1, sticky="w", padx=10, pady=6)
        host_mode = ttk.Combobox(hostrow2, width=16, values=HOST_MODES, state="readonly"); host_mode.pack(side="left")
        host_mode.set(HOST_MODES[1] if initial.get("host_mode", "tcp") == "serial" else HOST_MODES[0])
        ttk.Label(hostrow2, text="System port").pack(side="left", padx=(8, 2))
        sys_port = ttk.Entry(hostrow2, width=6); sys_port.pack(side="left"); sys_port.insert(0, str(initial.get("sys_tcp_port", 7781)))
        ttk.Label(hostrow2, text="AI port").pack(side="left", padx=(8, 2))
        ai_port = ttk.Entry(hostrow2, width=6); ai_port.pack(side="left"); ai_port.insert(0, str(initial.get("ai_tcp_port", 7782)))

        def update_host_mode(*_):
            tcp = host_mode.get() == HOST_MODES[0]
            for key in ("sys", "ai"): fields[key].configure(state="disabled" if tcp else "normal")
            for entry in (sys_port, ai_port): entry.configure(state="normal" if tcp else "disabled")

        host_mode.bind("<<ComboboxSelected>>", update_host_mode)
        update_host_mode()

        auto_value = tk.BooleanVar(master=win, value=autostart.is_enabled() if getattr(sys, "frozen", False)
                                   else bool(initial.get("autostart", True)))
        ttk.Checkbutton(win, text="Start with Windows", variable=auto_value).grid(
            row=9, column=0, columnspan=2, padx=10, sticky="w")

        update_value = tk.BooleanVar(master=win, value=bool(initial.get("update_check", True)))
        ttk.Checkbutton(win, text="Check for updates automatically", variable=update_value).grid(
            row=10, column=0, columnspan=2, padx=10, sticky="w")
        version_text = tk.StringVar(master=win, value=_version_text(self.updater))
        ttk.Label(win, textvariable=version_text).grid(row=11, column=0, columnspan=2, padx=10, sticky="w")

        error = tk.StringVar(master=win)
        ttk.Label(win, textvariable=error, foreground="red", wraplength=380).grid(
            row=12, column=0, columnspan=2, padx=10, sticky="w")

        def refresh():
            ports = [f"{p.device} — {p.description}" for p in list_ports.comports()]
            fields["board"]["values"] = [AUTO_LABEL] + ports
            for key in ("sys", "ai"):
                fields[key]["values"] = [""] + ports  # blank = side disabled

        def poll_board_status():
            try:
                if not win.winfo_exists(): return
                board_status.set(_board_status_text(self.bridge))
                version_text.set(_version_text(self.updater))
                self._after(win, 1000, poll_board_status)
            except tk.TclError:
                return

        def save():
            raw_board = fields["board"].get().strip()
            if not raw_board:
                board_val = ""
            elif raw_board.casefold() in ("auto", AUTO_LABEL.casefold()):
                board_val = "auto"
            else:
                board_val = raw_board.split()[0]
            values = {k: box.get().split()[0] if box.get().strip() else ""
                      for k, box in fields.items() if k != "board"}
            values["board"] = board_val
            values["autostart"] = auto_value.get()
            values["update_check"] = update_value.get()
            values.update(board_mode=mode.get(), board_host=host.get().strip())
            try: values["board_tcp_port"] = int(tcpport.get())
            except ValueError:
                error.set("TCP port must be an integer from 1 to 65535."); return
            if not values["board_host"] or not 1 <= values["board_tcp_port"] <= 65535:
                error.set("Enter a WiFi host and TCP port from 1 to 65535."); return
            if not values["board"]:
                error.set("Board port cannot be blank.")
                return
            values["host_mode"] = "tcp" if host_mode.get() == HOST_MODES[0] else "serial"
            try:
                values["sys_tcp_port"], values["ai_tcp_port"] = int(sys_port.get()), int(ai_port.get())
            except ValueError:
                error.set("System and AI TCP ports must be integers from 1 to 65535."); return
            if not all(1 <= values[k] <= 65535 for k in ("sys_tcp_port", "ai_tcp_port")):
                error.set("System and AI TCP ports must be integers from 1 to 65535."); return
            if values["host_mode"] == "tcp" and values["sys_tcp_port"] == values["ai_tcp_port"]:
                error.set("System and AI TCP ports must be different."); return
            names = ("board",) if values["host_mode"] == "tcp" else ("board", "sys", "ai")
            used = [values[k].casefold() for k in names if values[k] and not (k == "board" and values[k] == "auto")]
            if len(used) != len(set(used)):
                error.set("Each configured port must be different.")
                return
            try:
                self.on_save(values)
            except Exception as exc:
                error.set(str(exc))
                return
            win.destroy()

        ttk.Button(win, text="Refresh ports", command=refresh).grid(row=13, column=0, padx=10, pady=10)
        actions = ttk.Frame(win)
        actions.grid(row=13, column=1, padx=10, pady=10, sticky="e")
        ttk.Button(actions, text="Save", command=save).pack(side="left", padx=4)
        def close():
            win.destroy()

        ttk.Button(actions, text="Cancel", command=close).pack(side="left", padx=4)
        win.protocol("WM_DELETE_WINDOW", close)
        refresh()
        poll_wifi()
        poll_board_status()
