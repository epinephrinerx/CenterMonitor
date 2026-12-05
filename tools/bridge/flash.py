"""Firmware validation and isolated esptool process management."""
import hashlib
import codecs
import re
from pathlib import Path
import subprocess
import sys
import threading


class FlashError(ValueError):
    pass


_OFFSETS = {0x1000, 0x8000, 0xE000, 0x10000}
_LIMITS = {0x1000: 0x7000, 0x8000: 0x1000, 0xE000: 0x2000, 0x10000: 0x140000}

def _offset(value):
    if not isinstance(value, str) or not re.fullmatch(r"0[xX][0-9a-fA-F]+", value):
        raise FlashError(f"Invalid hexadecimal flash offset: {value!r}")
    offset = int(value, 16)
    if offset not in _OFFSETS:
        raise FlashError(f"Forbidden flash offset: {value}")
    return offset


def _sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def load_manifest(path):
    root = Path(path)
    if root.is_file():
        if root.suffix.casefold() != ".bin":
            raise FlashError("Firmware file must be a .bin")
        try:
            size = root.stat().st_size
            checksum = _sha256(root)
        except OSError as exc:
            raise FlashError(f"Cannot read firmware: {exc}") from exc
        if size <= 0 or size > _LIMITS[0x10000]:
            raise FlashError("Firmware size must be between 1 byte and 0x140000 bytes")
        return {"version": "single", "chip": "esp32", "flash_mode": "dio",
                "flash_freq": "40m", "flash_size": "4MB", "parts": [
                    {"offset": "0x10000", "file": root.name, "sha256": checksum}]}
    try:
        import json
        manifest = json.loads((root / "manifest.json").read_text(encoding="utf-8"))
    except (OSError, UnicodeError, ValueError) as exc:
        raise FlashError(f"Cannot read manifest: {exc}") from exc
    if not isinstance(manifest, dict) or not isinstance(manifest.get("parts"), list):
        raise FlashError("Manifest must contain a parts list")
    if manifest.get("chip") != "esp32":
        raise FlashError("Manifest chip must be esp32")
    ranges = []
    for part in manifest["parts"]:
        try:
            offset = _offset(part["offset"])
            name = part["file"]
            expected = part["sha256"]
            if (not isinstance(name, str) or not name or "/" in name or "\\" in name
                    or ".." in name or Path(name).is_absolute()):
                raise FlashError(f"Invalid firmware filename: {name!r}")
            file_path = (root / name).resolve()
            if file_path.parent != root.resolve() or not file_path.is_file():
                raise FlashError(f"Firmware file is missing or invalid: {name}")
            size = file_path.stat().st_size
            if offset not in _OFFSETS:
                raise FlashError(f"Forbidden flash offset: {part['offset']}")
            if size <= 0 or size > _LIMITS[offset]:
                raise FlashError(f"Invalid size for {name}")
            end = offset + size
            if offset < 0xE000 and end > 0x9000:
                raise FlashError(f"Flash range for {name} overlaps reserved NVS")
            if any(offset < old_end and old_start < end for old_start, old_end in ranges):
                raise FlashError(f"Flash range for {name} overlaps another part")
            ranges.append((offset, end))
            if _sha256(file_path).casefold() != str(expected).casefold():
                raise FlashError(f"SHA256 mismatch: {name}")
        except (KeyError, TypeError, ValueError, OSError) as exc:
            if isinstance(exc, FlashError):
                raise
            raise FlashError(f"Invalid manifest part: {exc}") from exc
    if not manifest["parts"]:
        raise FlashError("Manifest has no firmware parts")
    return manifest


def esptool_args(manifest, directory, port, baud=460800):
    args = ["--chip", str(manifest.get("chip", "esp32")), "--port", str(port),
            "--baud", str(baud), "--before", "default-reset", "--after", "hard-reset",
            "write-flash", "--flash-mode", str(manifest.get("flash_mode", "dio")),
            "--flash-freq", str(manifest.get("flash_freq", "40m")),
            "--flash-size", str(manifest.get("flash_size", "4MB"))]
    for part in sorted(manifest["parts"], key=lambda item: _offset(item["offset"])):
        args.extend((hex(_offset(part["offset"])), str(Path(directory) / part["file"])))
    return args


def _default_runner(args):
    if getattr(sys, "frozen", False):
        command = [sys.executable, "--esptool-worker", *args]
    else:
        command = [sys.executable, "-m", "esptool", *args]
    flags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
    return subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            creationflags=flags)


def _port_from_args(args):
    try:
        return str(args[args.index("--port") + 1])
    except (ValueError, IndexError):
        return "unknown"


def run_flash(args, on_line, runner=None, timeout=120):
    runner = runner or _default_runner
    process = None
    lines = []
    reader_error = []

    def emit(line):
        # UI/log callbacks must never interrupt pipe draining or process cleanup.
        try:
            on_line(line)
        except BaseException:
            pass

    try:
        process = runner(list(args))
        def read_output():
            decoder = codecs.getincrementaldecoder("utf-8")(errors="replace")
            pending = ""
            try:
                while True:
                    chunk = process.stdout.read(1)
                    if not chunk:
                        break
                    text = decoder.decode(chunk) if isinstance(chunk, bytes) else chunk
                    for char in text:
                        if char in "\r\n":
                            if pending:
                                lines.append(pending)
                                emit(pending)
                                pending = ""
                        else:
                            pending += char
                pending += decoder.decode(b"", final=True)
                if pending:
                    lines.append(pending)
                    emit(pending)
            except BaseException as exc:
                reader_error.append(exc)
        reader = threading.Thread(target=read_output, name="EsptoolOutput", daemon=True)
        reader.start()
        try:
            result = process.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=3)
            reader.join(timeout=2)
            emit(f"Flash timed out after {timeout} seconds")
            return False
        reader.join(timeout=2)
        if reader_error:
            raise reader_error[0]
        if result == 0:
            return True
        combined = "\n".join(lines).casefold()
        if "filenotfounderror" in combined:
            emit(f"Port {_port_from_args(args)} not found — check the cable")
        elif ("could not open port" in combined or "permissionerror" in combined
                or "access is denied" in combined):
            emit(f"Port {_port_from_args(args)} is busy — close other programs using it")
        return False
    except BaseException as exc:
        if process is not None:
            try:
                if process.poll() is None:
                    process.kill()
                process.wait(timeout=3)
            except BaseException:
                pass
        message = str(exc) or exc.__class__.__name__
        if isinstance(exc, PermissionError):
            message = "PermissionError: " + message
        if isinstance(exc, FileNotFoundError) or "filenotfounderror" in message.casefold():
            emit(f"Port {_port_from_args(args)} not found — check the cable")
        elif any(word in message.casefold() for word in ("could not open port", "permissionerror", "access is denied")):
            emit(f"Port {_port_from_args(args)} is busy — close other programs using it")
        else:
            emit(message)
        return False
