"""PHASE3 §4.1, §6, §11.1 / §11.5: flash.py (manifest, esptool args, run_flash with injected runner).

Written from docs/specs/PHASE3.md only (implementation not read).

ASSUMED NAMES (spec leaves open; Coding Owner to rule):
- flash.FlashError, flash.load_manifest, flash.esptool_args, flash.run_flash
- load_manifest(path) also accepts a single .bin FILE path (-> one part @0x10000, firmware limits);
  esptool_args(manifest, parent_dir_of_bin, port) then yields <dir>/<name>.
- runner contract: runner(args: list[str]) -> Popen-like with .stdout (binary, read(n)),
  .poll(), .wait(timeout=None), .kill(), .returncode. `args` are the esptool args (may be prefixed by
  an interpreter command; we only require they END with the given args).
"""
import hashlib
import io
import json
import os
import subprocess
import threading
import time

import pytest

from tools.bridge import flash

OFFS = {"bootloader.bin": "0x1000", "partitions.bin": "0x8000",
        "boot_app0.bin": "0xe000", "firmware.bin": "0x10000"}


def sha(b):
    return hashlib.sha256(b).hexdigest()


def make_fw(d, sizes=None, order=None, **over):
    """Write a firmware dir with manifest.json; returns manifest dict written."""
    sizes = sizes or {}
    parts = []
    for name, off in OFFS.items():
        data = bytes([len(name)]) * sizes.get(name, 64)
        (d / name).write_bytes(data)
        parts.append({"offset": off, "file": name, "sha256": sha(data)})
    if order:
        parts = [parts[i] for i in order]
    m = {"version": "0.1.0", "chip": "esp32", "flash_mode": "dio", "flash_freq": "40m",
         "flash_size": "4MB", "parts": parts}
    m.update(over)
    (d / "manifest.json").write_text(json.dumps(m), encoding="utf-8")
    return m


def write_manifest(d, m):
    (d / "manifest.json").write_text(json.dumps(m), encoding="utf-8")


# ------------------------------------------------------------ load_manifest
def test_load_manifest_ok(tmp_path):
    make_fw(tmp_path)
    m = flash.load_manifest(tmp_path)
    assert m["version"] == "0.1.0"
    assert {p["offset"] for p in m["parts"]} == set(OFFS.values())


def test_load_manifest_accepts_str_dir(tmp_path):
    make_fw(tmp_path)
    assert flash.load_manifest(str(tmp_path))["chip"] == "esp32"


def test_missing_manifest_file(tmp_path):
    with pytest.raises(flash.FlashError):
        flash.load_manifest(tmp_path)


def test_malformed_manifest_json(tmp_path):
    (tmp_path / "manifest.json").write_text("{not json")
    with pytest.raises(flash.FlashError):
        flash.load_manifest(tmp_path)


def test_missing_part_file(tmp_path):
    make_fw(tmp_path)
    (tmp_path / "partitions.bin").unlink()
    with pytest.raises(flash.FlashError) as e:
        flash.load_manifest(tmp_path)
    assert "partitions.bin" in str(e.value)


def test_bad_sha256(tmp_path):
    m = make_fw(tmp_path)
    m["parts"][3]["sha256"] = "0" * 64
    write_manifest(tmp_path, m)
    with pytest.raises(flash.FlashError) as e:
        flash.load_manifest(tmp_path)
    assert "firmware.bin" in str(e.value) or "sha" in str(e.value).lower()


def test_file_changed_after_manifest(tmp_path):
    make_fw(tmp_path)
    (tmp_path / "bootloader.bin").write_bytes(b"tampered")
    with pytest.raises(flash.FlashError):
        flash.load_manifest(tmp_path)


@pytest.mark.parametrize("bad", ["0x9000", "0xa000", "0xd000", "0xdfff", "0x0", "0x2000", "0x20000"])
def test_forbidden_offsets(tmp_path, bad):
    m = make_fw(tmp_path)
    m["parts"][1]["offset"] = bad
    write_manifest(tmp_path, m)
    with pytest.raises(flash.FlashError):
        flash.load_manifest(tmp_path)


def test_extra_part_at_nvs_offset(tmp_path):
    m = make_fw(tmp_path)
    data = b"x" * 16
    (tmp_path / "nvs.bin").write_bytes(data)
    m["parts"].append({"offset": "0x9000", "file": "nvs.bin", "sha256": sha(data)})
    write_manifest(tmp_path, m)
    with pytest.raises(flash.FlashError):
        flash.load_manifest(tmp_path)


