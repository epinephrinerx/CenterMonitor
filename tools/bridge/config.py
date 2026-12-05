import json
import os
from pathlib import Path

DEFAULTS = {"board": "COM5", "sys": "COM21", "ai": "COM23", "autostart": True}


def _default_path():
    base = os.environ.get("APPDATA")
    if not base:
        base = str(Path.home() / "AppData" / "Roaming")
    return Path(base) / "CenterMonitor" / "bridge.json"


def load(path=None):
    result = dict(DEFAULTS)
    target = Path(path) if path is not None else _default_path()
    try:
        data = json.loads(target.read_text(encoding="utf-8-sig"))
        if not isinstance(data, dict):
            return result
        for key in ("board", "sys", "ai"):
            value = data.get(key, result[key])
            if isinstance(value, str):
                result[key] = value
        if isinstance(data.get("autostart"), bool):
            result["autostart"] = data["autostart"]
    except (OSError, UnicodeError, json.JSONDecodeError):
        pass
    return result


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
