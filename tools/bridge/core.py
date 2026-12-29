import threading
import os
import time
import json
import socket
import select
import errno

try:
    import serial
    from serial.tools import list_ports
except ImportError:  # Keep --help usable before optional runtime dependencies are installed.
    serial = None
    list_ports = None

from .config import _fix_host
from .detect import (
    ENUM_INTERVAL,
    NEW_PORT_DELAY,
    PROBE_TIMEOUT,
    RESCAN_INTERVAL,
    candidates,
    find_board,
)
from .routing import route_reply

LIMIT = 16384
READ_TIMEOUT = 0.03
WRITE_TIMEOUT = 0.3
BOARD_WRITE_TIMEOUT = 2.0
ACTIVE_WINDOW = 120
CONNECT_TIMEOUT = 3.0
LOOPBACK = "127.0.0.1"
CLIENT_BUFFER_LIMIT = 65536
CLIENT_STALL_TIMEOUT = 2.0
STOP_TIMEOUT = 1.0    # total time stop() may block its caller (PHASE13 §11.2)


class _AddressLookup:
    """A blocked OS resolver can be abandoned without blocking the bridge worker."""
    def __init__(self, host, port):
        self.target = (host, port)
        self.ready = threading.Event()
        self.addresses = []
        self.error = None
        threading.Thread(target=self._run, name="BoardDNS", daemon=True).start()

    def _run(self):
        try:
            self.addresses = socket.getaddrinfo(*self.target, type=socket.SOCK_STREAM)
        except Exception as exc:
            self.error = exc
        finally:
            self.ready.set()


class _TcpBoard:
    def __init__(self, host, port, stop_ev=None, reconfigure_ev=None, lookup=None):
        self.host, self.port = host, port
        self.sock = None
        self.is_open = False
        self._stop_ev = stop_ev or threading.Event()
        self._reconfigure_ev = reconfigure_ev or threading.Event()
        self._cancel = threading.Event()
        self._state_lock = threading.Lock()
        self._io_lock = threading.Lock()
        self._candidate = None
        self._lookup = lookup

    def _cancelled(self):
        return self._cancel.is_set() or self._stop_ev.is_set() or self._reconfigure_ev.is_set()

    def open(self):
        deadline = time.monotonic() + CONNECT_TIMEOUT
        lookup = self._lookup or _AddressLookup(self.host, self.port)
        while not lookup.ready.is_set():
            self._check_connect(deadline)
            lookup.ready.wait(min(0.02, max(0, deadline - time.monotonic())))
        self._check_connect(deadline)
        if lookup.error is not None:
            raise lookup.error

        done = threading.Event()
        errors = []

        def connect():
            try:
                for family, kind, proto, _, address in lookup.addresses:
                    if self._cancelled() or time.monotonic() >= deadline:
                        return
                    candidate = socket.socket(family, kind, proto)
                    with self._state_lock:
                        if self._cancelled():
                            candidate.close()
                            return
                        self._candidate = candidate
                    try:
                        candidate.settimeout(max(0.001, deadline - time.monotonic()))
                        candidate.connect(address)
                        candidate.setsockopt(socket.SOL_SOCKET, socket.SO_KEEPALIVE, 1)
                        for option, value in (("TCP_KEEPIDLE", 5), ("TCP_KEEPINTVL", 2), ("TCP_KEEPCNT", 3)):
                            if hasattr(socket, option):
                                candidate.setsockopt(socket.IPPROTO_TCP, getattr(socket, option), value)
                        if not hasattr(socket, "TCP_KEEPIDLE") and hasattr(socket, "SIO_KEEPALIVE_VALS"):
                            candidate.ioctl(socket.SIO_KEEPALIVE_VALS, (1, 5000, 2000))
                        with self._state_lock:
                            if self._cancelled() or time.monotonic() >= deadline:
                                candidate.close()
                            else:
                                self.sock, self.is_open = candidate, True
                            self._candidate = None
                        return
                    except Exception as exc:
                        errors.append(exc)
                        candidate.close()
                        with self._state_lock:
                            if self._candidate is candidate:
                                self._candidate = None
            except Exception as exc:
                errors.append(exc)
            finally:
                done.set()

        threading.Thread(target=connect, name="BoardConnect", daemon=True).start()
        try:
            while not done.is_set():
                self._check_connect(deadline)
                done.wait(min(0.02, max(0, deadline - time.monotonic())))
            self._check_connect(deadline)
            if not self.is_open:
                raise errors[-1] if errors else OSError("board connect failed")
        except BaseException:
            self.close()
            raise

    def _check_connect(self, deadline):
        if self._cancelled():
            raise OSError("board connect cancelled")
        if time.monotonic() >= deadline:
            raise TimeoutError("board connect timed out")

    @property
    def in_waiting(self):
        if not self.is_open:
            return 0
        readable, _, _ = select.select([self.sock], [], [], 0)
        return 4096 if readable else 0

    def read(self, count):
        with self._io_lock:
            port = self.sock
            if port is None:
                raise OSError("board disconnected")
            try:
                port.settimeout(READ_TIMEOUT)
                data = port.recv(count)
            except socket.timeout:
                return b""
        if not data:
            raise OSError("board disconnected")
        return data

    def write(self, data):
        with self._io_lock:
            port = self.sock
            if port is None:
                raise OSError("board disconnected")
            port.settimeout(BOARD_WRITE_TIMEOUT)
            port.sendall(data)
        return len(data)

    def close(self):
        self._cancel.set()
        with self._state_lock:
            ports = (self.sock, self._candidate)
            self.sock, self._candidate, self.is_open = None, None, False
        for port in ports:
            if port is not None:
                try: port.shutdown(socket.SHUT_RDWR)
                except (AttributeError, OSError): pass
                port.close()


