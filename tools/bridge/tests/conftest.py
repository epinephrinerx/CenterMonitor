"""Shared fixtures: fake serial ports (no real COM), config helpers.

Written from docs/specs/PHASE2B.md only (implementation not read).
"""
import http.client
import os
import sys
import threading
import time
import urllib.request
from pathlib import Path

import pytest
import serial

ROOT = Path(__file__).resolve().parents[3]
REAL_OPENER_OPEN = urllib.request.OpenerDirector.open   # for the offline redirect tests
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))


@pytest.fixture(autouse=True)
def _no_real_appdata(tmp_path, monkeypatch):
    """Never touch the real %APPDATA%."""
    monkeypatch.setenv("APPDATA", str(tmp_path / "appdata"))
    monkeypatch.setenv("HOME", str(tmp_path / "home"))
    monkeypatch.setenv("USERPROFILE", str(tmp_path / "home"))


@pytest.fixture(autouse=True)
def _no_network_no_installers(monkeypatch):
    """PHASE7 §12.10: no test reaches the network or starts an installer.

    Code under test may swallow the exception, so any attempt also fails the test at teardown.
    """
    attempts = []

    def blocked(*args, **kwargs):
        attempts.append(repr(args[:2]))
        raise AssertionError("real network / installer launch attempted")

    monkeypatch.setattr(urllib.request, "urlopen", blocked)
    monkeypatch.setattr(urllib.request.OpenerDirector, "open", blocked)
    monkeypatch.setattr(http.client.HTTPConnection, "connect", blocked)      # §14.22(h)
    monkeypatch.setattr(http.client.HTTPSConnection, "connect", blocked)
    monkeypatch.setattr(os, "startfile", blocked, raising=False)
    yield
    assert attempts == []


@pytest.fixture(autouse=True)
def _reset_quitting():
    """PHASE13 §11.15: `quitting` is process-wide; a test that quits must not cancel later flashes."""
    def clear():
        flag = getattr(sys.modules.get("tools.bridge.shutdown"), "quitting", None)
        if flag is not None:
            flag.clear()

    clear()
    yield
    clear()


# ------------------------------------------------------------- shared BridgeUI
# §14.23: creating more than ~120 Tk interpreters on new threads in one process stalls Tcl, so tests
# that are not about UiThread's own lifecycle share one UiThread for the whole session.
@pytest.fixture(scope="session")
def _ui_holder():
    box = {}
    yield box
    if box:
        box["ui"].stop()


def _remember_root(root):
    root._test_rce = root.__dict__.get("report_callback_exception")


def _reset_root(root):
    for child in root.winfo_children():
        if child.winfo_class() == "Toplevel":
            try:
                child.destroy()
            except Exception:
                pass
    if root._test_rce is None:
        root.__dict__.pop("report_callback_exception", None)
    else:
        root.report_callback_exception = root._test_rce


@pytest.fixture
def ui(_ui_holder):
    from test_phase9_ui import make_ui, on_ui
    if not _ui_holder:
        u = make_ui()
        on_ui(u, _remember_root)
        _ui_holder["ui"] = u
    u = _ui_holder["ui"]
    yield u
    on_ui(u, _reset_root)


# ---------------------------------------------------------------- status view
class View(dict):
    """dict with attribute access, so tests work whether status() is a dict or a dataclass."""

    def __getattr__(self, k):
        try:
            return self[k]
        except KeyError as e:
            raise AttributeError(k) from e


def view(d):
    return View({k: (view(v) if isinstance(v, dict) else v) for k, v in d.items()})


def get(obj, *path):
    """Read obj.a.b or obj['a']['b'] transparently."""
    for p in path:
        obj = obj[p] if isinstance(obj, dict) else getattr(obj, p)
    return obj


