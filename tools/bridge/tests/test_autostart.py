"""PHASE3 §4.3, §6, §11.3: autostart.py with an injected fake winreg (real registry never touched).

ASSUMED NAMES: autostart.set_enabled(enabled, exe_path, winreg=None), autostart.is_enabled(winreg=None);
`winreg` is a keyword argument; frozen detection via sys.frozen.
"""
import sys

import pytest

from tools.bridge import autostart

SUBKEY = r"Software\Microsoft\Windows\CurrentVersion\Run"
NAME = "CenterMonitorBridge"


class _Key:
    def __init__(self, store, sub):
        self.store, self.sub = store, sub

    def __enter__(self):
        return self

    def __exit__(self, *a):
        return False


class FakeWinreg:
    HKEY_CURRENT_USER = "HKCU"
    HKEY_LOCAL_MACHINE = "HKLM"
    KEY_READ = 0x20019
    KEY_SET_VALUE = 0x2
    KEY_WRITE = 0x20006
    KEY_ALL_ACCESS = 0xF003F
    REG_SZ = 1

    def __init__(self):
        self.values = {}      # (hive, subkey) -> {name: (value, type)}
        self.calls = []

    def _k(self, hive, sub):
        self.calls.append((hive, sub))
        return _Key((hive, sub), sub)

    def OpenKey(self, hive, sub, reserved=0, access=0):
        self.calls.append(("open", hive, sub))
        self.values.setdefault((hive, sub), {})
        return _Key((hive, sub), sub)

    OpenKeyEx = OpenKey

    def CreateKey(self, hive, sub):
        self.calls.append(("create", hive, sub))
        self.values.setdefault((hive, sub), {})
        return _Key((hive, sub), sub)

    def CreateKeyEx(self, hive, sub, reserved=0, access=0):
        return self.CreateKey(hive, sub)

    def SetValueEx(self, key, name, reserved, typ, value):
        self.calls.append(("set", key.store, name))
        self.values[key.store][name] = (value, typ)

    def QueryValueEx(self, key, name):
        try:
            return self.values[key.store][name]
        except KeyError:
            raise FileNotFoundError(name)

    def DeleteValue(self, key, name):
        self.calls.append(("del", key.store, name))
        try:
            del self.values[key.store][name]
        except KeyError:
            raise FileNotFoundError(name)

    def CloseKey(self, key):
        pass

    def stored(self):
        return self.values.get(("HKCU", SUBKEY), {}).get(NAME)


@pytest.fixture
def frozen(monkeypatch):
    monkeypatch.setattr(sys, "frozen", True, raising=False)


@pytest.fixture
def reg():
    return FakeWinreg()


def test_enable_writes_quoted_exe(frozen, reg):
    autostart.set_enabled(True, r"C:\Program Files\CenterMonitor\CenterMonitorBridge.exe", winreg=reg)
    v, typ = reg.stored()
    assert v == r'"C:\Program Files\CenterMonitor\CenterMonitorBridge.exe" --autostart'
    assert typ == reg.REG_SZ


def test_enable_uses_hkcu_run_key_only(frozen, reg):
    autostart.set_enabled(True, r"C:\x\a.exe", winreg=reg)
    assert reg.stored() is not None
    assert not any("HKLM" in str(c) for c in reg.calls)


def test_is_enabled_roundtrip(frozen, reg):
    assert autostart.is_enabled(winreg=reg) is False
    autostart.set_enabled(True, r"C:\x\a.exe", winreg=reg)
    assert autostart.is_enabled(winreg=reg) is True
    autostart.set_enabled(False, r"C:\x\a.exe", winreg=reg)
    assert autostart.is_enabled(winreg=reg) is False
    assert reg.stored() is None


def test_disable_when_absent_is_harmless(frozen, reg):
    autostart.set_enabled(False, r"C:\x\a.exe", winreg=reg)
    assert autostart.is_enabled(winreg=reg) is False


def test_enable_twice_overwrites(frozen, reg):
    autostart.set_enabled(True, r"C:\old\a.exe", winreg=reg)
    autostart.set_enabled(True, r"C:\new dir\a.exe", winreg=reg)
    assert reg.stored()[0] == r'"C:\new dir\a.exe" --autostart'


def test_enable_appends_autostart_flag_outside_the_quotes(frozen, reg):
    """PHASE9 §6, §8.6."""
    autostart.set_enabled(True, r"C:\P F\b.exe", winreg=reg)
    assert reg.stored()[0] == r'"C:\P F\b.exe" --autostart'


def test_old_value_without_flag_still_counts_as_enabled(frozen, reg):
    """PHASE9 §6."""
    reg.values[("HKCU", SUBKEY)] = {NAME: (r'"C:\x\a.exe"', 1)}
    assert autostart.is_enabled(winreg=reg) is True


def test_other_run_values_untouched(frozen, reg):
    reg.values[("HKCU", SUBKEY)] = {"Other": ("keep", 1)}
    autostart.set_enabled(True, r"C:\x\a.exe", winreg=reg)
    autostart.set_enabled(False, r"C:\x\a.exe", winreg=reg)
    assert reg.values[("HKCU", SUBKEY)] == {"Other": ("keep", 1)}


def test_not_frozen_never_touches_registry(monkeypatch, reg):
    monkeypatch.delattr(sys, "frozen", raising=False)
    autostart.set_enabled(True, r"C:\x\a.exe", winreg=reg)
    autostart.set_enabled(False, r"C:\x\a.exe", winreg=reg)
    assert reg.calls == []
    assert reg.values == {}
    assert autostart.is_enabled(winreg=reg) is False
    assert reg.calls == []


def test_not_frozen_does_not_import_real_registry_write(monkeypatch):
    """Without injection and not frozen, calling must not raise on any platform."""
    monkeypatch.delattr(sys, "frozen", raising=False)
    autostart.set_enabled(True, r"C:\x\a.exe")
    assert autostart.is_enabled() is False


def test_is_enabled_missing_run_key_is_false(frozen, reg):
    def raiser(*a, **k):
        raise FileNotFoundError("no Run key")
    reg.OpenKey = raiser
    reg.OpenKeyEx = raiser
    assert autostart.is_enabled(winreg=reg) is False


def test_is_enabled_empty_value_is_false(frozen, reg):
    reg.values[("HKCU", SUBKEY)] = {NAME: ("", 1)}
    assert autostart.is_enabled(winreg=reg) is False
