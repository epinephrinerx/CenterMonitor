"""PHASE7 (R-CM-008) updater.py and config. Written from docs/specs/PHASE7.md only.

No network: conftest blocks urllib; every request goes through a fake `opener`.
"""
import ctypes
import email.message
import hashlib
import http.client
import io
import json
import os
import socket
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
import urllib.response
from pathlib import Path
from types import SimpleNamespace

import pytest

from conftest import REAL_OPENER_OPEN, wait_for

LATEST_URL = "https://api.github.com/repos/epinephrinerx/CenterMonitor/releases/latest"
MB = 1024 * 1024
FLASHING = "Finish the firmware flash before updating."
DEV_MESSAGE = ("Updates install only in the installed app. "
               "Download the installer from the GitHub release page.")


def up():
    from tools.bridge import updater
    return updater


class Response:
    def __init__(self, body=b"", status=200, fail=None, before_read=None, reads=None):
        self._data, self.status, self.fail = io.BytesIO(body), status, fail
        self.before_read, self.reads = before_read, reads if reads is not None else []

    def read(self, n=None):
        self.reads.append(n)
        if self.before_read:
            self.before_read()
        data = self._data.read(-1 if n is None else n)
        if not data and self.fail:
            raise self.fail
        return data

    def getcode(self):
        return self.status

    def close(self):
        pass

    def __enter__(self):
        return self

    def __exit__(self, *a):
        return False


class GitHub:
    """Fake opener(request, timeout=...) serving one release."""

    def __init__(self, version="0.4.0", payload=None, **release):
        self.version = version
        self.payload = payload if payload is not None else bytes(range(256)) * 800      # 204800 B
        self.name = f"CenterMonitor-Setup-{version}.exe"
        self.base = f"https://github.com/epinephrinerx/CenterMonitor/releases/download/v{version}/"
        self.sums = f"{hashlib.sha256(self.payload).hexdigest()}  {self.name}\n".encode()
        self.release = {
            "tag_name": f"v{version}", "draft": False, "prerelease": False,
            "assets": [
                {"name": "firmware.bin", "size": 3, "browser_download_url": self.base + "firmware.bin"},
                {"name": self.name, "size": len(self.payload),
                 "browser_download_url": self.base + self.name},
                {"name": "SHA256SUMS.txt", "size": 100,
                 "browser_download_url": self.base + "SHA256SUMS.txt"},
            ], **release}
        self.api_body = None
        self.api_status = 200
        self.requests, self.reads = [], []
        self.api_error = self.sums_error = self.setup_error = None
        self.setup_fail = None            # raised after the setup body is exhausted
        self.setup_hook = None            # called before each setup read

    def __call__(self, request, timeout=None, **kw):
        url = request.full_url
        headers = {k.lower(): v for k, v in request.header_items()}
        self.requests.append((url, headers, timeout))
        if url == LATEST_URL:
            if self.api_error:
                raise self.api_error
            body = self.api_body if self.api_body is not None else json.dumps(self.release).encode()
            return Response(body, self.api_status, reads=self.reads)
        if url.endswith("SHA256SUMS.txt"):
            if self.sums_error:
                raise self.sums_error
            return Response(self.sums, reads=self.reads)
        if url == self.base + self.name:
            if self.setup_error:
                raise self.setup_error
            return Response(self.payload, fail=self.setup_fail, before_read=self.setup_hook,
                            reads=self.reads)
        raise AssertionError(f"unexpected url {url}")

    def urls(self):
        return [r[0] for r in self.requests]


def release_of(gh, **changes):
    fields = dict(version=gh.version, tag=f"v{gh.version}", setup_name=gh.name,
                  setup_url=gh.base + gh.name, setup_size=len(gh.payload),
                  sums_url=gh.base + "SHA256SUMS.txt")
    fields.update(changes)
    return up().Release(**fields)


def http_error(code):
    return urllib.error.HTTPError(LATEST_URL, code, "x", {}, io.BytesIO(b"{}"))


# ================================================================ versions §2, §3, §12.1-2
@pytest.mark.parametrize("text,expected", [
    ("0.3.9", (0, 3, 9)), ("0.3.10", (0, 3, 10)), ("v1.0.0", (1, 0, 0)), ("V1.2.3", (1, 2, 3))])
def test_parse_version_accepts(text, expected):
    assert up().parse_version(text) == expected


@pytest.mark.parametrize("text", [
    "1.0", "1.0.0-rc1", "1.0.0.0", "", None, 100, " 1.0.0", "1.0.0 ", "1.0.0\n", "vv1.0.0",
    "\uff11.0.0", "latest"])
def test_parse_version_rejects(text):
    assert up().parse_version(text) is None


def test_versions_compare_numerically():
    assert up().parse_version("0.3.10") > up().parse_version("0.3.9")


@pytest.mark.parametrize("content,expected", [
    (b"0.4.2", "0.4.2"), (b"\xef\xbb\xbf0.4.2\r\n", "0.4.2"), (b"  0.4.2 \n", "0.4.2"),
    (b"0.4.2-rc1", None), (b"v0.4.2", None), (b"", None), (b"\xff\xfe\xfa", None), (None, None)])
