"""Per-user Windows startup registration."""
import os
import sys

_KEY = r"Software\Microsoft\Windows\CurrentVersion\Run"
_VALUE = "CenterMonitorBridge"


def _registry(winreg):
    if winreg is not None:
        return winreg
    try:
        import winreg
        return winreg
    except ImportError:
        return None


def set_enabled(enabled, exe_path, winreg=None):
    if not getattr(sys, "frozen", False):
        return False
    registry = _registry(winreg)
    if registry is None:
        return False
    with registry.CreateKey(registry.HKEY_CURRENT_USER, _KEY) as key:
        if enabled:
            registry.SetValueEx(key, _VALUE, 0, registry.REG_SZ, f'"{os.fspath(exe_path)}" --autostart')
        else:
            try:
                registry.DeleteValue(key, _VALUE)
            except FileNotFoundError:
                pass
    return True


def is_enabled(winreg=None):
    if not getattr(sys, "frozen", False):
        return False
    registry = _registry(winreg)
    if registry is None:
        return False
    try:
        with registry.OpenKey(registry.HKEY_CURRENT_USER, _KEY) as key:
            value, _ = registry.QueryValueEx(key, _VALUE)
        return bool(value)
    except OSError:
        return False
