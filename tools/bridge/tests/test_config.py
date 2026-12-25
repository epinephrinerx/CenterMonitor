"""PHASE2B §6: config load/save (path argument keeps tests off the real %APPDATA%)."""
import json

import pytest

from tools.bridge import config

from conftest import get


def test_defaults_when_file_missing(tmp_path):
    c = config.load(tmp_path / "missing" / "bridge.json")
    assert get(c, "board") == "auto"  # PHASE6 §2: default board is auto
    assert get(c, "sys") == "COM21"
    assert get(c, "ai") == "COM23"
    assert get(c, "autostart") is True


def test_missing_file_is_not_created_by_load(tmp_path):
    p = tmp_path / "bridge.json"
    config.load(p)
    assert not p.exists()


def test_corrupt_file_gives_defaults_and_is_not_deleted(tmp_path):
    p = tmp_path / "bridge.json"
    p.write_bytes(b'{"board": "COM9", oops not json')
    c = config.load(p)
    assert (get(c, "board"), get(c, "sys"), get(c, "ai"), get(c, "autostart")) == ("auto", "COM21", "COM23", True)  # PHASE6 §2: default board is auto
    assert p.exists()
    assert p.read_bytes() == b'{"board": "COM9", oops not json'


def test_binary_garbage_and_empty_file_give_defaults(tmp_path):
    for i, blob in enumerate((b"\xff\xfe\x00\x01", b"")):
        p = tmp_path / f"b{i}.json"
        p.write_bytes(blob)
        c = config.load(p)
        assert get(c, "board") == "auto" and get(c, "autostart") is True  # PHASE6 §2: default board is auto
        assert p.exists()


def test_save_then_load_roundtrip(tmp_path):
    p = tmp_path / "bridge.json"
    c = config.load(p)
    for k, v in (("board", "COM7"), ("sys", "COM30"), ("ai", ""), ("autostart", False)):
        if isinstance(c, dict):
            c[k] = v
        else:
            setattr(c, k, v)
    config.save(c, p)
    assert p.exists()
    c2 = config.load(p)
    assert get(c2, "board") == "COM7"
    assert get(c2, "sys") == "COM30"
    assert get(c2, "ai") == ""
    assert get(c2, "autostart") is False


def test_saved_file_format(tmp_path):
    p = tmp_path / "bridge.json"
    config.save(config.load(p), p)
    data = json.loads(p.read_text(encoding="utf-8"))
    assert data == {"board": "auto", "sys": "COM21", "ai": "COM23", "autostart": True,  # PHASE6 §2: default board is auto
                    "board_mode": "usb", "board_host": "centermonitor.local", "board_tcp_port": 7777,
                    "host_mode": "tcp", "sys_tcp_port": 7781, "ai_tcp_port": 7782,
                    "update_check": True}  # PHASE7 §14.3


def test_save_creates_missing_folder(tmp_path):
    p = tmp_path / "CenterMonitor" / "deep" / "bridge.json"
    config.save(config.load(p), p)
    assert p.exists()


def test_save_overwrites_corrupt_file(tmp_path):
    p = tmp_path / "bridge.json"
    p.write_text("not json at all")
    config.save(config.load(p), p)
    assert json.loads(p.read_text(encoding="utf-8"))["board"] == "auto"  # PHASE6 §2: default board is auto


def test_autostart_preserved_false_and_true(tmp_path):
    for val in (False, True):
        p = tmp_path / f"a{val}.json"
        p.write_text(json.dumps({"board": "COM5", "sys": "COM21", "ai": "COM23", "autostart": val}))
        c = config.load(p)
        assert get(c, "autostart") is val
        config.save(c, p)
        assert json.loads(p.read_text())["autostart"] is val


def test_load_existing_file_values(tmp_path):
    p = tmp_path / "bridge.json"
    p.write_text(json.dumps({"board": "COM8", "sys": "", "ai": "COM40", "autostart": False}))
    c = config.load(p)
    assert (get(c, "board"), get(c, "sys"), get(c, "ai"), get(c, "autostart")) == ("COM8", "", "COM40", False)