def test_current_version_frozen_reads_version_beside_exe(monkeypatch, tmp_path, content, expected):
    monkeypatch.setattr(sys, "frozen", True, raising=False)
    monkeypatch.setattr(sys, "executable", str(tmp_path / "CenterMonitorBridge.exe"))
    if content is not None:
        (tmp_path / "VERSION").write_bytes(content)
    assert up().current_version() == expected


def test_current_version_dev_reads_installer_version(monkeypatch):
    monkeypatch.delattr(sys, "frozen", raising=False)
    root = Path(__file__).resolve().parents[3]
    assert up().current_version() == (root / "installer" / "VERSION").read_text("utf-8-sig").strip()


def test_build_script_bundles_version_file():
    text = (Path(__file__).resolve().parents[3] / "installer" / "build.ps1").read_text("utf-8-sig")
    assert "--add-data" in text and "'VERSION');." in text                  # §2


def test_readme_names_the_hosts_contacted():
    text = (Path(__file__).resolve().parents[3] / "README.md").read_text("utf-8-sig")
    for host in ("api.github.com", "github.com", "githubusercontent.com"):    # §14.14
        assert host in text


# ================================================================ fetch_latest §4, §12.3
def test_fetch_latest_returns_release_and_sends_only_the_allowed_headers():
    gh = GitHub("0.4.0")
    release = up().fetch_latest(opener=gh, version="0.3.1")
    assert release == release_of(gh)
    (url, headers, timeout), = gh.requests
    assert url == up().LATEST_URL == LATEST_URL
    assert headers == {"user-agent": "CenterMonitorBridge/0.3.1",
                       "accept": "application/vnd.github+json"}
    assert timeout == 10
    assert gh.reads and all(isinstance(n, int) and 0 < n <= MB + 1 for n in gh.reads)   # §14.10


def test_fetch_latest_user_agent_unknown_without_version():
    gh = GitHub()
    up().fetch_latest(opener=gh)
    assert gh.requests[0][1]["user-agent"] == "CenterMonitorBridge/unknown"


def fetch_kind(gh):
    with pytest.raises(up().UpdateError) as info:
        up().fetch_latest(opener=gh)
    return info.value.kind


@pytest.mark.parametrize("flag", ["draft", "prerelease"])
def test_fetch_latest_skips_draft_and_prerelease(flag):
    assert fetch_kind(GitHub(**{flag: True})) == "no_release"


def _asset(gh, name):
    return next(a for a in gh.release["assets"] if a["name"] == name)


BAD = {
    "no-setup": lambda gh: gh.release["assets"].remove(_asset(gh, gh.name)),
    "no-sums": lambda gh: gh.release["assets"].remove(_asset(gh, "SHA256SUMS.txt")),
    "other-version-name": lambda gh: _asset(gh, gh.name).update(name="CenterMonitor-Setup-9.9.9.exe"),
    "tag-suffix": lambda gh: gh.release.update(tag_name="v0.4.0-rc1"),
    "tag-int": lambda gh: gh.release.update(tag_name=4),
    "no-tag": lambda gh: gh.release.pop("tag_name"),
    "no-draft": lambda gh: gh.release.pop("draft"),
    "no-prerelease": lambda gh: gh.release.pop("prerelease"),
    "no-assets": lambda gh: gh.release.pop("assets"),
    "assets-dict": lambda gh: gh.release.update(assets={}),
    "asset-not-dict": lambda gh: gh.release.update(assets=["x"]),
    "setup-http": lambda gh: _asset(gh, gh.name).update(browser_download_url="http://github.com/a"),
    "sums-file": lambda gh: _asset(gh, "SHA256SUMS.txt").update(browser_download_url="file:///a"),
    "no-url": lambda gh: _asset(gh, gh.name).pop("browser_download_url"),
    "draft-str": lambda gh: gh.release.update(draft="false"),                # M04
    "draft-int": lambda gh: gh.release.update(draft=0),
    "prerelease-int": lambda gh: gh.release.update(prerelease=1),
    "prerelease-str": lambda gh: gh.release.update(prerelease=""),
    "no-size": lambda gh: _asset(gh, gh.name).pop("size"),
    "size-zero": lambda gh: _asset(gh, gh.name).update(size=0),
    "size-bool": lambda gh: _asset(gh, gh.name).update(size=True),
    "size-str": lambda gh: _asset(gh, gh.name).update(size="12"),
    "broken-json": lambda gh: setattr(gh, "api_body", b"{not json"),
    "json-list": lambda gh: setattr(gh, "api_body", b"[]"),
    "not-utf8": lambda gh: setattr(gh, "api_body", b"\xff\xfe\x00garbage"),
    "too-big": lambda gh: setattr(gh, "api_body",
                                  json.dumps(gh.release).encode() + b" " * (MB + 10)),
}


@pytest.mark.parametrize("case", sorted(BAD))
def test_fetch_latest_rejects_bad_data(case):
    gh = GitHub()
    BAD[case](gh)
    assert fetch_kind(gh) == "bad_data"


@pytest.mark.parametrize("raised", [True, False])
@pytest.mark.parametrize("code,kind", [(404, "no_release"), (403, "rate_limit"),
                                       (429, "rate_limit"), (500, "http"), (502, "http")])
def test_fetch_latest_http_status(code, kind, raised):
    gh = GitHub()
    if raised:
        gh.api_error = http_error(code)
    else:
        gh.api_status = code
    assert fetch_kind(gh) == kind                                           # §14.2


