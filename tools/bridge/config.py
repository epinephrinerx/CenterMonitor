import json
import os
from pathlib import Path

DEFAULTS = {"board": "COM5", "sys": "COM21", "ai": "COM23", "autostart": True}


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


def _merge(result, data):
    merged = dict(result)
    for key in ("board", "sys", "ai"):
        if isinstance(data.get(key), str):
            merged[key] = data[key]
    if isinstance(data.get("autostart"), bool):
        merged["autostart"] = data["autostart"]
    return merged


def save(cfg, path=None):
    target = Path(path) if path is not None else _default_path()
    data = {key: (cfg.get(key, default) if isinstance(cfg, dict) else getattr(cfg, key, default))
            for key, default in DEFAULTS.items()}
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