def test_duplicate_offset_rejected(tmp_path):
    m = make_fw(tmp_path)
    m["parts"][1]["offset"] = "0x1000"      # partitions on top of bootloader
    write_manifest(tmp_path, m)
    with pytest.raises(flash.FlashError):
        flash.load_manifest(tmp_path)


@pytest.mark.parametrize("name,ok,bad", [
    ("bootloader.bin", 0x7000, 0x7001),
    ("partitions.bin", 0x1000, 0x1001),
    ("boot_app0.bin", 0x2000, 0x2001),
    ("firmware.bin", 0x140000, 0x140001),
])
def test_size_limits(tmp_path, name, ok, bad):
    make_fw(tmp_path, sizes={name: ok})
    flash.load_manifest(tmp_path)                       # at the limit passes
    make_fw(tmp_path, sizes={name: bad})
    with pytest.raises(flash.FlashError):
        flash.load_manifest(tmp_path)


def test_empty_firmware_rejected(tmp_path):
    make_fw(tmp_path, sizes={"firmware.bin": 0})
    with pytest.raises(flash.FlashError):
        flash.load_manifest(tmp_path)


def test_single_bin_goes_to_0x10000(tmp_path):
    b = tmp_path / "my app.bin"
    b.write_bytes(b"\xe9" * 1000)
    m = flash.load_manifest(b)
    assert [p["offset"].lower() for p in m["parts"]] == ["0x10000"]
    args = flash.esptool_args(m, tmp_path, "COM5")
    assert args[-2].lower() == "0x10000"
    assert os.path.basename(args[-1]) == "my app.bin"
    assert "0x1000" not in args and "0x8000" not in args and "0xe000" not in args


def test_single_bin_uses_firmware_limits(tmp_path):
    ok = tmp_path / "ok.bin"
    ok.write_bytes(b"1" * 0x140000)
    flash.load_manifest(ok)
    big = tmp_path / "big.bin"
    big.write_bytes(b"1" * 0x140001)
    with pytest.raises(flash.FlashError):
        flash.load_manifest(big)
    empty = tmp_path / "empty.bin"
    empty.write_bytes(b"")
    with pytest.raises(flash.FlashError):
        flash.load_manifest(empty)


# ------------------------------------------------------------- esptool_args
def test_esptool_args_exact(tmp_path):
    make_fw(tmp_path)
    m = flash.load_manifest(tmp_path)
    a = flash.esptool_args(m, tmp_path, "COM7")
    head = ["--chip", "esp32", "--port", "COM7", "--baud", "460800",
            "--before", "default-reset", "--after", "hard-reset", "write-flash",
            "--flash-mode", "dio", "--flash-freq", "40m", "--flash-size", "4MB"]
    assert a[:len(head)] == head
    tail = a[len(head):]
    assert tail[0::2] == ["0x1000", "0x8000", "0xe000", "0x10000"]
    assert [os.path.basename(p) for p in tail[1::2]] == [
        "bootloader.bin", "partitions.bin", "boot_app0.bin", "firmware.bin"]
    assert all(os.path.normpath(os.path.dirname(p)) == os.path.normpath(str(tmp_path)) for p in tail[1::2])


def test_esptool_args_sorted_by_offset_even_if_manifest_is_not(tmp_path):
    make_fw(tmp_path, order=[3, 1, 0, 2])
    m = flash.load_manifest(tmp_path)
    tail = flash.esptool_args(m, tmp_path, "COM7")[17:]
    assert tail[0::2] == ["0x1000", "0x8000", "0xe000", "0x10000"]


def test_esptool_args_custom_baud_and_manifest_flash_params(tmp_path):
    make_fw(tmp_path, flash_mode="qio", flash_freq="80m", flash_size="8MB")
    m = flash.load_manifest(tmp_path)
    a = flash.esptool_args(m, tmp_path, "COM9", baud=921600)
    assert a[a.index("--baud") + 1] == "921600"
    assert a[a.index("--flash-mode") + 1] == "qio"
    assert a[a.index("--flash-freq") + 1] == "80m"
    assert a[a.index("--flash-size") + 1] == "8MB"


def test_esptool_args_never_erase_and_v5_hyphenated(tmp_path):
    make_fw(tmp_path)
    a = flash.esptool_args(flash.load_manifest(tmp_path), tmp_path, "COM5")
    non_path = [x for x in a if not os.path.isabs(x) and not x.lower().endswith(".bin")]
    assert "erase" not in " ".join(non_path)
    assert "erase-flash" not in a and "--erase-all" not in a
    assert "write-flash" in a and "write_flash" not in a
    assert not any(x.startswith("--") and "_" in x for x in a)
    assert all(isinstance(x, str) for x in a)