@pytest.mark.parametrize("error", [
    urllib.error.URLError("dns"), socket.timeout("slow"), TimeoutError("slow"),
    ConnectionResetError("reset"), OSError("net down")])
def test_fetch_latest_offline(error):
    gh = GitHub()
    gh.api_error = error
    assert fetch_kind(gh) == "offline"


@pytest.mark.parametrize("error", [http.client.IncompleteRead(b""), ValueError("odd"),
                                   http.client.BadStatusLine("x")])
def test_fetch_latest_wraps_any_other_exception(error):
    gh = GitHub()
    gh.api_error = error
    with pytest.raises(up().UpdateError):
        up().fetch_latest(opener=gh)


# ================================================================ download §5, §12.4, §14.8-9
def download(gh, dest, release=None, **kw):
    return up().download_and_verify(release or release_of(gh), dest, opener=gh, **kw)


def download_kind(gh, dest, release=None):
    with pytest.raises(up().UpdateError) as info:
        download(gh, dest, release)
    return info.value.kind


def files(path):
    return sorted(p.name for p in path.iterdir()) if path.exists() else []


def test_download_writes_final_file_reports_progress_and_reads_in_chunks(tmp_path):
    gh, seen, dest = GitHub(), [], tmp_path / "a" / "update"
    path = download(gh, dest, progress=lambda done, total: seen.append((done, total)),
                    version="0.3.1")
    assert path == dest / gh.name and path.read_bytes() == gh.payload
    assert files(dest) == [gh.name]
    size = len(gh.payload)
    assert len(seen) >= 4 and seen == sorted(seen) and seen[-1] == (size, size)
    assert {total for _, total in seen} == {size}
    assert all(isinstance(n, int) and 0 < n <= 64 * 1024 + 1 for n in gh.reads)
    for url, headers, timeout in gh.requests:
        assert headers == {"user-agent": "CenterMonitorBridge/0.3.1"} and timeout == 10


def test_download_replaces_existing_file(tmp_path):
    gh = GitHub()
    (tmp_path / gh.name).write_bytes(b"old")
    (tmp_path / (gh.name + ".part")).write_bytes(b"stale" * 100000)
    assert download(gh, tmp_path).read_bytes() == gh.payload
    assert files(tmp_path) == [gh.name]


@pytest.mark.parametrize("fmt", [
    "{h}  {n}\r\n", "{h} *{n}\n", "{H}  {n}\n", "\ufeff{h}  {n}\n",
    "\n{o}  firmware.bin\r\n\r\n{h}  {n}\r\n"])
def test_download_accepts_sums_formats(tmp_path, fmt):
    gh = GitHub()
    digest = hashlib.sha256(gh.payload).hexdigest()
    gh.sums = fmt.format(h=digest, H=digest.upper(), o="0" * 64, n=gh.name).encode("utf-8")
    assert download(gh, tmp_path).read_bytes() == gh.payload


def test_download_checksum_mismatch_leaves_nothing(tmp_path):
    gh = GitHub()
    gh.sums = f"{'0' * 64}  {gh.name}\n".encode()
    assert download_kind(gh, tmp_path) == "checksum"
    assert files(tmp_path) == []


@pytest.mark.parametrize("sums", [
    b"", "{h}  other.exe\n", "{h}  x-{n}\n", "{h}  {n}.bak\n", "zz  {n}\n",
    b"\xff\xfe\xfd", "#" * (64 * 1024 + 1) + "\n{h}  {n}\n"])
def test_download_bad_sums_file(tmp_path, sums):
    gh = GitHub()
    if isinstance(sums, str):
        sums = sums.replace("{h}", hashlib.sha256(gh.payload).hexdigest()).replace(
            "{n}", gh.name).encode()
    gh.sums = sums
    assert download_kind(gh, tmp_path) == "bad_data"
    assert files(tmp_path) == []


def test_download_declared_size_over_cap_is_not_fetched(tmp_path):
    gh = GitHub()
    assert download_kind(gh, tmp_path, release_of(gh, setup_size=200 * MB + 1)) == "too_large"
    assert gh.base + gh.name not in gh.urls() and files(tmp_path) == []


def test_download_more_bytes_than_declared_is_too_large(tmp_path):
    gh = GitHub()
    assert download_kind(gh, tmp_path, release_of(gh, setup_size=1000)) == "too_large"
    assert files(tmp_path) == []


@pytest.mark.parametrize("where,error", [
    ("sums", urllib.error.URLError("x")), ("setup", urllib.error.URLError("x")),
    ("mid", ConnectionResetError("reset")), ("mid", socket.timeout("slow")),
    ("mid", http.client.IncompleteRead(b""))])
def test_download_network_failure_leaves_nothing(tmp_path, where, error):
    gh = GitHub()
    if where == "mid":
        gh.setup_fail = error
        gh.payload = gh.payload[:100000]          # declared size is larger than what arrives
        release = release_of(gh, setup_size=200000)
    else:
        setattr(gh, where + "_error", error)
        release = release_of(gh)
    with pytest.raises(up().UpdateError) as info:
        download(gh, tmp_path, release)
    assert info.value.kind == "offline"                                       # §14.22(c)
    assert files(tmp_path) == []


def test_download_local_folder_error_is_io(tmp_path):
    blocker = tmp_path / "file"
    blocker.write_text("x")
    assert download_kind(GitHub(), blocker / "update") == "io"


