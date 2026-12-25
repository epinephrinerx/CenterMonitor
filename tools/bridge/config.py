import json
import os
from pathlib import Path

DEFAULTS = {"board": "auto", "sys": "COM21", "ai": "COM23", "autostart": True,
            "board_mode": "usb", "board_host": "centermonitor.local", "board_tcp_port": 7777,
            "host_mode": "tcp", "sys_tcp_port": 7781, "ai_tcp_port": 7782,
            "update_check": True}


def _default_path():
    base = os.environ.get("APPDATA")
    if not base:
        base = str(Path.home() / "AppData" / "Roaming")
    return Path(base) / "CenterMonitor" / "bridge.json"


def _programdata_defaults_path():
    base = os.environ.get("ProgramData") or os.environ.get("PROGRAMDATA")
    return Path(base) / "CenterMonitor" / "defaults.json" if base else None


def load(path=None, defaults_path=None):
    result = dict(DEFAULTS)
    target = Path(path) if path is not None else _default_path()
    try:
        data = json.loads(target.read_text(encoding="utf-8-sig"))
        if isinstance(data, dict):
            return _merge(result, data)
        return result
    except FileNotFoundError:
        pass
    except (OSError, UnicodeError, json.JSONDecodeError):
        return result
    fallback = defaults_path
    if fallback is None and path is None:
        fallback = _programdata_defaults_path()
    if fallback is not None:
        try:
            data = json.loads(Path(fallback).read_text(encoding="utf-8-sig"))
            if isinstance(data, dict):
                return _merge(result, data)
        except (OSError, UnicodeError, json.JSONDecodeError):
            pass
    return result


def _valid_port(value):
    return isinstance(value, int) and not isinstance(value, bool) and 1 <= value <= 65535


def _fix_host(data):
    """Normalise host_mode and the sys/ai TCP ports (PHASE5 §2, §11.7)."""
    if data.get("host_mode") not in ("tcp", "serial"):
        data["host_mode"] = "tcp"
    for key in ("sys_tcp_port", "ai_tcp_port"):
        if not _valid_port(data.get(key)):
            data[key] = DEFAULTS[key]
    if data["sys_tcp_port"] == data["ai_tcp_port"]:
        data["sys_tcp_port"], data["ai_tcp_port"] = DEFAULTS["sys_tcp_port"], DEFAULTS["ai_tcp_port"]
    return data


def _normalize_board(value):
    if not isinstance(value, str):
        return DEFAULTS["board"]
    stripped = value.strip()
    if not stripped or stripped.casefold() == "auto":
        return "auto"
    return value


def _merge(result, data):
    merged = dict(result)
    if isinstance(data.get("board"), str):
        merged["board"] = _normalize_board(data["board"])
    for key in ("sys", "ai"):
        if isinstance(data.get(key), str):
            merged[key] = data[key]
    if isinstance(data.get("autostart"), bool):
        merged["autostart"] = data["autostart"]
    if isinstance(data.get("update_check"), bool):
        merged["update_check"] = data["update_check"]
    if data.get("board_mode") in ("usb", "wifi"):
        merged["board_mode"] = data["board_mode"]
    if isinstance(data.get("board_host"), str):
        merged["board_host"] = data["board_host"]
    port = data.get("board_tcp_port")
    if isinstance(port, int) and not isinstance(port, bool) and 1 <= port <= 65535:
        merged["board_tcp_port"] = port
    for key in ("host_mode", "sys_tcp_port", "ai_tcp_port"):
        if key in data:
            merged[key] = data[key]
    return _fix_host(merged)


def save(cfg, path=None):
    target = Path(path) if path is not None else _default_path()
    data = {key: (cfg.get(key, default) if isinstance(cfg, dict) else getattr(cfg, key, default))
            for key, default in DEFAULTS.items()}
    data["board"] = _normalize_board(data["board"])
    data["board_mode"] = data["board_mode"] if data["board_mode"] in ("usb", "wifi") else "usb"
    data["board_host"] = data["board_host"] if isinstance(data["board_host"], str) else "centermonitor.local"
    if not isinstance(data["board_tcp_port"], int) or isinstance(data["board_tcp_port"], bool) or not 1 <= data["board_tcp_port"] <= 65535:
        data["board_tcp_port"] = 7777
    if not isinstance(data["update_check"], bool):
        data["update_check"] = True
    _fix_host(data)
    target.parent.mkdir(parents=True, exist_ok=True)
    text = json.dumps(data, ensure_ascii=False, indent=2) + "\n"
    tmp = target.with_name(target.name + ".tmp")
    try:
        tmp.write_text(text, encoding="utf-8")
        os.replace(tmp, target)
    except BaseException:
        try:
            tmp.unlink()
        except OSError:
            pass
        raise
