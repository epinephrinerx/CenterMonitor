"""Check GitHub for a newer release, download it, verify it and start setup (PHASE7)."""
import ctypes
import hashlib
import json
import os
import re
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from dataclasses import dataclass
from pathlib import Path

LATEST_URL = "https://api.github.com/repos/epinephrinerx/CenterMonitor/releases/latest"
SETUP_PREFIX = "CenterMonitor-Setup-"
SUMS_NAME = "SHA256SUMS.txt"
TIMEOUT = 10
CHUNK = 64 * 1024
MAX_SETUP = 200 * 1024 * 1024
MAX_SUMS = 64 * 1024
MAX_API = 1024 * 1024
CHECKSUM_MESSAGE = ("The downloaded installer is damaged (SHA-256 mismatch). "
                    "It was deleted; try again later.")
FLASH_MESSAGE = "Finish the firmware flash before updating."
SOURCE_MESSAGE = ("Updates install only in the installed app. "
                  "Download the installer from the GitHub release page.")


class UpdateError(Exception):
    def __init__(self, kind, message):
        super().__init__(message)
        self.kind = kind
        self.message = message


@dataclass
class Release:
    version: str
    tag: str
    setup_name: str
    setup_url: str
    setup_size: int
    sums_url: str


@dataclass
class CheckResult:
    status: str                      # "available", "latest" or "error"
    release: Release = None
    error: UpdateError = None


def current_version():
    try:
        if getattr(sys, "frozen", False):
            base = Path(sys.executable).parent
        else:
            base = Path(__file__).resolve().parents[2] / "installer"
        text = (base / "VERSION").read_text(encoding="utf-8-sig").strip()
    except (OSError, UnicodeError):
        return None
    return text if re.fullmatch(r"\d+\.\d+\.\d+", text, re.ASCII) else None


def parse_version(text):
    if not isinstance(text, str):
        return None
    match = re.fullmatch(r"[vV]?([0-9]+)\.([0-9]+)\.([0-9]+)", text)
    if not match:
        return None
    try:
        return tuple(int(part) for part in match.groups())
    except ValueError:
        return None


def _offline():
    return UpdateError("offline", "Cannot connect to GitHub")


def _http_error(code, api):
    if api and code == 404:
        return UpdateError("no_release", "No published release was found")
    if code in (403, 429):
        return UpdateError("rate_limit", "GitHub rate limit reached; try again later")
    return UpdateError("http", f"GitHub returned HTTP {code}")


def _close(response):
    try:
        response.close()
    except Exception:
        pass


class _HttpsOnlyRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        if not newurl.lower().startswith("https://"):
            raise UpdateError("bad_data", "Insecure redirect refused")
        return super().redirect_request(req, fp, code, msg, headers, newurl)


def _default_open(request, timeout):
    return urllib.request.build_opener(_HttpsOnlyRedirect).open(request, timeout=timeout)


def _open(url, opener, version, api=False):
    headers = {"User-Agent": f"CenterMonitorBridge/{version or 'unknown'}"}
    if api:
        headers["Accept"] = "application/vnd.github+json"
    try:
        request = urllib.request.Request(url, headers=headers)
        response = (opener or _default_open)(request, timeout=TIMEOUT)
        status = getattr(response, "status", None)
        if status is None:
            status = response.getcode()
    except urllib.error.HTTPError as exc:    # before OSError: it is a subclass of URLError
        _close(exc)
        raise _http_error(exc.code, api) from None
    except UpdateError:
        raise
    except Exception:
        raise _offline() from None
    if status != 200:
        _close(response)
        raise _http_error(status, api)
    return response


def _read(response, size):
    try:
        return response.read(size)
    except Exception:
        raise _offline() from None


def _fetch_small(url, opener, version, cap, api=False):
    response = _open(url, opener, version, api)
    try:
        data = bytearray()
        while len(data) <= cap:
            chunk = _read(response, cap + 1 - len(data))
            if not chunk:
                return bytes(data)
            data += chunk
        raise UpdateError("bad_data", "The release information is too large")
    finally:
        _close(response)


def _valid_size(size):
    return isinstance(size, int) and not isinstance(size, bool) and size > 0


def _bad_data():
    return UpdateError("bad_data", "The release information is not valid")


def _parse_release(body):
    try:
        data = json.loads(body.decode("utf-8-sig"))
        draft, prerelease = data["draft"], data["prerelease"]
        if not isinstance(draft, bool) or not isinstance(prerelease, bool):
            raise _bad_data()
        if draft or prerelease:
            raise UpdateError("no_release", "No published release was found")
        tag = data["tag_name"]
        if parse_version(tag) is None:
            raise _bad_data()
        version = tag.lstrip("vV")
        name = f"{SETUP_PREFIX}{version}.exe"
        assets = {asset["name"]: asset for asset in data["assets"]}
        setup, sums = assets[name], assets[SUMS_NAME]
        size = setup["size"]
        urls = setup["browser_download_url"], sums["browser_download_url"]
        if not _valid_size(size) or not all(isinstance(u, str) and u.startswith("https://") for u in urls):
            raise _bad_data()
    except UpdateError:
        raise
    except Exception:
        raise _bad_data() from None
    return Release(version, tag, name, urls[0], size, urls[1])