def test_download_replace_failure_is_io_and_removes_part(tmp_path):
    gh = GitHub()
    (tmp_path / gh.name / "sub").mkdir(parents=True)
    assert download_kind(gh, tmp_path) == "io"
    assert files(tmp_path) == [gh.name]


def test_default_download_dir():
    assert Path(up().default_download_dir()) == Path(tempfile.gettempdir()) / "CenterMonitor" / "update"


def test_launch_installer_starts_the_file_without_arguments(monkeypatch, tmp_path):
    calls = []
    monkeypatch.setattr(os, "startfile", lambda *a, **k: calls.append((a, k)), raising=False)
    up().launch_installer(tmp_path / "setup.exe")
    assert calls == [((str(tmp_path / "setup.exe"),), {})]


@pytest.mark.parametrize("winerror,kind", [(1223, "cancelled"), (5, "launch")])
def test_launch_installer_errors(monkeypatch, tmp_path, winerror, kind):
    def fail(path):
        error = OSError("nope")
        error.winerror = winerror
        raise error

    monkeypatch.setattr(os, "startfile", fail, raising=False)
    with pytest.raises(up().UpdateError) as info:
        up().launch_installer(tmp_path / "setup.exe")
    assert info.value.kind == kind


# ================================================================ UpdateChecker §6, §12.5, §14
@pytest.fixture
def make(tmp_path):
    made = []

    def _make(gh, config=None, on_change=None, **kw):
        cfg = config if config is not None else {"update_check": True}
        launched, installed = [], []
        options = dict(opener=gh, version="0.3.1", first_delay=30.0, interval=30.0,
                       download_dir=tmp_path / "update", launcher=launched.append,
                       on_installed=lambda: installed.append(1), progress_interval=0.0,
                       flash_active=lambda: False, frozen=True)
        options.update(kw)
        checker = up().UpdateChecker(lambda: cfg, on_change, **options)
        checker.launched, checker.installed = launched, installed
        made.append(checker)
        return checker

    yield _make
    for checker in made:
        checker.stop()


def check_threads():
    return [t for t in threading.enumerate() if t.name == "UpdateCheck" and t.is_alive()]


def downloads():
    return [t for t in threading.enumerate() if t.name == "UpdateDownload" and t.is_alive()]


def finished(checker):
    assert wait_for(lambda: not checker.state()["downloading"] and not downloads())


def test_state_before_any_check(make):
    state = make(GitHub()).state()
    assert state == {"current": "0.3.1", "available": None, "last_check": None, "last_error": None,
                     "downloading": False, "progress": None, "download_error": None}


def test_check_now_newer_version_is_available_and_notifies(make):
    gh, changes = GitHub("0.4.0"), []
    holder = {}
    checker = make(gh, on_change=lambda: changes.append(holder["c"].state()["available"]))
    holder["c"] = checker
    before = time.time()
    result = checker.check_now()
    assert result.status == "available" and result.release == release_of(gh) and result.error is None
    state = checker.state()
    assert state["available"] == release_of(gh) and state["last_error"] is None
    assert before - 1 <= state["last_check"] <= time.time() + 1
    assert changes and changes[-1] == release_of(gh)
    assert gh.requests[0][1]["user-agent"] == "CenterMonitorBridge/0.3.1"


@pytest.mark.parametrize("latest,current,status", [
    ("0.3.1", "0.3.1", "latest"), ("0.3.0", "0.3.1", "latest"), ("0.3.9", "0.3.10", "latest"),
    ("0.3.10", "0.3.9", "available"), ("1.0.0", "0.9.9", "available")])
def test_check_now_compares_versions(make, latest, current, status):
    checker = make(GitHub(latest), version=current)
    result = checker.check_now()
    assert result.status == status
    assert (checker.state()["available"] is not None) == (status == "available")


def test_available_is_cleared_when_no_longer_newer(make):
    gh = GitHub("0.4.0")
    checker = make(gh)
    checker.check_now()
    gh.release = GitHub("0.3.1").release
    assert checker.check_now().status == "latest"
    assert checker.state()["available"] is None


def test_check_now_error_is_returned_and_stored(make):
    gh = GitHub()
    gh.api_error = urllib.error.URLError("x")
    changes = []
    checker = make(gh, on_change=lambda: changes.append(1))
    result = checker.check_now()
    assert result.status == "error" and result.error.kind == "offline"
    state = checker.state()
    assert state["last_error"].kind == "offline" and state["last_check"] is None


def test_no_version_never_contacts_github(make, monkeypatch):
    monkeypatch.setattr(up(), "current_version", lambda: None)
    gh = GitHub()
    checker = make(gh, version=None, first_delay=0.01, interval=0.01)
    result = checker.check_now()
    assert result.status == "error" and result.error.kind == "no_version"
    assert str(result.error) == "Cannot read the installed version"
    checker.start()
    time.sleep(0.2)
    assert gh.requests == []


def test_version_defaults_to_current_version(make, monkeypatch):
    monkeypatch.setattr(up(), "current_version", lambda: "0.2.0")
    assert make(GitHub(), version=None).state()["current"] == "0.2.0"