# ---------------------------------------------------------------- run_flash
class FakeProc:
    def __init__(self, out=b"", rc=0, hang=False):
        self.stdout = _Stdout(self, out)
        self._rc = rc
        self.hang = hang
        self.killed = False
        self.returncode = None if hang else rc
        self._done = threading.Event()
        if not hang:
            self._done.set()

    def poll(self):
        return self.returncode if self._done.is_set() else None

    def wait(self, timeout=None):
        if not self._done.wait(timeout):
            raise subprocess.TimeoutExpired("fake", timeout)
        return self.returncode

    def kill(self):
        self.killed = True
        self.returncode = -9
        self._done.set()

    terminate = kill


class _Stdout:
    def __init__(self, proc, data):
        self._p = proc
        self._b = io.BytesIO(data)

    def read(self, n=-1):
        d = self._b.read(n)
        if d or not self._p.hang:
            return d
        self._p._done.wait(30)      # hang until killed
        return b""

    read1 = read

    def readline(self):
        d = self._b.readline()
        if d or not self._p.hang:
            return d
        self._p._done.wait(30)
        return b""

    def __iter__(self):
        while True:
            l = self.readline()
            if not l:
                return
            yield l

    def close(self):
        pass


def runner_for(proc, calls=None):
    def runner(args, *a, **k):
        if calls is not None:
            calls.append(list(args))
        return proc
    return runner


ARGS = ["--chip", "esp32", "--port", "COM7", "write-flash", "0x10000", "x.bin"]


def test_run_flash_success_lines_split_on_cr_and_lf():
    lines = []
    calls = []
    p = FakeProc(b"Connecting...\nWriting 10%\rWriting 50%\rWriting 100%\r\nHard resetting\n", rc=0)
    assert flash.run_flash(ARGS, lines.append, runner=runner_for(p, calls)) is True
    assert lines == ["Connecting...", "Writing 10%", "Writing 50%", "Writing 100%", "Hard resetting"]
    assert calls and calls[0][-len(ARGS):] == ARGS


def test_run_flash_nonzero_exit_is_false():
    lines = []
    p = FakeProc(b"A fatal error occurred: something\n", rc=2)
    assert flash.run_flash(ARGS, lines.append, runner=runner_for(p)) is False
    assert "A fatal error occurred: something" in lines
    assert not any("busy" in l for l in lines)


def test_run_flash_runner_raises_is_false():
    lines = []

    def boom(args, *a, **k):
        raise RuntimeError("no exe")

    assert flash.run_flash(ARGS, lines.append, runner=boom) is False


def test_run_flash_on_line_raising_does_not_crash_or_hang():
    def bad(l):
        raise ValueError("ui gone")
    p = FakeProc(b"a\nb\n", rc=0)
    r = flash.run_flash(ARGS, bad, runner=runner_for(p))
    assert r in (True, False)


@pytest.mark.parametrize("msg", [
    "A fatal error occurred: Could not open port COM7: could not open port 'COM7'",
    "PermissionError(13, 'Access is denied.', None, 5)",
    "serial.serialutil.SerialException: could not open port 'COM7': PermissionError(13, ...)",
])
def test_run_flash_port_busy_last_line_names_port(msg):
    lines = []
    p = FakeProc(msg.encode() + b"\n", rc=2)
    assert flash.run_flash(ARGS, lines.append, runner=runner_for(p)) is False
    assert lines[-1] == "Port COM7 is busy \u2014 close other programs using it"


def test_run_flash_busy_port_name_comes_from_args_not_output():
    lines = []
    p = FakeProc(b"could not open port\n", rc=1)
    args = ["--chip", "esp32", "--port", "COM33", "write-flash"]
    assert flash.run_flash(args, lines.append, runner=runner_for(p)) is False
    assert lines[-1] == "Port COM33 is busy \u2014 close other programs using it"


def test_run_flash_timeout_kills_and_fails():
    lines = []
    p = FakeProc(b"Connecting....\n", hang=True)
    t0 = time.monotonic()
    r = flash.run_flash(ARGS, lines.append, runner=runner_for(p), timeout=0.3)
    dt = time.monotonic() - t0
    assert r is False
    assert p.killed is True
    assert 0.2 <= dt < 5


def test_run_flash_fast_finish_not_killed():
    p = FakeProc(b"ok\n", rc=0)
    assert flash.run_flash(ARGS, lambda l: None, runner=runner_for(p), timeout=5) is True
    assert p.killed is False


