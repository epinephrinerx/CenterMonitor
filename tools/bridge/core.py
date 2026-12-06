import threading
import os
import time
import json
import socket
import select
import errno

try:
    import serial
except ImportError:  # Keep --help usable before optional runtime dependencies are installed.
    serial = None

from .config import _fix_host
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
    def __init__(self, config, port_factory=None, reconnect_interval=2.0):
        self.config = dict(config) if isinstance(config, dict) else {
            k: getattr(config, k) for k in ("board", "sys", "ai", "host_mode", "sys_tcp_port", "ai_tcp_port")
            if hasattr(config, k)}
        self.port_factory = port_factory or (serial.Serial if serial is not None else _missing_serial)
        self.reconnect_interval = reconnect_interval
        self._lock = threading.RLock()
        self._board_write_lock = threading.Lock()
        self._stop_ev = threading.Event()
        self._reconfigure_ev = threading.Event()
        self._address_lookup = None
        self._thread = None
        self._running = False
        self._board = None
        self._board_error = None
        self._board_dropped = 0
        self._board_buf = bytearray()
        self._board_discard = False
        self._board_paused = False
        self._pause_changed = threading.Event()
        self._sides = {n: self._new_side(n) for n in ("sys", "ai")}
        self.on_cmd_reply = None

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
            self._thread = threading.Thread(target=self._run, args=(stop_ev,),
                                            name="CenterMonitorBridge", daemon=True)
            self._thread.start()
            return True

    def stop(self):
        with self._lock:
            self._running = False
            self._stop_ev.set()
            thread = self._thread
            board = self._board
        if isinstance(board, _TcpBoard):
            board.close()  # Interrupt a TCP read/write immediately; connect watches stop_ev.
        if thread and thread is not threading.current_thread():
            thread.join(timeout=0.8)
        if thread is None or not thread.is_alive():
            self._close_all()
        # else: the worker closes the ports itself when it exits; start() refuses until then.

    def _close_all(self, keep=()):
        with self._lock:
            board = self._board
            self._close_board()
            if not self._is_open(board):
                self._pause_changed.set()
            for name, side in self._sides.items():
                if name not in keep:
                    self._close_side(side)

    def reconfigure(self, config):
        with self._lock:
            self.config = dict(config)
            if self._running:
                # Keep the worker running. The event also cancels an active TCP open.
                self._reconfigure_ev.set()
                return
            self._sides = {n: self._new_side(n) for n in ("sys", "ai")}
            self._board_error = None
            self._board_dropped = 0
            self._board_buf.clear()

    def status(self):
        with self._lock:
            return {
                "running": self._running,
                "board_connected": bool(not self._board_paused and self._board and self._is_open(self._board)),
                "board_error": self._board_error,
                "board_dropped": self._board_dropped,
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
        if port is not None and str(port).casefold() != str(self.config.get("board", "")).casefold():
            return False
        with self._lock:
            if not self._running:
                return False
            self._board_paused = True
            self._pause_changed.clear()
        if self._pause_changed.wait(timeout=3.0):
            return True
        self.resume_board()
        raise RuntimeError("Timed out closing board port")

    def resume_board(self):
        with self._lock:
            if not self._board_paused:
                return False
            self._board_paused = False
            self._pause_changed.clear()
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

    def _close_board(self):
        self._close_port(self._board)
        self._board = None
        self._board_buf.clear()
        self._board_discard = False

    def _close_side(self, side):
        self._close_port(side["handle"])
        side["handle"] = None
        self._close_client(side)
        self._close_port(side["listener"])
        side["listener"] = None
        side["open"] = False

    def _close_client(self, side):
        self._close_port(side["sock"])
        side["sock"] = None
        side["open"] = False
        side["buffer"].clear()
        side["discard"] = False
        side["outbuf"].clear()
        side["stall"] = None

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
                self._close_all()
                if self._stop_ev is stop_ev:
                    self._running = False

    def _loop(self, stop_ev):
        retry = {"board": 0.0, "sys": 0.0, "ai": 0.0}
        while not stop_ev.is_set():
            if self._reconfigure_ev.is_set():
                with self._lock:
                    # Listeners survive when only board settings changed (PHASE5 §11.4).
                    keep = {n for n, s in self._sides.items()
                            if s["mode"] == "tcp" and self._host_target(n) == ("tcp", s["port"])}
                    self._close_all(keep)
                    self._sides = {n: (self._sides[n] if n in keep else self._new_side(n))
                                   for n in ("sys", "ai")}
                    self._board_error = None
                    self._board_dropped = 0
                    self._reconfigure_ev.clear()
                retry = {"board": 0.0, "sys": 0.0, "ai": 0.0}
            now = time.monotonic()
            if self._board_paused:
                board = self._board
                self._close_port(board)
                if not self._is_open(board):
                    self._board = None
                    self._board_buf.clear()
                    self._board_discard = False
                    self._pause_changed.set()
            if not self._board_paused and self._board is None and now >= retry["board"]:
                try:
                    self._board = self._make_port(self.config.get("board", "COM5"), board=True)
                    self._board_buf.clear()
                    self._board_discard = False
                    self._board_error = None
                except Exception as exc:
                    self._board_error = str(exc)
                    retry["board"] = now + self.reconnect_interval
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
        self._close_board()
        self._board_error = str(exc)
        retry["board"] = time.monotonic() + self.reconnect_interval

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
        return len(data) >= 4096 or waiting > len(data)