def test_automatic_checks_run_on_a_daemon_thread_and_repeat(make):
    gh = GitHub("0.4.0")
    names = []
    checker = make(gh, on_change=lambda: names.append(threading.current_thread().name),
                   first_delay=0.01, interval=0.02)
    checker.start()
    checker.start()                                                         # §14.11 no-op
    assert len(check_threads()) == 1 and check_threads()[0].daemon
    assert wait_for(lambda: len(gh.requests) >= 3)
    assert checker.state()["available"].version == "0.4.0"
    assert names and set(names) == {"UpdateCheck"}


def test_update_check_false_skips_automatic_rounds_only(make):
    gh, reads = GitHub("0.4.0"), []

    class Config(dict):
        def get(self, key, default=None):
            reads.append(key)
            return super().get(key, default)

    cfg = Config(update_check=False)
    checker = make(gh, config=cfg, first_delay=0.01, interval=0.01)
    checker.start()
    assert wait_for(lambda: reads.count("update_check") >= 3)
    assert gh.requests == []
    cfg["update_check"] = True                                              # read every round
    assert wait_for(lambda: len(gh.requests) >= 1)
    cfg["update_check"] = False
    time.sleep(0.1)
    count = len(gh.requests)
    assert checker.check_now().status == "available"                        # manual ignores it
    assert len(gh.requests) == count + 1


def test_automatic_error_is_silent_and_the_loop_continues(make, monkeypatch):
    crashed = []
    monkeypatch.setattr(threading, "excepthook", lambda args: crashed.append(args))
    gh = GitHub()
    gh.api_error = urllib.error.URLError("x")

    def bad_callback():
        raise RuntimeError("callback")

    checker = make(gh, on_change=bad_callback, first_delay=0.01, interval=0.02)
    checker.start()
    assert wait_for(lambda: len(gh.requests) >= 2)
    assert checker.state()["last_error"].kind == "offline"
    gh.api_error = None
    assert wait_for(lambda: checker.state()["available"] is not None)
    n = len(gh.requests)
    assert wait_for(lambda: len(gh.requests) > n)                           # survived on_change
    assert crashed == []


def test_stop_wakes_a_waiting_loop_and_lifecycle_noops(make):
    gh = GitHub()
    early = make(gh)
    early.stop()                                                            # before start
    checker = make(gh, first_delay=1000.0, interval=1000.0)
    checker.start()
    assert wait_for(check_threads)
    started = time.monotonic()
    checker.stop()
    assert time.monotonic() - started < 1.0 and wait_for(lambda: not check_threads(), timeout=0.5)
    checker.start()                                                         # after stop: no-op
    assert not check_threads() and gh.requests == []


def test_download_without_available_does_nothing(make):
    gh = GitHub()
    checker = make(gh)
    checker.download_and_install()
    time.sleep(0.05)
    assert gh.requests == [] and checker.state()["download_error"] is None
    assert not checker.state()["downloading"]


def ready(make, gh=None, **kw):
    gh = gh or GitHub("0.4.0")
    checker = make(gh, **kw)
    assert checker.check_now().status == "available"
    return gh, checker


def test_download_and_install_launches_then_calls_on_installed(make, tmp_path):
    events, progress = [], []
    holder = {}

    def on_change():
        value = holder["c"].state()["progress"]
        if value:
            progress.append(value)

    gh, checker = ready(make, on_change=on_change,
                        launcher=lambda path: events.append(("launch", Path(path))),
                        on_installed=lambda: events.append("installed"))
    holder["c"] = checker
    checker.download_and_install()
    assert wait_for(lambda: len(events) == 2)
    finished(checker)
    assert events == [("launch", tmp_path / "update" / gh.name), "installed"]
    assert checker.state()["download_error"] is None
    assert progress and progress[-1][1] == len(gh.payload)


def test_progress_notifications_are_throttled(make):
    counts = {}
    for interval in (0.0, 1000.0):
        calls = []
        gh, checker = ready(make, on_change=lambda: calls.append(1), progress_interval=interval)
        calls.clear()
        checker.download_and_install()
        assert wait_for(lambda: checker.installed)
        finished(checker)
        counts[interval] = len(calls)
    assert counts[1000.0] < counts[0.0]                                     # 4 chunks
    assert counts[1000.0] <= 4


class Gate:
    def __init__(self):
        self.entered, self.release = threading.Event(), threading.Event()

    def __call__(self):
        self.entered.set()
        self.release.wait(5)


def responsive(fn):
    box = []
    thread = threading.Thread(target=lambda: box.append(fn()), daemon=True)
    thread.start()
    thread.join(1.0)
    assert box, "blocked"
    return box[0]


def test_download_does_not_block_and_runs_only_once(make):
    gate = Gate()
    gh, checker = ready(make)
    gh.setup_hook = gate
    try:
        started = time.monotonic()
        checker.download_and_install()
        assert time.monotonic() - started < 1.0
        assert gate.entered.wait(3)
        assert [t.daemon for t in downloads()] == [True]
        assert responsive(checker.state)["downloading"] is True             # §14.18
        assert responsive(checker.check_now).status == "available"
        checker.download_and_install()
        assert len(downloads()) == 1
    finally:
        gate.release.set()
    finished(checker)
    assert gh.urls().count(gh.base + gh.name) == 1 and len(checker.launched) == 1


