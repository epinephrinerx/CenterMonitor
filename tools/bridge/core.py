import threading
import time

try:
    import serial
except ImportError:  # Keep --help usable before optional runtime dependencies are installed.
    serial = None

from .routing import route_reply

LIMIT = 16384
READ_TIMEOUT = 0.03
WRITE_TIMEOUT = 0.3
BOARD_WRITE_TIMEOUT = 2.0
ACTIVE_WINDOW = 120


def _missing_serial():
    raise RuntimeError("pyserial is required to run the bridge; install tools/bridge/requirements.txt")


def _get(obj, key, default=None):
    return obj.get(key, default) if isinstance(obj, dict) else getattr(obj, key, default)


def is_active(side, now):
    """Spec §5: open, has received a line, and the last one is at most 120 s old."""
    last_rx = _get(side, "last_rx")
    return bool(_get(side, "open", False)) and last_rx is not None and now - last_rx <= ACTIVE_WINDOW


def overall_color(status, now):
    if not _get(status, "running", False) or not _get(status, "board_connected", False):
        return "red"
    configured = []
    for name in ("sys", "ai"):
        side = _get(status, name, {})
        if _get(side, "port", ""):
            configured.append(side)
    if configured and all(is_active(s, now) for s in configured):
        return "green"
    return "yellow"


class Bridge:
    def __init__(self, config, port_factory=None, reconnect_interval=2.0):
        self.config = dict(config) if isinstance(config, dict) else {
            k: getattr(config, k) for k in ("board", "sys", "ai") if hasattr(config, k)}
        self.port_factory = port_factory or (serial.Serial if serial is not None else _missing_serial)
        self.reconnect_interval = reconnect_interval
        self._lock = threading.RLock()
        self._board_write_lock = threading.Lock()
        self._stop_ev = threading.Event()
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

    def _new_side(self, name):
        return dict(port=self.config.get(name, "") or "", open=False, error=None,
                    lines_in=0, lines_out=0, dropped=0, last_rx=None,
                    handle=None, buffer=bytearray(), discard=False)

    def start(self):
        """Start the worker. Returns False if the previous worker is still alive (refused)."""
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
        if thread and thread is not threading.current_thread():
            thread.join(timeout=0.8)
        if thread is None or not thread.is_alive():
            self._close_all()
        # else: the worker closes the ports itself when it exits; start() refuses until then.

    def _close_all(self):
        with self._lock:
            board = self._board
            self._close_board()
            if not self._is_open(board):
                self._pause_changed.set()
            for side in self._sides.values():
                self._close_side(side)

    def reconfigure(self, config):
        was_running = self.status()["running"]
        self.stop()
        thread = self._thread
        if thread is not None and thread.is_alive() and thread is not threading.current_thread():
            raise RuntimeError("bridge worker is still stopping; try again")
        self.config = dict(config)
        with self._lock:
            self._sides = {n: self._new_side(n) for n in ("sys", "ai")}
            self._board_error = None
            self._board_dropped = 0
            self._board_buf.clear()
        if was_running and not self.start():
            raise RuntimeError("bridge could not be restarted")

    def status(self):
        with self._lock:
            return {
                "running": self._running,
                "board_connected": bool(not self._board_paused and self._board and self._is_open(self._board)),
                "board_error": self._board_error,
                "board_dropped": self._board_dropped,
                **{name: {k: (v if k not in ("handle", "buffer", "discard") else None)
                          for k, v in side.items() if k not in ("handle", "buffer", "discard")}
                   for name, side in self._sides.items()},
            }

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
        side["open"] = False
        side["buffer"].clear()
        side["discard"] = False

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
            for name, side in self._sides.items():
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
        if self._board_paused:
            return
        port = self._board
        if port is None:
            return
        try:
            waiting = port.in_waiting
            # A timed read also detects disconnects while the port is idle.
            data = port.read(max(1, min(waiting, 4096)))
        except Exception as exc:
            self._failed_board(exc, retry)
            return
        for byte in data:
            if byte == 10:
                if self._board_discard:
                    self._board_dropped += 1
                else:
                    line = bytes(self._board_buf) + b"\n"
                    name = route_reply(line)
                    side = self._sides[name]
                    host = side["handle"]
                    if host is not None and self._is_open(host):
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