def test_default_path_uses_appdata_not_real(tmp_path, monkeypatch):
    """With path=None the file lives under %APPDATA%\\CenterMonitor (conftest redirects APPDATA)."""
    appdata = tmp_path / "appdata"
    config.save(config.load(), None)
    assert (appdata / "CenterMonitor" / "bridge.json").exists()


@pytest.mark.parametrize("raw", ["[]", '["COM5"]', '"x"', "null", "123", "true", "false"])
def test_non_object_json_returns_defaults_and_keeps_file(tmp_path, raw):
    p = tmp_path / "bridge.json"
    p.write_text(raw, encoding="utf-8")
    c = config.load(p)
    assert (get(c, "board"), get(c, "sys"), get(c, "ai"), get(c, "autostart")) == (
        "auto", "COM21", "COM23", True  # PHASE6 §2: default board is auto
    )
    assert p.exists()
    assert p.read_text(encoding="utf-8") == raw


def test_partial_json_missing_keys_fall_back_to_defaults(tmp_path):
    p_empty = tmp_path / "empty_obj.json"
    p_empty.write_text("{}", encoding="utf-8")
    c0 = config.load(p_empty)
    assert (get(c0, "board"), get(c0, "sys"), get(c0, "ai"), get(c0, "autostart")) == (
        "auto", "COM21", "COM23", True  # PHASE6 §2: default board is auto
    )

    p_board = tmp_path / "board_only.json"
    p_board.write_text('{"board": "COM9"}', encoding="utf-8")
    c1 = config.load(p_board)
    assert (get(c1, "board"), get(c1, "sys"), get(c1, "ai"), get(c1, "autostart")) == (
        "COM9", "COM21", "COM23", True
    )

    p_tail = tmp_path / "tail_only.json"
    p_tail.write_text('{"ai": "", "autostart": false}', encoding="utf-8")
    c2 = config.load(p_tail)
    assert (get(c2, "board"), get(c2, "sys"), get(c2, "ai"), get(c2, "autostart")) == (
        "auto", "COM21", "", False  # PHASE6 §2: default board is auto
    )


@pytest.mark.parametrize("bad_obj", [
    {"board": 123, "autostart": "false"},
    {"board": None, "sys": ["COM21"], "ai": 99, "autostart": 0},
    {"board": True, "sys": {"p": "COM21"}, "ai": 1.5, "autostart": ""},
    {"autostart": None},
])
def test_wrong_value_types_fall_back_to_defaults(tmp_path, bad_obj):
    p = tmp_path / "bad_types.json"
    raw = json.dumps(bad_obj)
    p.write_text(raw, encoding="utf-8")
    c = config.load(p)
    assert (get(c, "board"), get(c, "sys"), get(c, "ai"), get(c, "autostart")) == (
        "auto", "COM21", "COM23", True  # PHASE6 §2: default board is auto
    )
    assert p.exists()
    assert p.read_text(encoding="utf-8") == raw


def test_load_accepts_utf8_bom(tmp_path):
    p = tmp_path / "bom.json"
    payload = {"board": "COM11", "sys": "COM25", "ai": "", "autostart": False}
    p.write_bytes(b"\xef\xbb\xbf" + json.dumps(payload).encode("utf-8"))
    c = config.load(p)
    assert (get(c, "board"), get(c, "sys"), get(c, "ai"), get(c, "autostart")) == (
        "COM11", "COM25", "", False
    )


def test_save_is_atomic_safe_valid_json_and_no_leftover_tmp(tmp_path):
    folder = tmp_path / "cfg_dir"
    p = folder / "bridge.json"
    folder.mkdir()
    # Pre-populate with a much larger payload so non-truncating / partial writes would corrupt JSON
    p.write_text(json.dumps({"board": "COM1" + "0" * 2000, "sys": "COM21", "ai": "COM23", "autostart": True}),
                 encoding="utf-8")
    cfg = {"board": "COM6", "sys": "", "ai": "COM23", "autostart": False}
    config.save(cfg, p)
    parsed = json.loads(p.read_text(encoding="utf-8"))
    assert parsed == {**cfg, "board_mode": "usb", "board_host": "centermonitor.local", "board_tcp_port": 7777,
                      "host_mode": "tcp", "sys_tcp_port": 7781, "ai_tcp_port": 7782,
                      "update_check": True}  # PHASE7 §14.3
    assert list(folder.iterdir()) == [p]