def test_bridge_keeps_forwarding_while_download_is_stuck(make, world, running):
    gate, line = Gate(), b'{"k":"live"}\r\n'
    bridge = running()
    assert wait_for(lambda: bridge.status()["board_connected"])
    gh, checker = ready(make)
    gh.setup_hook = gate
    try:
        checker.download_and_install()
        assert gate.entered.wait(3)
        world.dev("COM21").feed(line)
        assert wait_for(lambda: line in world.dev("COM5").written())
        assert checker.state()["downloading"]
    finally:
        gate.release.set()
    finished(checker)


@pytest.mark.parametrize("where", ["launcher", "on_change", "on_installed"])
def test_no_checker_lock_is_held_during_callbacks(make, where):
    results, holder = [], {}

    def probe(*a):
        if "c" not in holder:                 # on_change from the check inside ready()
            return
        box = []
        thread = threading.Thread(target=lambda: box.append(holder["c"].state()), daemon=True)
        thread.start()
        thread.join(1.0)
        results.append(bool(box))

    gh, checker = ready(make, **{where: probe})
    holder["c"] = checker
    results.clear()
    checker.download_and_install()
    assert wait_for(lambda: results)
    finished(checker)
    assert all(results)


def test_checksum_failure_never_launches_and_error_is_cleared_on_retry(make, tmp_path):
    gh, checker = ready(make)
    good = gh.sums
    gh.sums = f"{'0' * 64}  {gh.name}\n".encode()
    checker.download_and_install()
    assert wait_for(lambda: checker.state()["download_error"] is not None)
    finished(checker)
    assert checker.state()["download_error"].kind == "checksum"
    assert checker.launched == [] and checker.installed == []
    assert files(tmp_path / "update") == []
    gh.sums, gate = good, Gate()
    gh.setup_hook = gate
    try:
        checker.download_and_install()
        assert gate.entered.wait(3)
        assert checker.state()["download_error"] is None                    # §14.5
    finally:
        gate.release.set()
    assert wait_for(lambda: checker.installed)


@pytest.mark.parametrize("kind", ["cancelled", "launch"])
def test_launch_failure_does_not_call_on_installed(make, kind):
    def launcher(path):
        raise up().UpdateError(kind, "Could not start the installer")

    gh, checker = ready(make, launcher=launcher)
    checker.download_and_install()
    assert wait_for(lambda: gh.base + gh.name in gh.urls())
    finished(checker)
    assert checker.installed == []
    error = checker.state()["download_error"]
    if kind == "launch":
        assert error.kind == "launch"
    else:
        assert error is None or error.kind == "cancelled"


def test_on_installed_exception_is_swallowed(make):
    calls = []

    def boom():
        calls.append(1)
        raise RuntimeError("x")

    gh, checker = ready(make, on_installed=boom)
    checker.download_and_install()
    assert wait_for(lambda: calls)
    finished(checker)
    assert checker.state()["download_error"] is None


@pytest.mark.parametrize("frozen", [False, None])
def test_dev_run_checks_but_never_downloads(make, monkeypatch, frozen):
    monkeypatch.delattr(sys, "frozen", raising=False)
    gh, checker = ready(make, frozen=frozen, flash_active=lambda: True)     # §14.15 order
    checker.download_and_install()
    assert wait_for(lambda: checker.state()["download_error"] is not None)
    finished(checker)
    error = checker.state()["download_error"]
    assert error.kind == "launch" and str(error) == DEV_MESSAGE
    assert gh.urls() == [LATEST_URL] and checker.launched == []


def test_flash_in_progress_blocks_the_download(make):
    gh, checker = ready(make, flash_active=lambda: True)
    checker.download_and_install()
    assert wait_for(lambda: checker.state()["download_error"] is not None)
    finished(checker)
    error = checker.state()["download_error"]
    assert error.kind == "flash_active" and str(error) == FLASHING
    assert gh.urls() == [LATEST_URL] and checker.launched == [] and checker.installed == []


def test_flash_started_during_download_blocks_the_launch(make, tmp_path):
    active = {"on": False}
    gh, checker = ready(make, flash_active=lambda: active["on"])
    gh.setup_hook = lambda: active.update(on=True)
    checker.download_and_install()
    assert wait_for(lambda: checker.state()["download_error"] is not None)
    finished(checker)
    assert checker.state()["download_error"].kind == "flash_active"
    assert checker.launched == [] and checker.installed == []
    assert (tmp_path / "update" / gh.name).read_bytes() == gh.payload       # §14.16 kept


# ================================================================ config §7, §12.6
def test_config_update_check_default_and_roundtrip(tmp_path):
    from tools.bridge import config
    path = tmp_path / "bridge.json"
    assert config.DEFAULTS["update_check"] is True
    assert config.load(path)["update_check"] is True
    config.save({**config.load(path), "update_check": False}, path)
    assert json.loads(path.read_text("utf-8"))["update_check"] is False
    assert config.load(path)["update_check"] is False


@pytest.mark.parametrize("value", [0, 1, "false", None, []])
def test_config_update_check_accepts_only_bool(tmp_path, value):
    from tools.bridge import config
    path = tmp_path / "bridge.json"
    path.write_text(json.dumps({"update_check": value}), "utf-8")
    assert config.load(path)["update_check"] is True
    config.save({**config.DEFAULTS, "update_check": value}, path)
    assert json.loads(path.read_text("utf-8"))["update_check"] is True


