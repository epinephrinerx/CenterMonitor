"""Auto-detection of the CenterMonitor USB board port (PHASE6)."""

import time

PONG = b"pong aimonitor-cyd 1"
PROBE_TIMEOUT = 1.0
ENUM_INTERVAL = 2.0
NEW_PORT_DELAY = 3.0
RESCAN_INTERVAL = 30.0
MAX_LINE = 4096

_PROBE_READ_TIMEOUT = 0.05
_PROBE_WRITE_TIMEOUT = 0.5
_PRIORITY_VIDS = (0x1A86, 0x10C4)


def _close_port(port):
    if port is not None:
        try:
            port.close()
        except Exception:
            pass


def _sort_key(port, last_cf):
    device = port.device
    dev_cf = device.casefold()
    if last_cf and dev_cf == last_cf:
        group = 0
    elif port.vid in _PRIORITY_VIDS:
        group = 1
    else:
        group = 2
    upper = device.upper()
    if upper.startswith("COM") and upper[3:].isdigit():
        return (group, 0, int(upper[3:]), dev_cf)
    return (group, 1, 0, dev_cf)


def candidates(ports, exclude=(), last=None):
    """Filter and order USB serial ports for probing."""
    excluded = {str(x).strip().casefold() for x in exclude if x and str(x).strip()}
    last_cf = str(last).strip().casefold() if last and str(last).strip() else None
    eligible = []
    seen = set()
    for port in ports:
        device = getattr(port, "device", None)
        if not device or getattr(port, "vid", None) is None:
            continue
        desc = (getattr(port, "description", None) or "").casefold()
        hwid = (getattr(port, "hwid", None) or "").casefold()
        if "com0com" in desc or "com0com" in hwid:
            continue
        dev_cf = device.strip().casefold()
        if dev_cf in excluded or dev_cf in seen:
            continue
        seen.add(dev_cf)
        eligible.append(port)
    eligible.sort(key=lambda p: _sort_key(p, last_cf))
    return [p.device for p in eligible]


def probe(device, port_factory, timeout=PROBE_TIMEOUT, cancel=None):
    """Open device, send ping, and return (handle, leftover) on valid pong or None."""
    if cancel is not None and cancel.is_set():
        return None
    port = None
    try:
        port = port_factory()
        port.port = device
        port.baudrate = 115200
        port.timeout = min(_PROBE_READ_TIMEOUT, max(0.001, timeout))
        port.write_timeout = _PROBE_WRITE_TIMEOUT
        port.dtr = False
        port.rts = False
        port.open()
    except Exception:
        _close_port(port)
        return None

    if cancel is not None and cancel.is_set():
        _close_port(port)
        return None

    try:
        if hasattr(port, "reset_input_buffer"):
            port.reset_input_buffer()
        port.write(b"ping\n")
        deadline = time.monotonic() + timeout
        buf = bytearray()
        discard = False
        while True:
            if cancel is not None and cancel.is_set():
                _close_port(port)
                return None
            if time.monotonic() >= deadline:
                break
            waiting = getattr(port, "in_waiting", 0)
            data = port.read(max(1, min(waiting, 4096)))
            if not data:
                continue
            for idx, byte in enumerate(data):
                if byte == 10:
                    if discard:
                        discard = False
                        buf.clear()
                    else:
                        line = bytes(buf)
                        buf.clear()
                        if line.strip(b" \t\r\n") == PONG:
                            if cancel is not None and cancel.is_set():
                                _close_port(port)
                                return None
                            return (port, bytes(data[idx + 1:]))
                elif not discard:
                    buf.append(byte)
                    if len(buf) > MAX_LINE:
                        buf.clear()
                        discard = True
    except Exception:
        pass

    _close_port(port)
    return None


def find_board(ports, port_factory, exclude=(), last=None, timeout=PROBE_TIMEOUT, cancel=None):
    """Probe candidate ports in order and return (device, handle, leftover) or None."""
    for device in candidates(ports, exclude=exclude, last=last):
        if cancel is not None and cancel.is_set():
            return None
        result = probe(device, port_factory, timeout=timeout, cancel=cancel)
        if result is not None:
            handle, leftover = result
            return (device, handle, leftover)
    return None