# ----------------------------------------------------------------- fake ports
class FakeDevice:
    """The 'wire' behind one COM name; persists across open/close cycles."""

    def __init__(self, name):
        self.name = name
        self.lock = threading.Lock()
        self.rx = bytearray()          # bytes the bridge will read
        self.writes = []               # list of bytes objects, one per write() call
        self.available = True          # False -> open() raises SerialException
        self.inject_read_error = None  # one-shot exception raised by next read()
        self.fail_write = None         # persistent exception raised by write()
        self.open_snapshots = []       # attribute values at each open()
        self.open_count = 0
        self.close_count = 0
        self.is_open_now = False

    def feed(self, data: bytes):
        with self.lock:
            self.rx += data

    def written(self) -> bytes:
        with self.lock:
            return b"".join(self.writes)


class FakePort:
    """pyserial-like, created unopened by the factory (spec §2)."""

    def __init__(self, devices, created):
        self._devices = devices
        self.port = None
        self.baudrate = 9600
        self.timeout = None
        self.write_timeout = None
        self.dtr = True     # pyserial default: asserted
        self.rts = True
        self._dev = None
        self._open = False
        created.append(self)

    # pyserial attribute
    @property
    def is_open(self):
        return self._open

    @property
    def in_waiting(self):
        if not self._open:
            raise serial.PortNotOpenError()
        with self._dev.lock:
            return len(self._dev.rx)

    def open(self):
        dev = self._devices.get(self.port)
        if dev is None or not dev.available:
            raise serial.SerialException(f"could not open port {self.port}")
        with dev.lock:
            dev.open_count += 1
            dev.open_snapshots.append(
                dict(port=self.port, baudrate=self.baudrate, timeout=self.timeout,
                     dtr=self.dtr, rts=self.rts))
            dev.is_open_now = True
        self._dev = dev
        self._open = True

    def read(self, n=1):
        if not self._open:
            raise serial.PortNotOpenError()
        dev = self._dev
        with dev.lock:
            if dev.inject_read_error is not None:
                e, dev.inject_read_error = dev.inject_read_error, None
                raise e
            if dev.rx:
                data = bytes(dev.rx[:n])
                del dev.rx[:n]
                return data
        time.sleep(min(self.timeout or 0.01, 0.005))   # emulate short read timeout
        return b""

    def write(self, b):
        if not self._open:
            raise serial.PortNotOpenError()
        dev = self._dev
        with dev.lock:
            if dev.fail_write is not None:
                raise dev.fail_write
            dev.writes.append(bytes(b))
        return len(b)

    def flush(self):
        pass

    def reset_input_buffer(self):
        pass

    def close(self):
        if self._open and self._dev is not None:
            with self._dev.lock:
                self._dev.close_count += 1
                self._dev.is_open_now = False
        self._open = False


class World:
    """A set of fake COM devices + a port_factory taking NO arguments (spec §2)."""

    def __init__(self):
        self.devices = {}
        self.created = []

    def dev(self, name) -> FakeDevice:
        if name not in self.devices:
            self.devices[name] = FakeDevice(name)
        return self.devices[name]

    def factory(self):
        return FakePort(self.devices, self.created)


@pytest.fixture
def world():
    w = World()
    for n in ("COM5", "COM21", "COM23"):
        w.dev(n)
    return w


# ------------------------------------------------------------- config helpers
def make_cfg(tmp_path, **kw):
    """Default config (loaded from a non-existent file) with overrides; type-agnostic."""
    from tools.bridge import config as cfgmod
    c = cfgmod.load(tmp_path / "nope" / "bridge.json")
    for k, v in kw.items():
        if isinstance(c, dict):
            c[k] = v
        else:
            setattr(c, k, v)
    return c


def wait_for(cond, timeout=3.0, step=0.002):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if cond():
            return True
        time.sleep(step)
    return cond()


@pytest.fixture
def running(world, tmp_path):
    """Factory fixture: start a Bridge on the fake world; auto-stop at teardown."""
    from tools.bridge import core
    started = []

    def _start(board="COM5", sys_="COM21", ai="COM23", interval=0.02, start=True):
        cfg = make_cfg(tmp_path, board=board, sys=sys_, ai=ai, host_mode="serial")
        b = core.Bridge(cfg, port_factory=world.factory, reconnect_interval=interval)
        started.append(b)
        if start:
            b.start()
        return b

    yield _start
    for b in started:
        try:
            b.stop()
        except Exception:
            pass