# ================================================================ §14.19-§14.22
@pytest.mark.parametrize("raised", [True, False])
@pytest.mark.parametrize("where", ["SHA256SUMS.txt", ".exe"])
@pytest.mark.parametrize("code,kind", [(404, "http"), (403, "rate_limit"), (429, "rate_limit"),
                                       (500, "http")])
def test_download_http_errors(tmp_path, code, kind, where, raised):
    gh = GitHub()

    def opener(request, timeout=None):
        if not request.full_url.endswith(where):
            return gh(request, timeout=timeout)
        if raised:
            raise http_error(code)
        return Response(b"nope", code)

    with pytest.raises(up().UpdateError) as info:
        up().download_and_verify(release_of(gh), tmp_path, opener=opener)
    assert info.value.kind == kind and files(tmp_path) == []                  # §14.22(c)


def test_download_exactly_at_the_size_cap_is_requested(tmp_path):
    gh = GitHub()
    try:                                    # the short payload may or may not be accepted
        download(gh, tmp_path, release_of(gh, setup_size=200 * MB))
    except up().UpdateError as error:
        assert error.kind != "too_large"
    assert gh.base + gh.name in gh.urls()                                     # §14.22(b), M10


class OnlyGetcode:
    """A response without `.status`."""

    def __init__(self, inner):
        self._inner = inner

    def read(self, n=None):
        return self._inner.read(n)

    def getcode(self):
        return self._inner.status

    def __enter__(self):
        return self

    def __exit__(self, *a):
        return False


def test_responses_with_only_getcode_work(tmp_path):
    gh = GitHub()

    def opener(request, timeout=None):
        return OnlyGetcode(gh(request, timeout=timeout))

    release = up().fetch_latest(opener=opener)
    assert release == release_of(gh)                                          # §14.22(g)
    path = up().download_and_verify(release, tmp_path, opener=opener)
    assert path.read_bytes() == gh.payload
    gh.api_status = 403
    with pytest.raises(up().UpdateError) as info:
        up().fetch_latest(opener=opener)
    assert info.value.kind == "rate_limit"


def test_first_delay_is_used_before_the_first_check(make):
    gh = GitHub()
    checker = make(gh, first_delay=0.01, interval=30.0)
    checker.start()
    assert wait_for(lambda: len(gh.requests) == 1, timeout=2.0)
    time.sleep(0.25)
    assert len(gh.requests) == 1                                              # §14.22(a)
    checker.stop()
    late = GitHub()
    checker = make(late, first_delay=30.0, interval=0.01)
    checker.start()
    time.sleep(0.25)
    checker.stop()
    assert late.requests == []


def test_last_check_survives_a_later_failure(make):
    gh = GitHub("0.4.0")
    checker = make(gh)
    checker.check_now()
    good = checker.state()["last_check"]
    assert good is not None
    time.sleep(0.05)
    gh.api_error = urllib.error.URLError("x")
    assert checker.check_now().status == "error"
    state = checker.state()
    assert state["last_check"] == good and state["last_error"].kind == "offline"   # §14.22(f)


class FakeMutexDll:
    def __init__(self, handle):
        self.opened, self.closed = [], []

        def OpenMutexW(access, inherit, name):
            self.opened.append((access, inherit, name))
            return handle

        def CloseHandle(value):
            self.closed.append(value)
            return 1

        self.OpenMutexW, self.CloseHandle = OpenMutexW, CloseHandle


@pytest.mark.skipif(os.name != "nt", reason="Windows mutex")
@pytest.mark.parametrize("handle", [0x55, None])
def test_flash_mutex_active_opens_the_named_mutex(monkeypatch, handle):
    dll, loaded = FakeMutexDll(handle), []
    monkeypatch.setattr(ctypes, "WinDLL", lambda name, **k: loaded.append(name) or dll)
    assert up().flash_mutex_active() is bool(handle)                          # §14.22(e)
    assert loaded == ["kernel32"]
    (access, inherit, name), = dll.opened
    assert name == "CenterMonitorFlashMutex" and access == 0x00100000 and not inherit
    assert list(dll.OpenMutexW.argtypes) == [ctypes.c_uint32, ctypes.c_int, ctypes.c_wchar_p]
    assert dll.OpenMutexW.restype is ctypes.c_void_p
    assert dll.closed == ([handle] if handle else [])
    if handle:
        assert list(dll.CloseHandle.argtypes) == [ctypes.c_void_p]


def test_flash_mutex_active_is_false_off_windows(monkeypatch):
    function = up().flash_mutex_active

    def forbidden(*a, **k):
        raise AssertionError("WinDLL used off Windows")

    with monkeypatch.context() as m:
        m.setattr(ctypes, "WinDLL", forbidden, raising=False)
        m.setattr(os, "name", "posix")
        active = function()
    assert active is False


# ---------------------------------------------------- redirects §14.19 (default opener, offline)
@pytest.fixture
def wire(monkeypatch):
    """Real urllib opener chain with the transport replaced; sockets stay blocked by conftest."""
    state = SimpleNamespace(routes={}, seen=[])

    def answer(handler, request):
        url = request.full_url
        state.seen.append(url)
        code, value = state.routes[url]
        headers = email.message.Message()
        if code != 200:
            headers["Location"] = value
        response = urllib.response.addinfourl(
            io.BytesIO(value if code == 200 else b""), headers, url, code)
        response.msg = "OK" if code == 200 else "Found"
        return response

    monkeypatch.setattr(urllib.request.OpenerDirector, "open", REAL_OPENER_OPEN)
    monkeypatch.setattr(urllib.request.HTTPSHandler, "https_open", answer)
    monkeypatch.setattr(urllib.request.HTTPHandler, "http_open", answer)
    return state