def _missing_serial():
    raise RuntimeError("pyserial is required to run the bridge; install tools/bridge/requirements.txt")


def _get(obj, key, default=None):
    return obj.get(key, default) if isinstance(obj, dict) else getattr(obj, key, default)


def is_active(side, now):
    """Spec §5: open, has received a line, and the last one is at most 120 s old."""
    last_rx = _get(side, "last_rx")
    held = _get(side, "client", False) if _get(side, "mode", "serial") == "tcp" else _get(side, "open", False)
    return bool(held) and last_rx is not None and now - last_rx <= ACTIVE_WINDOW


def overall_color(status, now):
    if not _get(status, "running", False) or not _get(status, "board_connected", False):
        return "red"
    configured = []
    for name in ("sys", "ai"):
        side = _get(status, name, {})
        if _get(side, "mode", "serial") == "tcp":
            # A TCP side counts as configured only while a client is attached (PHASE5 §11.6).
            if _get(side, "error", None):
                return "yellow"
            if _get(side, "client", False):
                configured.append(side)
        elif _get(side, "port", ""):
            configured.append(side)
    if configured and all(is_active(s, now) for s in configured):
        return "green"
    return "yellow"


class Bridge:
    def __init__(self, config, port_factory=None, reconnect_interval=2.0,
                 comports=None, probe_timeout=PROBE_TIMEOUT,
                 enum_interval=ENUM_INTERVAL, new_port_delay=NEW_PORT_DELAY,
                 rescan_interval=RESCAN_INTERVAL):
        self.config = dict(config) if isinstance(config, dict) else {
            k: getattr(config, k) for k in ("board", "sys", "ai", "host_mode", "sys_tcp_port", "ai_tcp_port")
            if hasattr(config, k)}
        self._normalise_board_config(self.config)
        self.port_factory = port_factory or (serial.Serial if serial is not None else _missing_serial)
        self.reconnect_interval = reconnect_interval
        self.comports = comports or (list_ports.comports if list_ports is not None else (lambda: []))
        self.probe_timeout = probe_timeout
        self.enum_interval = enum_interval
        self.new_port_delay = new_port_delay
        self.rescan_interval = rescan_interval
        self._lock = threading.RLock()
        self._board_write_lock = threading.Lock()
        self._stop_ev = threading.Event()
        self._reconfigure_ev = threading.Event()
        self._address_lookup = None
        self._thread = None
        self._running = False
        self._board = None
        self._board_port = None
        self._last_board_port = None
        self._board_error = None
        self._board_dropped = 0
        self._board_buf = bytearray()
        self._board_discard = False
        self._board_paused = False
        self._resumed_scan = False
        self._pause_changed = threading.Event()
        self._detect_thread = None
        self._detect_probing = False
        self._detect_cancel = None
        self._detect_status = None
        self._detect_result = None
        self._detect_ports = None
        self._enum_thread = None
        self._enum_result = None
        self._enum_gen = 0
        self._drop_pending = False
        self._sides = {n: self._new_side(n) for n in ("sys", "ai")}
        self._stopped_ev = None    # the _stop_ev that stop() has already handled
        self.on_cmd_reply = None

    @staticmethod
    def _normalise_board_config(cfg):
        board = cfg.get("board")
        if isinstance(board, str) and board.strip().casefold() == "auto":
            cfg["board"] = "auto"

    @staticmethod
    def _is_auto_cfg(cfg):
        return (cfg.get("board_mode", "usb") == "usb" and
                str(cfg.get("board", "")).strip().casefold() == "auto")

    def _is_auto(self):
        return self._is_auto_cfg(self.config)

    def _safe_comports(self):
        try:
            return list(self.comports() or [])
        except Exception:
            return []

    def _exclude_ports(self):
        fixed = _fix_host(dict(self.config))
        if fixed["host_mode"] == "serial":
            return (self.config.get("sys", "") or "", self.config.get("ai", "") or "")
        return ()

    def _host_target(self, name):
        """("tcp", port) or ("serial", COM name) for a side, from the current config."""
        fixed = _fix_host(dict(self.config))
        if fixed["host_mode"] == "tcp":
            return "tcp", fixed[name + "_tcp_port"]
        return "serial", self.config.get(name, "") or ""

    def _new_side(self, name):
        mode, port = self._host_target(name)
        return dict(port=port, mode=mode, open=False, error=None, connected=False,
                    lines_in=0, lines_out=0, dropped=0, last_rx=None,
                    handle=None, buffer=bytearray(), discard=False,
                    listener=None, sock=None, outbuf=bytearray(), stall=None)

    def start(self):
        """Start the worker. Returns False if the previous worker is still alive (refused)."""
        with self._lock:
            if self._running:
                return True
        old = self._thread
        if old is not None and old.is_alive() and old is not threading.current_thread():
            old.join(timeout=1.0)
            if old.is_alive():
                return False
        with self._lock:
            if self._running:
                return True
            if self._thread is not None and self._thread.is_alive():
                return False
            stop_ev = threading.Event()
            self._stop_ev = stop_ev
            self._pause_changed.clear()
            self._running = True
            if self._is_auto() and not self._board_paused and self._board is None:
                self._detect_status = "searching"
                if self._board_error == "board not found":
                    self._board_error = None
            self._thread = threading.Thread(target=self._run, args=(stop_ev,),
                                            name="CenterMonitorBridge", daemon=True)
            self._thread.start()
            return True

    def stop(self):
        deadline = time.monotonic() + STOP_TIMEOUT

        def left(limit):
            return max(0.0, min(limit, deadline - time.monotonic()))

        with self._lock:
            if self._stopped_ev is self._stop_ev:
                return    # already stopped, or another thread is stopping it
            self._stopped_ev = self._stop_ev
            self._running = False
            self._stop_ev.set()
            if self._detect_cancel is not None:
                self._detect_cancel.set()
            self._detect_status = None
            if self._board_error == "board not found":
                self._board_error = None
            stop_ev = self._stop_ev
            thread = self._thread
            detect_thread = self._detect_thread
            board = self._board
        if isinstance(board, _TcpBoard):
            board.close()  # Interrupt a TCP read/write immediately; connect watches stop_ev.
        if detect_thread and detect_thread is not threading.current_thread():
            detect_thread.join(timeout=left(0.5))
        if thread and thread is not threading.current_thread():
            thread.join(timeout=left(0.8))
        with self._lock:
            # A worker still alive closes its ports itself (start() refuses until then).
            # After a new start() the ports belong to the new run: leave them (PHASE13 §11.16).
            if self._stop_ev is not stop_ev or (thread is not None and thread.is_alive()):
                return
            board, ports = self._detach_ports()
        # A driver may never return from close(): do it aside and do not wait for long.
        closer = threading.Thread(target=self._close_detached, args=(stop_ev, board, ports),
                                  name="BridgeClose", daemon=True)
        closer.start()
        closer.join(timeout=left(0.5))

    def _detach_ports(self, keep=()):
        """Caller holds self._lock. Returns (board, every detached port)."""
        board, ports = self._detach_board()
        for name, side in self._sides.items():
            if name not in keep:
                ports += self._detach_side(side)
        return board, ports

    def _close_detached(self, stop_ev, board, ports):
        """Close outside the lock (PHASE13 §11.1); report it only to the run that owned them."""
        self._close_ports(ports)
        with self._lock:
            if self._stop_ev is stop_ev and not self._is_open(board) and not self._detect_probing:
                self._pause_changed.set()

    def reconfigure(self, config):
        found = None
        with self._lock:
            self.config = dict(config)
            self._normalise_board_config(self.config)
            if not self._is_auto():
                self._last_board_port = None
            self._enum_gen += 1
            self._enum_result = None
            if self._running:
                # Keep the worker running. The event also cancels an active TCP open.
                self._reconfigure_ev.set()
                if self._detect_cancel is not None:
                    self._detect_cancel.set()
                return
            self._sides = {n: self._new_side(n) for n in ("sys", "ai")}
            if self._detect_result is not None:
                found = self._detect_result[1]
                self._detect_result = None
            self._detect_ports = None
            self._board_error = None
            self._board_dropped = 0
            self._board_buf.clear()
            self._detect_status = None
            self._board_port = None
        self._close_port(found)

    def status(self):
        with self._lock:
            board_auto = self._is_auto()
            reconfiguring = self._reconfigure_ev.is_set()
            connected = bool(not reconfiguring and not self._board_paused and
                             self._board and self._is_open(self._board))
            if self.config.get("board_mode", "usb") == "wifi":
                board_port = None
            elif board_auto:
                board_port = self._board_port if connected else None
            else:
                board_port = self.config.get("board", "COM5")
            if not self._running or self._board_paused or not board_auto or connected:
                board_search = None
            elif reconfiguring:
                board_search = "searching"
            else:
                board_search = self._detect_status
            board_error = self._board_error
            if board_search == "searching" or ((not self._running or self._board_paused) and board_error == "board not found"):
                board_error = None
            return {
                "running": self._running,
                "board_connected": connected,
                "board_paused": self._board_paused,
                "board_error": board_error,
                "board_dropped": self._board_dropped,
                "board_auto": board_auto,
                "board_port": board_port,
                "board_search": board_search,
                **{name: self._side_status(side) for name, side in self._sides.items()},
            }

    @staticmethod
    def _side_status(side):
        info = {k: side[k] for k in ("port", "mode", "open", "error", "lines_in", "lines_out",
                                     "dropped", "last_rx")}
        if side["mode"] == "tcp":
            info.update(connected=side["listener"] is not None, client=side["sock"] is not None)
        return info

    def pause_board(self, port=None):
        with self._lock:
            if not self._is_auto():
                if port is not None and str(port).casefold() != str(self.config.get("board", "")).casefold():
                    return False
            if not self._running:
                return False
            self._board_paused = True
            self._pause_changed.clear()
            self._enum_gen += 1
            self._enum_result = None
            if self._detect_cancel is not None:
                self._detect_cancel.set()
            self._detect_status = None
            if self._board_error == "board not found":
                self._board_error = None
        if self._pause_changed.wait(timeout=3.0):
            return True
        self.resume_board()
        raise RuntimeError("Timed out closing board port")

    def resume_board(self):
        with self._lock:
            if not self._board_paused:
                return False
            self._board_paused = False
            self._resumed_scan = True
            self._pause_changed.clear()
            if self._is_auto() and self._board is None:
                self._detect_status = "searching"
                if self._board_error == "board not found":
                    self._board_error = None
        return True

    @staticmethod
    def _is_open(port):
        try:
            return bool(port and port.is_open)
        except Exception:
            return False

    def _make_port(self, name, board=False):
        if board and self.config.get("board_mode", "usb") == "wifi":
            target = (self.config.get("board_host", "centermonitor.local"),
                      self.config.get("board_tcp_port", 7777))
            # Reuse an unresolved lookup on retries instead of accumulating DNS threads.
            if (self._address_lookup is None or self._address_lookup.target != target or
                    self._address_lookup.ready.is_set()):
                self._address_lookup = _AddressLookup(*target)
            port = _TcpBoard(self.config.get("board_host", "centermonitor.local"),
                             self.config.get("board_tcp_port", 7777), self._stop_ev,
                             self._reconfigure_ev, self._address_lookup)
            port.open()
            return port
        port = self.port_factory()
        port.port = name
        port.baudrate = 115200
        port.timeout = READ_TIMEOUT
        port.write_timeout = BOARD_WRITE_TIMEOUT if board else WRITE_TIMEOUT
        if board:
            port.dtr = False
            port.rts = False
        port.open()
        return port

    def send_cmd(self, obj):
        if self.config.get("board_mode", "usb") != "usb" or not self.status()["running"]:
            return False
        line = (json.dumps(obj, ensure_ascii=False) + "\n").encode("utf-8")
        with self._board_write_lock:
            board = self._board
            if self._board_paused or not self._is_open(board):
                return False
            try:
                board.write(line)
                return True
            except Exception as exc:
                # Do not include command payloads in diagnostics.
                self._board_error = type(exc).__name__
                return False

    @staticmethod
    def _close_port(port):
        if port:
            try:
                port.close()
            except Exception:
                pass

    # _detach_*: drop the references and hand the ports back, so the caller can close
    # them without holding self._lock.
    def _close_ports(self, ports):
        for port in ports:
            self._close_port(port)

    def _detach_board(self):
        board = self._board
        ports = [board]
        self._board = None
        self._board_port = None
        if self._detect_result is not None:
            ports.append(self._detect_result[1])
            self._detect_result = None
        self._board_buf.clear()
        self._board_discard = False
        return board, ports

    def _detach_side(self, side):
        ports = [side["handle"]]
        side["handle"] = None
        ports.append(self._detach_client(side))
        ports.append(side["listener"])
        side["listener"] = None
        return ports

    def _detach_client(self, side):
        sock = side["sock"]
        side["sock"] = None
        side["open"] = False
        side["buffer"].clear()
        side["discard"] = False
        side["outbuf"].clear()
        side["stall"] = None
        return sock

    def _close_side(self, side):
        self._close_ports(self._detach_side(side))

    def _close_client(self, side):
        self._close_port(self._detach_client(side))

    def _listen(self, side):
        sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        try:
            if hasattr(socket, "SO_EXCLUSIVEADDRUSE"):
                sock.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
            elif os.name != "nt":
                sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            sock.bind((LOOPBACK, side["port"]))
            sock.listen(8)
            sock.setblocking(False)
        except BaseException:
            sock.close()
            raise
        side["listener"] = sock
        side["error"] = None

    def _run(self, stop_ev):
        try:
            self._loop(stop_ev)
        finally:
            with self._lock:
                board, ports = self._detach_ports()
            self._close_detached(stop_ev, board, ports)
            with self._lock:
                if self._stop_ev is stop_ev:
                    self._running = False

    def _start_detect(self, has_followup=False):
        with self._lock:
            if not self._running or self._board_paused or not self._is_auto() or self._board is not None:
                return
            if self._detect_thread is not None and self._detect_thread.is_alive():
                return
            cancel = threading.Event()
            self._detect_cancel = cancel
            self._detect_status = "searching"
            if self._board_error == "board not found":
                self._board_error = None
            exclude = self._exclude_ports()
            last = self._last_board_port
            reconfig_ev = self._reconfigure_ev
            stop_ev = self._stop_ev

        def worker():
            res = None
            scanned_ports = None
            probing = False
            try:
                ports = self._safe_comports()
                with self._lock:
                    if (cancel.is_set() or stop_ev.is_set() or reconfig_ev.is_set() or
                            not self._running or self._board_paused or not self._is_auto() or
                            self._board is not None or self._detect_result is not None):
                        return
                    self._detect_probing = True
                    probing = True
                scanned_ports = set(candidates(ports, exclude=exclude, last=last))
                res = find_board(ports, self.port_factory, exclude=exclude, last=last,
                                 timeout=self.probe_timeout, cancel=cancel)
                if res is not None:
                    res[1].timeout = READ_TIMEOUT
                    res[1].write_timeout = BOARD_WRITE_TIMEOUT
            except Exception:
                if res is not None:
                    self._close_port(res[1])
                res = None
            finally:
                discarded = False
                while True:
                    with self._lock:
                        cancelled = (discarded or cancel.is_set() or stop_ev.is_set() or
                                     reconfig_ev.is_set() or not self._running or self._board_paused or
                                     not self._is_auto() or self._board is not None or
                                     self._detect_result is not None)
                        if not cancelled or res is None:
                            # "probing" ends only once a discarded port is closed (pause_board).
                            if probing:
                                self._detect_probing = False
                            if not cancelled and probing:
                                if res is not None:
                                    self._detect_result = res
                                    self._detect_ports = None
                                else:
                                    self._detect_ports = scanned_ports
                                    if self._drop_pending or has_followup:
                                        self._detect_status = "searching"
                                        if self._board_error == "board not found":
                                            self._board_error = None
                                    else:
                                        self._detect_status = "not_found"
                                        self._board_error = "board not found"
                            break
                    self._close_port(res[1])
                    res, discarded = None, True

        thread = threading.Thread(target=worker, name="BoardDetect", daemon=True)
        with self._lock:
            self._detect_thread = thread
        thread.start()

    def _start_enum(self):
        with self._lock:
            if not self._running or self._board_paused or not self._is_auto() or self._board is not None:
                return
            if self._enum_thread is not None and self._enum_thread.is_alive():
                return
            exclude = self._exclude_ports()
            last = self._last_board_port
            gen = self._enum_gen
            reconfig_ev = self._reconfigure_ev
            stop_ev = self._stop_ev

        def worker():
            try:
                ports = self._safe_comports()
                current = set(candidates(ports, exclude=exclude, last=last))
            except Exception:
                current = set()
            with self._lock:
                if (gen != self._enum_gen or stop_ev.is_set() or reconfig_ev.is_set() or
                        not self._running or self._board_paused or not self._is_auto() or
                        self._board is not None):
                    return
                self._enum_result = current

        thread = threading.Thread(target=worker, name="BoardEnum", daemon=True)
        with self._lock:
            self._enum_thread = thread
        thread.start()

    def _loop(self, stop_ev):
        retry = {"board": 0.0, "sys": 0.0, "ai": 0.0}
        first_scan_pending = True
        known_ports = None
        next_enum_at = 0.0
        last_scan_finished_at = None
        new_port_retry_at = None
        pending_new_ports = set()
        active_scan_new_ports = set()
        scan_was_active = False
        last_drop_scan_at = None
        pending_resume_retry = False
        resume_retry_at = None
        while not stop_ev.is_set():
            if self._reconfigure_ev.is_set():
                with self._lock:
                    # Listeners survive when only board settings changed (PHASE5 §11.4).
                    keep = {n for n, s in self._sides.items()
                            if s["mode"] == "tcp" and self._host_target(n) == ("tcp", s["port"])}
                    board, ports = self._detach_ports(keep)
                    self._sides = {n: (self._sides[n] if n in keep else self._new_side(n))
                                   for n in ("sys", "ai")}
                    if self._detect_cancel is not None:
                        self._detect_cancel.set()
                    self._enum_gen += 1
                    self._enum_result = None
                    self._detect_ports = None
                    self._detect_status = "searching" if (self._is_auto() and not self._board_paused) else None
                    self._board_port = None
                    self._board_error = None
                    self._board_dropped = 0
                    self._drop_pending = False
                    self._resumed_scan = False
                    self._reconfigure_ev.clear()
                self._close_detached(stop_ev, board, ports)    # before the new sides reopen them
                retry = {"board": 0.0, "sys": 0.0, "ai": 0.0}
                first_scan_pending = True
                known_ports = None
                next_enum_at = 0.0
                last_scan_finished_at = None
                new_port_retry_at = None
                pending_new_ports = set()
                active_scan_new_ports = set()
                scan_was_active = False
                pending_resume_retry = False
                resume_retry_at = None
            now = time.monotonic()
            detect_alive = self._detect_thread is not None and self._detect_thread.is_alive()
            adopted_leftover = b""
            if self._board_paused:
                with self._lock:
                    board = self._board
                    found = self._detect_result
                self._close_port(board)
                if found is not None:
                    self._close_port(found[1])
                with self._lock:
                    if found is not None and self._detect_result is found and not self._is_open(found[1]):
                        self._detect_result = None
                    if not self._is_open(board):
                        self._board = None
                        self._board_port = None
                        self._board_buf.clear()
                        self._board_discard = False
                        self._enum_result = None
                        self._detect_ports = None
                        if self._detect_result is None and not self._detect_probing:
                            self._pause_changed.set()
                new_port_retry_at = None
                pending_new_ports.clear()
                active_scan_new_ports.clear()
                pending_resume_retry = False
                resume_retry_at = None
            else:
                with self._lock:
                    if (self._board is None and self._detect_result is not None and
                            not stop_ev.is_set() and not self._reconfigure_ev.is_set()):
                        device, handle, adopted_leftover = self._detect_result
                        self._detect_result = None
                        self._board = handle
                        self._board_port = device
                        self._last_board_port = device
                        self._board_buf.clear()
                        self._board_discard = False
                        self._board_error = None
                        self._detect_status = None
                if self._board is None:
                    if not self._is_auto():
                        if now >= retry["board"]:
                            try:
                                target = self.config.get("board", "COM5")
                                self._board = self._make_port(target, board=True)
                                self._board_port = None if self.config.get("board_mode", "usb") == "wifi" else target
                                self._board_buf.clear()
                                self._board_discard = False
                                self._board_error = None
                            except Exception as exc:
                                self._board_error = str(exc)
                                retry["board"] = now + self.reconnect_interval
                    else:
                        if self._resumed_scan:
                            with self._lock:
                                self._resumed_scan = False
                                self._enum_gen += 1
                                self._enum_result = None
                                self._detect_ports = None
                            first_scan_pending = True
                            new_port_retry_at = None
                            pending_new_ports.clear()
                            known_ports = None
                            pending_resume_retry = True
                            resume_retry_at = None
                        if scan_was_active and not detect_alive:
                            scan_was_active = False
                            last_scan_finished_at = now
                            with self._lock:
                                scanned_ports = self._detect_ports
                                self._detect_ports = None
                            if scanned_ports is not None:
                                if known_ports is None:
                                    known_ports = scanned_ports
                                next_enum_at = now + self.enum_interval
                            if active_scan_new_ports:
                                pending_new_ports = set(active_scan_new_ports)
                                new_port_retry_at = last_scan_finished_at + self.new_port_delay
                                active_scan_new_ports.clear()
                            elif pending_resume_retry:
                                pending_resume_retry = False
                                resume_retry_at = last_scan_finished_at + self.new_port_delay
                        if detect_alive:
                            scan_was_active = True
                        else:
                            with self._lock:
                                enum_ports = self._enum_result
                                self._enum_result = None
                            if enum_ports is not None:
                                next_enum_at = now + self.enum_interval
                                if known_ports is None:
                                    known_ports = enum_ports
                                else:
                                    new_ports = enum_ports - known_ports
                                    known_ports = enum_ports
                                    if new_ports:
                                        active_scan_new_ports = new_ports
                                        new_port_retry_at = None
                                        pending_new_ports.clear()
                                    elif pending_new_ports:
                                        pending_new_ports &= enum_ports
                                        if not pending_new_ports:
                                            new_port_retry_at = None
                                            if not self._drop_pending and resume_retry_at is None:
                                                with self._lock:
                                                    if self._detect_status == "searching":
                                                        self._detect_status = "not_found"
                                                        self._board_error = "board not found"
                            if not first_scan_pending and (known_ports is None or now >= next_enum_at):
                                self._start_enum()
                            should_scan = False
                            has_followup = False
                            if first_scan_pending:
                                first_scan_pending = False
                                should_scan = True
                                has_followup = pending_resume_retry
                            elif active_scan_new_ports:
                                should_scan = True
                                has_followup = True
                            elif self._drop_pending:
                                if last_drop_scan_at is None or now - last_drop_scan_at >= self.reconnect_interval:
                                    self._drop_pending = False
                                    last_drop_scan_at = now
                                    should_scan = True
                            elif new_port_retry_at is not None and now >= new_port_retry_at:
                                new_port_retry_at = None
                                pending_new_ports.clear()
                                should_scan = True
                            elif resume_retry_at is not None and now >= resume_retry_at:
                                resume_retry_at = None
                                should_scan = True
                            elif last_scan_finished_at is not None and now - last_scan_finished_at >= self.rescan_interval:
                                should_scan = True
                            if should_scan:
                                resume_retry_at = None
                                self._start_detect(has_followup=has_followup)
                                scan_was_active = True
                else:
                    new_port_retry_at = None
                    pending_new_ports.clear()
                    active_scan_new_ports.clear()
                    scan_was_active = False
                    pending_resume_retry = False
                    resume_retry_at = None
            if stop_ev.is_set() or self._reconfigure_ev.is_set():
                continue
            for name, side in self._sides.items():
                if side["mode"] == "tcp":
                    if side["listener"] is None and now >= retry[name]:
                        try:
                            self._listen(side)
                        except OSError as exc:
                            in_use = (getattr(exc, "winerror", None) in (10048, 10013) or
                                      exc.errno in (errno.EADDRINUSE, errno.EACCES))
                            side["error"] = f"port {side['port']} in use" if in_use else str(exc)
                            retry[name] = now + self.reconnect_interval
                    continue
                if not side["port"]:
                    continue
                if side["handle"] is None and now >= retry[name]:
                    try:
                        side["handle"] = self._make_port(side["port"])
                        side["buffer"].clear()
                        side["discard"] = False
                        side["open"] = True
                        side["error"] = None
                    except Exception as exc:
                        side["open"] = False
                        side["error"] = str(exc)
                        retry[name] = now + self.reconnect_interval
            if adopted_leftover:
                self._process_board_bytes(adopted_leftover, retry)
            try:
                self._poll_board(retry)
            except Exception as exc:
                self._failed_board(exc, retry)
            for name, side in self._sides.items():
                try:
                    if side["mode"] == "tcp":
                        self._poll_tcp_side(name, side, retry)
                    else:
                        self._poll_side(name, side, retry)
                except Exception as exc:
                    self._failed_side(side, exc, retry, name)
            stop_ev.wait(0.002)

    def _failed_board(self, exc, retry):
        with self._lock:
            _, ports = self._detach_board()
            self._board_error = str(exc)
            retry["board"] = time.monotonic() + self.reconnect_interval
            if self._is_auto():
                self._drop_pending = True
                if not self._board_paused:
                    self._detect_status = "searching"
                    self._board_error = None
        self._close_ports(ports)

    def _failed_side(self, side, exc, retry, name):
        self._close_side(side)
        side["error"] = str(exc)
        retry[name] = time.monotonic() + self.reconnect_interval

    def _poll_side(self, name, side, retry):
        port = side["handle"]
        if port is None:
            return
        try:
            waiting = port.in_waiting
            # A timed read also detects disconnects while the port is idle.
            data = port.read(max(1, min(waiting, 4096)))
        except Exception as exc:
            self._failed_side(side, exc, retry, name)
            return
        self._feed_side(side, data, retry)

    def _poll_tcp_side(self, name, side, retry):
        listener = side["listener"]
        if listener is None:
            return
        try:
            newest = None
            while True:
                try:
                    newest_next, _ = listener.accept()
                except (BlockingIOError, InterruptedError):
                    break
                except ConnectionError:
                    continue
                if newest is not None:
                    self._close_port(newest)
                newest = newest_next
        except OSError as exc:
            self._failed_side(side, exc, retry, name)
            return
        if newest is not None:
            self._close_client(side)  # A new client replaces the old one; half lines are dropped.
            try:
                newest.setblocking(False)
                newest.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            except OSError:
                self._close_port(newest)
            else:
                side["sock"], side["open"] = newest, True
        sock = side["sock"]
        if sock is None:
            return
        for _ in range(8):
            try:
                data = sock.recv(4096)
            except (BlockingIOError, InterruptedError):
                break
            except OSError:
                self._close_client(side)
                return
            if not data:
                self._close_client(side)
                return
            self._feed_side(side, data, retry)
            if len(data) < 4096:
                break
        self._flush_client(side)

    def _flush_client(self, side):
        sock, out = side["sock"], side["outbuf"]
        if sock is None:
            return
        now = time.monotonic()
        if out:
            try:
                sent = sock.send(bytes(out[:16384]))
            except (BlockingIOError, InterruptedError):
                sent = 0
            except OSError:
                self._close_client(side)
                return
            if sent:
                del out[:sent]
                side["stall"] = now if out else None
        if out:
            if side["stall"] is None:
                side["stall"] = now
            elif now - side["stall"] > CLIENT_STALL_TIMEOUT:
                self._close_client(side)  # The app stopped reading replies.
        else:
            side["stall"] = None

    def _feed_side(self, side, data, retry):
        for byte in data:
            if byte == 10:
                if side["discard"]:
                    side["dropped"] += 1
                else:
                    line = bytes(side["buffer"]) + b"\n"
                    side["buffer"].clear()
                    side["last_rx"] = time.monotonic()
                    board = self._board
                    if self._board_paused or not self._is_open(board):
                        side["dropped"] += 1
                    else:
                        try:
                            with self._board_write_lock:
                                board.write(line)
                            side["lines_in"] += 1
                        except Exception as exc:
                            side["dropped"] += 1
                            self._failed_board(exc, retry)
                side["buffer"].clear()
                side["discard"] = False
            elif not side["discard"]:
                side["buffer"].append(byte)
                if len(side["buffer"]) > LIMIT:
                    side["buffer"].clear()
                    side["discard"] = True

    def _poll_board(self, retry):
        # Drain a burst per round: one 4 KB read per 2+ ms loop tick would starve other sides.
        for _ in range(16):
            if not self._poll_board_once(retry):
                return

    def _poll_board_once(self, retry):
        """Read and route one chunk. True when more data may be waiting."""
        if self._board_paused:
            return False
        port = self._board
        if port is None:
            return False
        try:
            waiting = port.in_waiting
            # A timed read also detects disconnects while the port is idle.
            data = port.read(max(1, min(waiting, 4096)))
        except Exception as exc:
            self._failed_board(exc, retry)
            return False
        self._process_board_bytes(data, retry)
        return len(data) >= 4096 or waiting > len(data)

    def _process_board_bytes(self, data, retry):
        for byte in data:
            if byte == 10:
                if self._board_discard:
                    self._board_dropped += 1
                else:
                    line = bytes(self._board_buf) + b"\n"
                    name = route_reply(line)
                    if name == "bridge":
                        callback = self.on_cmd_reply
                        if callable(callback):
                            try: callback(line)
                            except Exception: pass
                        self._board_buf.clear()
                        continue
                    side = self._sides[name]
                    host = side["handle"]
                    if side["mode"] == "tcp":
                        if side["sock"] is None:
                            side["dropped"] += 1  # No client: drop, never replay later (PHASE5 section 11.11).
                        elif len(side["outbuf"]) + len(line) > CLIENT_BUFFER_LIMIT:
                            side["dropped"] += 1
                            self._close_client(side)
                        else:
                            side["outbuf"] += line
                            side["lines_out"] += 1
                            self._flush_client(side)
                    elif host is not None and self._is_open(host):
                        try:
                            host.write(line)
                            side["lines_out"] += 1
                        except Exception as exc:
                            self._failed_side(side, exc, retry, name)
                self._board_buf.clear()
                self._board_discard = False
            elif not self._board_discard:
                self._board_buf.append(byte)
                if len(self._board_buf) > LIMIT:
                    self._board_buf.clear()
                    self._board_discard = True