# ---------------------------------------------------- PHASE3 §4.3 / §11.7 defaults.json fallback
def _defaults(tmp_path, obj="default"):
    p = tmp_path / "pd" / "defaults.json"
    p.parent.mkdir(exist_ok=True)
    if obj == "default":
        obj = {"board": "COM9", "sys": "COM31", "ai": "COM33", "autostart": False}
    p.write_text(obj if isinstance(obj, str) else json.dumps(obj), encoding="utf-8")
    return p


def _cfg4(c):
    return tuple(get(c, k) for k in ("board", "sys", "ai", "autostart"))


def test_defaults_path_used_when_user_file_missing(tmp_path):
    d = _defaults(tmp_path)
    c = config.load(tmp_path / "nope" / "bridge.json", defaults_path=d)
    assert _cfg4(c) == ("COM9", "COM31", "COM33", False)


def test_user_file_wins_over_defaults(tmp_path):
    d = _defaults(tmp_path)
    p = tmp_path / "bridge.json"
    p.write_text(json.dumps({"board": "COM7", "sys": "COM21", "ai": "COM23", "autostart": True}))
    assert _cfg4(config.load(p, defaults_path=d)) == ("COM7", "COM21", "COM23", True)


def test_path_none_falls_back_to_programdata(tmp_path, monkeypatch):
    pd = tmp_path / "ProgramData"
    (pd / "CenterMonitor").mkdir(parents=True)
    (pd / "CenterMonitor" / "defaults.json").write_text(
        json.dumps({"board": "COM12", "sys": "COM41", "ai": "COM43", "autostart": False}))
    monkeypatch.setenv("ProgramData", str(pd))
    monkeypatch.setenv("PROGRAMDATA", str(pd))
    assert _cfg4(config.load()) == ("COM12", "COM41", "COM43", False)


def test_explicit_path_without_defaults_path_ignores_programdata(tmp_path, monkeypatch):
    pd = tmp_path / "ProgramData"
    (pd / "CenterMonitor").mkdir(parents=True)
    (pd / "CenterMonitor" / "defaults.json").write_text(json.dumps({"board": "COM12"}))
    monkeypatch.setenv("ProgramData", str(pd))
    monkeypatch.setenv("PROGRAMDATA", str(pd))
    assert _cfg4(config.load(tmp_path / "nope.json")) == ("auto", "COM21", "COM23", True)  # PHASE6 §2: default board is auto


@pytest.mark.parametrize("raw", ["{broken", "[]", '"x"', "", "null"])
def test_corrupt_defaults_gives_code_values(tmp_path, raw):
    d = _defaults(tmp_path, raw)
    assert _cfg4(config.load(tmp_path / "nope.json", defaults_path=d)) == ("auto", "COM21", "COM23", True)  # PHASE6 §2: default board is auto


def test_missing_defaults_file_gives_code_values(tmp_path):
    assert _cfg4(config.load(tmp_path / "nope.json", defaults_path=tmp_path / "none.json")) == (
        "auto", "COM21", "COM23", True)  # PHASE6 §2: default board is auto


def test_path_none_no_programdata_file_gives_code_values(tmp_path, monkeypatch):
    monkeypatch.setenv("ProgramData", str(tmp_path / "empty"))
    monkeypatch.setenv("PROGRAMDATA", str(tmp_path / "empty"))
    assert _cfg4(config.load()) == ("auto", "COM21", "COM23", True)  # PHASE6 §2: default board is auto


def test_partial_defaults_fill_rest_from_code(tmp_path):
    d = _defaults(tmp_path, {"board": "COM9"})
    assert _cfg4(config.load(tmp_path / "nope.json", defaults_path=d)) == ("COM9", "COM21", "COM23", True)


def test_load_with_defaults_does_not_create_user_file(tmp_path):
    d = _defaults(tmp_path)
    p = tmp_path / "bridge.json"
    config.load(p, defaults_path=d)
    assert not p.exists()