def routes_for(gh):
    return {LATEST_URL: (200, json.dumps(gh.release).encode()),
            gh.base + "SHA256SUMS.txt": (200, gh.sums),
            gh.base + gh.name: (200, gh.payload)}


@pytest.mark.parametrize("code", [301, 302, 303, 307])
@pytest.mark.parametrize("which", ["api", "sums", "setup"])
def test_insecure_redirect_is_refused(wire, tmp_path, which, code):
    gh = GitHub()
    wire.routes = routes_for(gh)
    url = {"api": LATEST_URL, "sums": gh.base + "SHA256SUMS.txt", "setup": gh.base + gh.name}[which]
    wire.routes[url] = (code, "http://evil.example/x")
    with pytest.raises(up().UpdateError) as info:
        if which == "api":
            up().fetch_latest()
        else:
            up().download_and_verify(release_of(gh), tmp_path)
    assert info.value.kind == "bad_data"
    assert str(info.value) == "Insecure redirect refused"
    assert not [u for u in wire.seen if u.startswith("http://")]              # not followed
    assert files(tmp_path) == []


def test_https_redirect_is_followed(wire, tmp_path):
    gh = GitHub()
    wire.routes = routes_for(gh)
    url, cdn = gh.base + gh.name, "https://objects.githubusercontent.com/setup"
    wire.routes[cdn] = wire.routes[url]
    wire.routes[url] = (302, cdn)
    assert up().fetch_latest() == release_of(gh)
    assert up().download_and_verify(release_of(gh), tmp_path).read_bytes() == gh.payload
    assert cdn in wire.seen


# ---------------------------------------------------- guard before launch §14.20
def swap_after_verification(path):
    """flash_active hook: 2nd call happens after the download was verified, before the guard."""
    calls = []

    def flash_active():
        calls.append(1)
        if len(calls) == 2:
            path.write_bytes(b"evil" * 1000)
        return False

    return flash_active


def test_file_swapped_after_verification_is_not_launched(make, tmp_path):
    gh = GitHub("0.4.0")
    target = tmp_path / "update" / gh.name
    gh, checker = ready(make, gh, flash_active=swap_after_verification(target))
    checker.download_and_install()
    assert wait_for(lambda: checker.state()["download_error"] is not None)
    finished(checker)
    assert checker.state()["download_error"].kind == "checksum"               # §14.22(j)
    assert checker.launched == [] and checker.installed == []
    assert not target.exists()


def test_guard_open_runs_before_launch_and_its_failure_is_io(make):
    events = []

    def flash_active():
        events.append("flash")
        return False

    def guard_open(*args, **kwargs):
        events.append("guard")
        raise OSError("locked")

    gh, checker = ready(make, flash_active=flash_active, guard_open=guard_open)
    checker.download_and_install()
    assert wait_for(lambda: checker.state()["download_error"] is not None)
    finished(checker)
    assert events == ["flash", "flash", "guard"]
    assert checker.state()["download_error"].kind == "io"
    assert checker.launched == [] and checker.installed == []


@pytest.mark.skipif(os.name != "nt", reason="Windows share modes")
@pytest.mark.parametrize("fails", [False, True])
def test_file_cannot_be_changed_while_the_installer_is_launched(make, tmp_path, fails):
    refused = []

    def launcher(path):
        for attempt in (lambda: open(path, "wb").close(), lambda: os.remove(path),
                        lambda: os.replace(path, str(path) + ".moved")):
            try:
                attempt()
                refused.append(False)
            except PermissionError:
                refused.append(True)
        if fails:
            raise up().UpdateError("launch", "Could not start the installer")

    gh, checker = ready(make, launcher=launcher)
    checker.download_and_install()
    assert wait_for(lambda: len(refused) == 3)
    finished(checker)
    assert refused == [True, True, True]                                      # §14.20
    target = tmp_path / "update" / gh.name
    assert target.read_bytes() == gh.payload
    os.remove(target)                                             # handle closed afterwards


@pytest.mark.skipif(os.name != "nt", reason="Windows share modes")
def test_guard_closes_the_file_when_fdopen_fails(make, monkeypatch, tmp_path):
    """§14.24: a failure after the handle was taken must not leak it."""
    calls, failed = [], []

    def broken(fd, *a, **k):
        failed.append(fd)
        raise OSError("fdopen failed")

    def flash_active():
        calls.append(1)
        if len(calls) == 2:                   # verified, the guard comes next
            monkeypatch.setattr(os, "fdopen", broken)
        return False

    gh, checker = ready(make, flash_active=flash_active)
    checker.download_and_install()
    assert wait_for(lambda: checker.state()["download_error"] is not None)
    finished(checker)
    assert len(failed) == 1                   # the guard did go through os.fdopen
    assert checker.state()["download_error"].kind == "io"
    assert checker.launched == [] and checker.installed == []
    target = tmp_path / "update" / gh.name
    os.remove(target)                         # PermissionError here = the handle leaked