# ------------------------------------------------ Inspector B additions (§11.16 etc.)
@pytest.mark.parametrize("msg", ["could not open port", "PermissionError", "Access is denied"])
def test_each_busy_marker_alone_triggers_busy_line(msg):
    lines = []
    p = FakeProc(("xx " + msg + " yy\n").encode(), rc=2)
    assert flash.run_flash(ARGS, lines.append, runner=runner_for(p)) is False
    assert lines[-1] == "Port COM7 is busy — close other programs using it"


def test_unterminated_final_line_is_delivered():
    lines = []
    p = FakeProc(b"first\nlast without newline", rc=0)
    assert flash.run_flash(ARGS, lines.append, runner=runner_for(p)) is True
    assert lines == ["first", "last without newline"]


def test_timeout_emits_a_line():
    lines = []
    p = FakeProc(b"", hang=True)
    assert flash.run_flash(ARGS, lines.append, runner=runner_for(p), timeout=0.2) is False
    assert p.killed and len(lines) >= 1


def test_runner_raising_delivers_a_line():
    lines = []

    def boom(args, *a, **k):
        raise RuntimeError("no exe")

    assert flash.run_flash(ARGS, lines.append, runner=boom) is False
    assert len(lines) >= 1


@pytest.mark.parametrize("file", ["../evil.bin", "sub/x.bin", "sub" + chr(92) + "x.bin", ".." + chr(92) + "x.bin", "..", "."])
def test_part_file_must_be_bare_name(tmp_path, file):
    m = make_fw(tmp_path)
    (tmp_path.parent / "evil.bin").write_bytes(b"1" * 16)
    m["parts"][3]["file"] = file
    m["parts"][3]["sha256"] = sha(b"1" * 16)
    write_manifest(tmp_path, m)
    with pytest.raises(flash.FlashError):
        flash.load_manifest(tmp_path)


def test_part_file_absolute_path_rejected(tmp_path):
    m = make_fw(tmp_path)
    outside = tmp_path.parent / "abs_evil.bin"
    outside.write_bytes(b"1" * 16)
    m["parts"][3]["file"] = str(outside)
    m["parts"][3]["sha256"] = sha(b"1" * 16)
    write_manifest(tmp_path, m)
    with pytest.raises(flash.FlashError):
        flash.load_manifest(tmp_path)


def test_empty_parts_rejected(tmp_path):
    make_fw(tmp_path, parts=[])
    with pytest.raises(flash.FlashError):
        flash.load_manifest(tmp_path)


@pytest.mark.parametrize("chip", ["esp32s3", "esp32c3", "", "ESP32x"])
def test_chip_must_be_esp32(tmp_path, chip):
    make_fw(tmp_path, chip=chip)
    with pytest.raises(flash.FlashError):
        flash.load_manifest(tmp_path)


@pytest.mark.parametrize("name", ["app.elf", "app", "app.bin.txt"])
def test_single_file_must_end_with_bin(tmp_path, name):
    f = tmp_path / name
    f.write_bytes(b"\xe9" * 100)
    with pytest.raises(flash.FlashError):
        flash.load_manifest(f)


# ------------------------------------------------------------ default runner
@pytest.fixture
def popen_spy(monkeypatch):
    seen = {}

    def fake_popen(cmd, *a, **k):
        seen["cmd"], seen["kw"] = list(cmd), k
        return FakeProc(b"ok\n", rc=0)

    monkeypatch.setattr(subprocess, "Popen", fake_popen)
    return seen


def test_default_runner_frozen_uses_esptool_worker(monkeypatch, popen_spy):
    import sys
    monkeypatch.setattr(sys, "frozen", True, raising=False)
    assert flash.run_flash(ARGS, lambda l: None) is True
    assert popen_spy["cmd"] == [sys.executable, "--esptool-worker", *ARGS]


def test_default_runner_python_uses_dash_m_esptool(monkeypatch, popen_spy):
    import sys
    monkeypatch.delattr(sys, "frozen", raising=False)
    assert flash.run_flash(ARGS, lambda l: None) is True
    assert popen_spy["cmd"] == [sys.executable, "-m", "esptool", *ARGS]


def test_default_runner_flags(monkeypatch, popen_spy):
    import sys
    monkeypatch.delattr(sys, "frozen", raising=False)
    flash.run_flash(ARGS, lambda l: None)
    kw = popen_spy["kw"]
    assert kw.get("creationflags", 0) & getattr(subprocess, "CREATE_NO_WINDOW", 0x08000000)
    assert kw.get("stdout") == subprocess.PIPE
    assert kw.get("stderr") in (subprocess.STDOUT, -2)