def fetch_latest(opener=None, version=None):
    return _parse_release(_fetch_small(LATEST_URL, opener, version, MAX_API, api=True))


def _expected_sha(body, name):
    try:
        text = body.decode("utf-8-sig")
    except UnicodeError:
        raise UpdateError("bad_data", "The checksum file is not valid") from None
    for line in text.split("\n"):
        match = re.fullmatch(r"([0-9a-fA-F]{64}) [ *](.+)", line.rstrip("\r"))
        if match and match.group(2) == name:
            return match.group(1).lower()
    raise UpdateError("bad_data", "The installer is missing from the checksum file")


def _download(release, dest_dir, opener, progress, version):
    expected = _expected_sha(_fetch_small(release.sums_url, opener, version, MAX_SUMS), release.setup_name)
    total = release.setup_size
    if not _valid_size(total):
        raise _bad_data()
    too_large = UpdateError("too_large", "The installer download is too large")
    if total > MAX_SETUP:
        raise too_large
    dest = Path(dest_dir)
    dest.mkdir(parents=True, exist_ok=True)
    target = dest / release.setup_name
    part = dest / (release.setup_name + ".part")
    try:
        digest = hashlib.sha256()
        response = _open(release.setup_url, opener, version)
        try:
            with open(part, "wb") as output:
                done = 0
                while True:
                    chunk = _read(response, CHUNK)
                    if not chunk:
                        break
                    done += len(chunk)
                    if done > total or done > MAX_SETUP:
                        raise too_large
                    output.write(chunk)
                    digest.update(chunk)
                    if progress:
                        progress(done, total)
        finally:
            _close(response)
        if digest.hexdigest() != expected:
            raise UpdateError("checksum", CHECKSUM_MESSAGE)
        os.replace(part, target)
        return target, expected
    finally:
        try:
            part.unlink()
        except OSError:
            pass


def _verified_download(release, dest_dir, opener, progress, version):
    """(path, sha256 from the checksum file)."""
    try:
        return _download(release, dest_dir, opener, progress, version)
    except UpdateError:
        raise
    except Exception:
        raise UpdateError("io", "Could not save the installer") from None


def download_and_verify(release, dest_dir, opener=None, progress=None, version=None):
    return _verified_download(release, dest_dir, opener, progress, version)[0]


def open_guarded(path):
    """Open for reading so that nobody can rewrite, rename or delete the file until close()."""
    if os.name != "nt":
        return open(path, "rb")
    import msvcrt
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.CreateFileW.argtypes = (ctypes.c_wchar_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_void_p,
                                   ctypes.c_uint32, ctypes.c_uint32, ctypes.c_void_p)
    kernel.CreateFileW.restype = ctypes.c_void_p
    kernel.CloseHandle.argtypes = (ctypes.c_void_p,)
    # GENERIC_READ, FILE_SHARE_READ only, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL
    handle = kernel.CreateFileW(str(path), 0x80000000, 0x1, None, 3, 0x80, None)
    if handle in (None, ctypes.c_void_p(-1).value):
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        fd = msvcrt.open_osfhandle(handle, os.O_RDONLY | os.O_BINARY)
    except BaseException:
        kernel.CloseHandle(handle)
        raise
    try:
        return os.fdopen(fd, "rb")
    except BaseException:
        try:
            os.close(fd)
        except OSError:    # fdopen may have closed it already
            pass
        raise


def default_download_dir():
    return Path(tempfile.gettempdir()) / "CenterMonitor" / "update"


def launch_installer(path):
    try:
        os.startfile(str(path))
    except OSError as exc:
        if getattr(exc, "winerror", None) == 1223:    # the user answered No at the UAC prompt
            raise UpdateError("cancelled", "The update was cancelled") from None
        raise UpdateError("launch", "Could not start the installer") from None


def flash_mutex_active():
    """True while any process holds the firmware flash marker (flash_ui)."""
    if os.name != "nt":
        return False
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.OpenMutexW.argtypes = (ctypes.c_uint32, ctypes.c_int, ctypes.c_wchar_p)
    kernel.OpenMutexW.restype = ctypes.c_void_p
    kernel.CloseHandle.argtypes = (ctypes.c_void_p,)
    handle = kernel.OpenMutexW(0x00100000, False, "CenterMonitorFlashMutex")
    if not handle:
        return False
    kernel.CloseHandle(handle)
    return True


class UpdateChecker:
    """Background checks. The lock only guards state: never held across I/O or callbacks."""

    def __init__(self, config_getter, on_change=None, *, opener=None, version=None,
                 first_delay=10.0, interval=24 * 3600.0, download_dir=None, launcher=None,
                 progress_interval=0.5, flash_active=None, frozen=None, on_installed=None,
                 guard_open=None):
        self._config_getter = config_getter
        self._on_change = on_change
        self._opener = opener
        self._version = current_version() if version is None else version
        self._first_delay = first_delay
        self._interval = interval
        self._download_dir = default_download_dir() if download_dir is None else download_dir
        self._launcher = launcher or launch_installer
        self._progress_interval = progress_interval
        self._flash_active = flash_active or flash_mutex_active
        self._frozen = getattr(sys, "frozen", False) if frozen is None else frozen
        self._on_installed = on_installed
        self._guard_open = guard_open or open_guarded
        self._lock = threading.Lock()
        self._stop = threading.Event()
        self._thread = None
        self._notified = 0.0
        self._state = {"current": self._version, "available": None, "last_check": None,
                       "last_error": None, "downloading": False, "progress": None,
                       "download_error": None}

    def start(self):
        with self._lock:
            if self._thread is not None or self._stop.is_set():
                return
            self._thread = threading.Thread(target=self._loop, name="UpdateCheck", daemon=True)
            self._thread.start()

    def stop(self, timeout=2.0):
        with self._lock:
            thread = self._thread
            if thread is None:
                return
            self._stop.set()
        if thread is not threading.current_thread():
            thread.join(timeout)

    def state(self):
        with self._lock:
            return dict(self._state)

    def _set(self, **values):
        with self._lock:
            self._state.update(values)

    def _changed(self):
        if self._on_change:
            try:
                self._on_change()
            except Exception:
                pass

    def _loop(self):
        delay = self._first_delay
        while not self._stop.wait(delay):
            delay = self._interval
            try:
                if self._version is not None and self._config_getter().get("update_check", True):
                    self.check_now()
            except Exception:
                pass

    def check_now(self):
        try:
            if self._version is None:
                raise UpdateError("no_version", "Cannot read the installed version")
            release = fetch_latest(self._opener, version=self._version)
            latest, current = parse_version(release.version), parse_version(self._version)
            if current is None:
                raise UpdateError("no_version", "Cannot read the installed version")
        except UpdateError as exc:
            self._set(last_error=exc)
            self._changed()
            return CheckResult("error", error=exc)
        newer = release if latest > current else None
        self._set(available=newer, last_check=time.time(), last_error=None)
        self._changed()
        return CheckResult("available", release=newer) if newer else CheckResult("latest")

    def _flash_busy(self):
        try:
            return bool(self._flash_active())
        except Exception:
            return False

    def download_and_install(self):
        with self._lock:
            release = self._state["available"]
            if release is None or self._state["downloading"]:
                return
        refusal = None
        if not self._frozen:
            refusal = UpdateError("launch", SOURCE_MESSAGE)
        elif self._flash_busy():
            refusal = UpdateError("flash_active", FLASH_MESSAGE)
        if refusal:
            self._set(download_error=refusal)
            self._changed()
            return
        with self._lock:
            if self._state["downloading"]:
                return
            self._state.update(downloading=True, progress=None, download_error=None)
            self._notified = float("-inf")
        self._changed()
        threading.Thread(target=self._install, args=(release,), name="UpdateDownload", daemon=True).start()

    def _progress(self, done, total):
        now = time.monotonic()
        with self._lock:
            self._state["progress"] = (done, total)
            notify = now - self._notified >= self._progress_interval
            if notify:
                self._notified = now
        if notify:
            self._changed()

    def _launch_verified(self, path, expected):
        """Hash again and launch while holding the file, so it cannot be swapped in between."""
        unreadable = UpdateError("io", "Could not open the downloaded installer")
        try:
            guard = self._guard_open(path)
        except Exception:
            raise unreadable from None
        try:
            try:
                digest = hashlib.sha256()
                for chunk in iter(lambda: guard.read(CHUNK), b""):
                    digest.update(chunk)
            except Exception:
                raise unreadable from None
            intact = digest.hexdigest() == expected
            if intact:
                self._launcher(path)
        finally:
            try:
                guard.close()
            except Exception:
                pass
        if not intact:
            try:
                Path(path).unlink()
            except OSError:
                pass
            raise UpdateError("checksum", CHECKSUM_MESSAGE)

    def _install(self, release):
        error = None
        try:
            path, expected = _verified_download(release, self._download_dir, self._opener,
                                                self._progress, self._version)
            if self._flash_busy():    # a flash may have started during the download
                raise UpdateError("flash_active", FLASH_MESSAGE)
            self._launch_verified(path, expected)
        except UpdateError as exc:
            error = exc
        except Exception:
            error = UpdateError("launch", "Could not start the installer")
        self._set(downloading=False, progress=None, download_error=error)
        self._changed()
        if error is None and self._on_installed:
            try:
                self._on_installed()
            except Exception:
                pass
