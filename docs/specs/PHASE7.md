# Phase 7 — Bridge ตรวจอัปเดตจาก GitHub

Requirement: R-CM-008 · Coding Owner: Claude Opus 5.5 · 2026-12-25
ฐานโค้ด: working tree หลัง Phase 9 (ยังไม่ commit) — Phase 9 ต้องไม่พัง (เทสต์ Phase 9 ทั้งหมดผ่านต่อ)

## 1. Scope

แก้ได้เฉพาะ:

- `tools/bridge/updater.py` (ใหม่)
- `tools/bridge/config.py` · `tools/bridge/tray.py` · `tools/bridge/settings_ui.py` · `tools/bridge/__main__.py`
- `installer/build.ps1` (ฝังไฟล์ VERSION ลง bundle เท่านั้น)
- `README.md` (หัวข้อการอัปเดต)
- `tools/bridge/tests/` (Test Author เท่านั้น)

ห้ามแตะ: `src/`, `lib/`, `installer/CenterMonitor.iss`, `installer/VERSION`, `tools/bridge/core.py`, `detect.py`, `flash.py`, `flash_ui.py`, `routing.py`, `ui_thread.py`, `autostart.py`, `requirements.txt` · **ไม่เพิ่ม dependency** (ใช้ `urllib.request`, `hashlib`, `json` ของ stdlib) · ห้ามแตะงาน Phase 8 ที่ยังไม่ commit

กติกา Phase 9 ใช้ต่อ: Tk ทุกตัวอยู่บน BridgeUI ผ่าน `ui.call` เท่านั้น · ห้ามเรียก Tk จาก thread อื่น

## 2. รุ่นของตัวเอง

- `updater.current_version() -> str | None`
  - frozen (`sys.frozen`): อ่าน `Path(sys.executable).parent / "VERSION"`
  - dev: อ่าน `<repo>/installer/VERSION` (repo = `Path(__file__).resolve().parents[2]`)
  - ตัดช่องว่าง/BOM · ต้องตรง `^\d+\.\d+\.\d+$` · อ่านไม่ได้/ไม่ตรง → None
- `installer/build.ps1`: เพิ่ม `'--add-data', "$(Join-Path $PSScriptRoot 'VERSION');."` ในคำสั่ง PyInstaller (ไฟล์ไปอยู่ข้าง exe เพราะ `--contents-directory .`)
- `current_version()` เป็น None → ไม่เช็กอัตโนมัติ · เช็กเองได้ผล "Cannot read the installed version"

## 3. เลขรุ่น

- `parse_version(text) -> tuple[int, int, int] | None`: รับ `X.Y.Z` หรือ `vX.Y.Z` (ตัว v เล็ก/ใหญ่) เท่านั้น · อย่างอื่น (มี suffix `-rc1`, 4 ส่วน, ว่าง, ไม่ใช่ str) → None
- ใหม่กว่า = tuple มากกว่าแบบเทียบทีละช่อง

## 4. ติดต่อ GitHub

- ค่าคงที่: `LATEST_URL = "https://api.github.com/repos/epinephrinerx/CenterMonitor/releases/latest"` · `SETUP_PREFIX = "CenterMonitor-Setup-"` · `SUMS_NAME = "SHA256SUMS.txt"`
- ทุกคำขอ: header `User-Agent: CenterMonitorBridge/<ver หรือ unknown>` และ (เฉพาะ API) `Accept: application/vnd.github+json` · timeout 10 s · **ไม่มีข้อมูลอื่นของผู้ใช้/เครื่อง** · ไม่ใช้ token
- injectable: ฟังก์ชันทั้งหมดรับ `opener` (default = `urllib.request.urlopen`) ที่เรียกแบบ `opener(request, timeout=...)` และคืน object ที่มี `.read(n)`/`.status` (หรือ `.getcode()`)/context manager — เทสต์ส่ง fake
- `fetch_latest(opener=None) -> Release` โดย `Release` = dataclass `version: str` (ไม่มี v), `tag`, `setup_name`, `setup_url`, `setup_size: int`, `sums_url`
  - ตอบไม่ใช่ 200 / JSON เสีย / field ขาด → `UpdateError`
  - `draft` หรือ `prerelease` เป็น true → `UpdateError(kind="no_release")`
  - tag ต้อง parse ได้ (§3) · ต้องมี asset ชื่อ **ตรง** `CenterMonitor-Setup-<version>.exe` และ `SHA256SUMS.txt` · URL ต้องขึ้นต้น `https://` · ไม่ครบ → `UpdateError(kind="bad_data")`
- `UpdateError(Exception)` มี `.kind` ∈ {`offline`, `rate_limit`, `http`, `bad_data`, `no_release`, `checksum`, `too_large`, `no_version`} และข้อความภาษาอังกฤษสั้นสำหรับผู้ใช้
  - `URLError`/`socket.timeout`/`ConnectionError`/`OSError` ระหว่างเชื่อม → `offline`
  - HTTP 403 หรือ 429 → `rate_limit` · HTTP อื่นที่ไม่ใช่ 200 → `http`
- ห้าม exception อื่นหลุดออกจาก `fetch_latest`/`download_and_verify` (ห่อเป็น `UpdateError`)

## 5. ดาวน์โหลดและตรวจ

- `download_and_verify(release, dest_dir, opener=None, progress=None) -> Path`
  1. โหลด `SHA256SUMS.txt` (≤ 64 KB; เกิน → `bad_data`) · บรรทัดรูป `<64 hex>␠␠<name>` หรือ `<64 hex>␠*<name>` คั่นด้วย LF หรือ CRLF · หา `release.setup_name` (ชื่อตรงตัว) · ไม่เจอ → `bad_data`
  2. `release.setup_size` > 200 MB → `too_large` (ไม่โหลด)
  3. โหลด setup เป็นชิ้น 64 KB ลง `<dest_dir>/<setup_name>.part` · `progress(done_bytes, total_bytes)` หลังแต่ละชิ้น (total = setup_size) · ได้เกิน setup_size หรือ 200 MB → หยุด `too_large`
  4. SHA256 ของไฟล์ (hex ตัวเล็ก) ≠ ค่าใน SUMS (เทียบแบบไม่สนตัวพิมพ์) → ลบ `.part` → `UpdateError(kind="checksum")`
  5. ตรง → `os.replace(.part, <dest_dir>/<setup_name>)` → คืน path
  - ล้มกลางทาง → ลบ `.part` เสมอ · `dest_dir` สร้างเองถ้าไม่มี
- `default_download_dir()` = `%TEMP%\CenterMonitor\update` (`tempfile.gettempdir()`)
- `launch_installer(path)` = `os.startfile(str(path))` (UAC ขึ้นเองเพราะ setup ขอ admin) · ล้ม (`OSError`) → `UpdateError(kind="http")` ข้อความ "Could not start the installer" · ไม่ส่ง argument ใด ๆ ให้ setup · bridge ไม่ต้องปิดตัวเอง (setup ปิดให้ด้วย AppMutex/StopBridge ที่มีอยู่)

## 6. `UpdateChecker` (รันเบื้องหลัง)

```python
class UpdateChecker:
    def __init__(self, config_getter, on_change=None, *, opener=None, version=None,
                 first_delay=10.0, interval=24*3600.0, download_dir=None): ...
    def start(self) -> None        # thread daemon ชื่อ "UpdateCheck"
    def stop(self, timeout=2.0) -> None
    def check_now(self) -> CheckResult   # block (เรียกจาก worker thread เท่านั้น ห้ามจาก BridgeUI/tray callback ตรง ๆ)
    def download_and_install(self) -> None  # ไม่ block: เริ่ม thread "UpdateDownload" ถ้ายังไม่มีตัวที่ทำงานอยู่
    def state(self) -> dict        # snapshot thread-safe
```

- `config_getter()` คืน config ปัจจุบัน (dict) · `version` default = `current_version()`
- loop: รอ `first_delay` วินาที แล้วเช็ก · จากนั้นทุก `interval` · ใช้ `threading.Event.wait` (stop ตื่นทันที) · **ก่อนเช็กอัตโนมัติทุกครั้ง** อ่าน `config_getter().get("update_check", True)` — False → ไม่ติดต่อเครือข่าย (ข้ามรอบ) · version None → ไม่เช็กอัตโนมัติ
- เช็กอัตโนมัติล้มเหลว → เก็บ error ใน state เงียบ ๆ ไม่แจ้งผู้ใช้ · รอบหน้าตามปกติ
- `check_now()` (manual) ไม่สน `update_check` · คืน `CheckResult(status, release=None, error=None)` โดย status ∈ {`available`, `latest`, `error`}
- `state()` keys: `current` (str|None), `available` (Release|None), `last_check` (float epoch|None — เวลาที่เช็ก **สำเร็จ** ล่าสุด), `last_error` (UpdateError|None), `downloading` (bool), `progress` ((done,total)|None), `download_error` (UpdateError|None)
- พบรุ่นใหม่กว่า `current` → `available = release` · เท่า/เก่ากว่า → `available = None`
- `on_change()` ถูกเรียก (จาก thread ของ checker) ทุกครั้งที่ `available`, `downloading`, `progress` (ไม่เกินทุก 0.5 s), `download_error` เปลี่ยน · exception ใน `on_change` ถูกกลืน
- `download_and_install()`: ไม่มี `available` หรือกำลังโหลด → ไม่ทำอะไร · ไม่งั้น thread `UpdateDownload`: `download_and_verify` → `launch_installer` · error → `download_error` · การโหลดไม่ถือ lock ร่วมกับ `Bridge` (ข้อมูลไปบอร์ดเดินต่อ)
- `stop()`: ปลุก loop, join ≤ timeout · download ที่ค้างปล่อยให้จบเอง (daemon)

## 7. config

- `DEFAULTS["update_check"] = True` · `_merge` รับเฉพาะ bool · `save` เขียน key นี้ (ค่าที่ไม่ใช่ bool → True)
- เวลาเช็กล่าสุดไม่บันทึกลงไฟล์ (อยู่ใน memory ของ checker)

## 8. tray

- `run_tray(bridge, open_settings, quit_callback, open_flash=None, updater=None, on_check=None, on_update=None)` — argument ใหม่เป็น keyword มี default · ไม่ส่ง → เมนู/ทูลทิปเหมือน Phase 9 ทุกอย่าง
- เมนู (ลำดับ): 3 แถวสถานะ · Flash firmware… · Settings… (default) · **Check for updates…** (เมื่อ `on_check`) · **Update to X.Y.Z** (มองเห็นเฉพาะเมื่อ `updater.state()["available"]` และไม่ได้กำลังโหลด; เรียก `on_update`) · Start/Stop bridge · Quit
- tooltip: ต่อท้าย ` · Update X.Y.Z` เมื่อมีรุ่นใหม่ · ` · Downloading update NN%` ระหว่างโหลด · ตัดที่ 127 ตัวเหมือนเดิม (ส่วน update ต้องอยู่ในข้อความที่ตัดแล้ว: ถ้ายาวเกินให้ตัดส่วนสถานะด้านหน้าแทน)
- พบรุ่นใหม่ครั้งแรกของแต่ละเวอร์ชัน (ต่อการรันหนึ่งครั้ง) → `icon.notify("Version X.Y.Z is available. Right-click the tray icon to update.", "CenterMonitor Bridge")` (ครอบ try/except)
- loop ของ tray ที่มีอยู่ (ทุก 1 s) อัปเดต tooltip/เมนูจาก `updater.state()` · สีไอคอนไม่เปลี่ยนเพราะการอัปเดต

## 9. `__main__.py` (โหมด tray)

- สร้าง `UpdateChecker(config.load, on_change=<ไม่ต้องมีก็ได้>)` หลัง `ui.start()` → `start()` · `finally` → `stop()` ก่อน `ui.stop()`
- `on_check` (จาก tray thread): start thread `"UpdateManual"` → `check_now()` → แสดงผลผ่าน `ui.call` ด้วย messagebox (parent = root ที่ซ่อนของ UiThread):
  - `available` → `askyesno("CenterMonitor Bridge", "Version X.Y.Z is available (installed A.B.C). Download and install now?")` → Yes → `checker.download_and_install()`
  - `latest` → `showinfo(..., "CenterMonitor Bridge A.B.C is the latest version.")`
  - `error` → `showwarning(..., "Could not check for updates: <error message>")`
  - กดซ้ำขณะ manual check ยังทำอยู่ → ไม่เริ่มตัวที่สอง
- `on_update` → `checker.download_and_install()`
- download error (เห็นจาก `on_change`/state) → `ui.call` messagebox `showerror(..., "Update failed: <message>")` ครั้งเดียวต่อ error · kind `checksum` ใช้ข้อความ "The downloaded installer is damaged (SHA-256 mismatch). It was deleted; try again later."
- `--no-tray`, `--flash`, `--set-autostart`, ตัวที่สอง: ไม่สร้าง checker (ไม่ติดต่อ GitHub)

## 10. Settings

- `SettingsWindow(initial, on_save, bridge=None, ui=None, updater=None)`
- แถวใหม่ต่อจาก "Start with Windows": `Checkbutton` "Check for updates automatically" (ค่าเริ่มจาก `initial.get("update_check", True)`) · ถัดไป Label `Version A.B.C · last checked HH:MM` (เวลาท้องถิ่น `%Y-%m-%d %H:%M`; ยังไม่เคย → `not checked yet`; version None → `Version unknown`) · ไม่มี updater → Label แสดงเฉพาะ version จาก `updater`-less (`current_version()`)
- แถว error/ปุ่มเลื่อนลงตาม (ลำดับและข้อความ widget อื่นคงเดิม)
- Save ใส่ `values["update_check"] = <bool>` · `save_settings` เดิมบันทึกผ่าน `config.save` (checker อ่านค่าใหม่รอบถัดไปเอง)

## 11. README

- หัวข้อสั้น "Updates": เช็กตอนเปิดและทุก 24 ชม. · เมนู Check for updates… / Update to … · ตรวจ SHA-256 ก่อนเปิดตัวติดตั้ง · ปิดได้ใน Settings · ติดต่อเฉพาะ api.github.com/github.com

## 12. เทสต์ที่ต้องมี (Test Author)

1. `parse_version` / เทียบรุ่น: `0.3.10 > 0.3.9`, `v1.0.0`, ปฏิเสธ `1.0`, `1.0.0-rc1`, `""`, None
2. `current_version`: frozen (patch `sys.frozen`/`sys.executable` ไปที่ tmp) · dev · ไฟล์มี BOM/ช่องว่าง · ไฟล์ไม่มี/ไม่ตรงรูป → None
3. `fetch_latest` ด้วย fake opener: release ปกติ · prerelease/draft → `no_release` · asset ขาด/ชื่อไม่ตรงรุ่น · tag เสีย · JSON เสีย · 403/429 → `rate_limit` · 500 → `http` · URLError/timeout → `offline` · header User-Agent/Accept และ timeout ถูก · URL ไม่ใช่ https → `bad_data`
4. `download_and_verify`: ตรง → ไฟล์สุดท้ายอยู่ ไม่มี `.part` · SHA ไม่ตรง → `checksum` และไม่มีไฟล์เหลือ · SUMS แบบ CRLF และ `*name` · ชื่อไม่อยู่ใน SUMS · ขนาดเกิน · เครือข่ายขาดกลางทาง → ไม่มีไฟล์เหลือ · progress ถูกเรียก
5. `UpdateChecker`: รุ่นใหม่กว่า → available + on_change · เท่า/เก่ากว่า → None · `update_check=False` → opener ไม่ถูกเรียกในรอบอัตโนมัติ แต่ `check_now()` ยังเรียก · error อัตโนมัติไม่ raise · version None → ไม่เช็กอัตโนมัติ · stop ตื่นทันที (first_delay ยาว) · download_and_install ซ้ำ → ตัวเดียว · checksum ผิด → `launch_installer` ไม่ถูกเรียก · โหลดไม่บล็อก thread อื่น (เช่น `Bridge` จำลองส่งข้อมูลต่อได้ระหว่าง opener ค้าง)
6. config: default True · bool เท่านั้น · save/load round-trip
7. tray: ไม่มี updater → เมนูเท่าเดิม · มี → ลำดับเมนู · "Update to X.Y.Z" มองเห็นเฉพาะเมื่อ available · tooltip ต่อท้าย + ไม่เกิน 127 · notify ครั้งเดียวต่อเวอร์ชัน
8. Settings: checkbox ค่าเริ่ม/บันทึก `update_check` · label version/last check · แถวอื่นคงเดิม
9. `__main__`: โหมด tray สร้าง/เริ่ม/หยุด checker · โหมดอื่นไม่สร้าง · on_check แสดง messagebox ตามผลผ่าน `ui.call` · manual ซ้ำไม่ซ้อน
10. ไม่มีเทสต์ใดติดต่อเครือข่ายจริง (เทสต์ต้อง fail ถ้าใช้ `urllib.request.urlopen` จริง — patch ให้ raise)

## 13. Definition of Done

- เทสต์ bridge ผ่านทั้งหมด (ยกเว้น flaky ที่รู้จัก) รวมเทสต์ Phase 9
- `installer/build.ps1` parse ได้ (`pwsh -NoProfile -Command "$null = [scriptblock]::Create((Get-Content installer/build.ps1 -Raw))"`)
- ไม่มีไฟล์นอก §1 เปลี่ยน · `git diff --check` สะอาด
- เกณฑ์บนเครื่องจริงของ R-CM-008 ต้องมี release ใหม่บน GitHub — ทำเมื่อผู้ใช้สั่ง release เท่านั้น

## 14. Decisions

ข้อใน §14 ทับ §1–§13 เมื่อขัดกัน

1. **Bridge ปิดตัวเองหลังเปิด setup (A1):** `launch_installer` สำเร็จ → bridge ปิดแบบเดียวกับเมนู Quit (หยุด checker, `bridge.stop()`, ปิด tray, `ui.stop()`, ปล่อย mutex) ภายใน 3 s เพื่อให้ `AppMutex` ของ setup ผ่านและพอร์ตบอร์ดว่าง · ถ้า setup เช็ก mutex ก่อน bridge ปิดเสร็จ ผู้ใช้จะเห็น dialog ของ Inno ที่กด OK ลองใหม่ได้ — ยอมรับ · **กำลัง flash อยู่** (มี named mutex `CenterMonitorFlashMutex` อยู่ — เปิดด้วย `OpenMutexW` ได้) → ไม่ดาวน์โหลด แสดง `showwarning("CenterMonitor Bridge", "Finish the firmware flash before updating.")` · `.iss` ไม่แก้
   - กลไก: `UpdateChecker(..., on_installed=None)` เรียก `on_installed()` (จาก thread ดาวน์โหลด) หลัง `launch_installer` สำเร็จ · `__main__` ส่ง callback ที่สั่ง quit ของ tray (`run_tray` รับ keyword ใหม่ `quit_event: threading.Event | None` — set แล้ว loop ของ tray เรียก `quit_callback()` และ `icon.stop()` เหมือนกดเมนู Quit)
2. **HTTP (A2):** จับ `urllib.error.HTTPError` **ก่อน** `URLError`/`OSError` · รองรับทั้ง HTTPError ที่ raise และ response ที่คืน status ≠ 200 · API ตอบ 404 → `no_release` · 403/429 → `rate_limit` · อื่น → `http`
3. **test_config เดิม (A3):** Test Author ปรับ `test_config.py::test_saved_file_format` และ `::test_save_is_atomic_safe_valid_json_and_no_leftover_tmp` ให้รวม `"update_check": True`
4. **test_phase9_main fixture (A4):** Test Author ปรับ fixture `app` ให้รับ keyword ใหม่ (`updater`, `on_check`, `on_update`, `quit_event`) และ fake `UpdateChecker` ที่ `tools.bridge.updater.UpdateChecker` · assertion ของ Phase 9 คงเดิม · `__main__` import `UpdateChecker` จาก `.updater` ภายใน `main()` (patch ที่ module ต้นทาง)
5. **on_change ใน `__main__` (A5):** `__main__` ต้องส่ง `on_change` · callback นี้อ่าน `state()` แล้วสั่ง Tk ผ่าน `ui.call` เท่านั้น · แสดง download error ครั้งเดียวต่อ object error (เทียบ identity) · `download_and_install()` ล้าง `download_error = None` ตอนเริ่ม · title ทุก dialog = `"CenterMonitor Bridge"` · ข้อความ error = `"Update failed: " + message` · `checksum` ใช้ message = `"The downloaded installer is damaged (SHA-256 mismatch). It was deleted; try again later."` (จึงขึ้นต้น "Update failed: " ด้วย)
6. **label Settings (A6):** ข้อความตรงตัว: `Version {v} · last checked {YYYY-MM-DD HH:MM}` / `Version {v} · not checked yet` · `updater is None` → `Version {v}` · `v = "unknown"` เมื่อไม่มีรุ่น · รีเฟรชใน `poll_board_status` ที่มีอยู่ (ไม่เพิ่ม poller) · Variable ใหม่ `master=win`
7. **tray (A7):** `updater is None` หรือ `on_update is None` → **ไม่มี** item "Update to …" ใน `icon.menu` (ไม่ใช่แค่ซ่อน) · `on_check is None` → ไม่มี "Check for updates…" · text callable ปลอดภัยเมื่อ available เป็น None (คืน `"Update"`) · เพิ่ม `(available_version, downloading)` ในค่าที่เทียบก่อน `icon.update_menu()` · tooltip: downloading ทับ available · `NN = 0` ถ้า progress None หรือ total ≤ 0 ไม่งั้น `min(100, done*100//total)` · ตัด: `base[:127-len(suffix)] + suffix`
8. **เปิด setup (A8):** `OSError` ที่ `winerror == 1223` (ผู้ใช้กด No ที่ UAC) → `UpdateError(kind="cancelled")` — ไม่แสดง dialog error, bridge ไม่ปิด · `OSError` อื่นตอนเปิด → kind `"launch"` · error ไฟล์ในเครื่อง (สร้างโฟลเดอร์, เขียน `.part`, `os.replace`) → kind `"io"` และลบ `.part` · เพิ่ม `cancelled`, `launch`, `io` ในชุด kind ของ §4
9. **ดาวน์โหลด (A9):** `size` ต้องเป็น int (ไม่ใช่ bool) > 0 ไม่งั้น `bad_data` · หน่วย: ชิ้น `64*1024` · เพดาน `200*1024*1024` · SUMS ≤ `64*1024` byte · ถอดด้วย `utf-8-sig` (ถอดไม่ได้ → `bad_data`) ข้ามบรรทัดว่าง · ไฟล์ปลายทางเดิมที่มีอยู่ถูกแทนที่ · แทนที่ไม่ได้ → `io`
10. **API (A10):** ใช้ key `tag_name`, `draft`, `prerelease`, `assets[].name`, `assets[].size`, `assets[].browser_download_url` · JSON ไม่ใช่ dict / key ขาด / ชนิดผิด → `bad_data` · อ่าน body API ด้วย `.read(n)` เพดาน `1024*1024` (เกิน → `bad_data`) · ทุก `read` เรียกแบบมี `n` · timeout 10 s ทุกคำขอ · `fetch_latest(opener=None, version=None)` และ `download_and_verify(..., version=None)` — `version` ใช้ใน User-Agent (None → `unknown`) · checker ส่ง version ของตัวเอง
11. **UpdateChecker (A11):** `check_now()` อัปเดต state และเรียก `on_change` เหมือนรอบอัตโนมัติ · version None → ไม่เรียก opener คืน `CheckResult("error", error=UpdateError("no_version", "Cannot read the installed version"))` · `start()` ซ้ำ = no-op · `start()` หลัง `stop()` = no-op · `stop()` ก่อน `start()` = no-op · seam: `UpdateChecker(..., launcher=None, progress_interval=0.5, flash_active=None)` — `launcher` default `launch_installer`, `flash_active` default ฟังก์ชันเช็ก `CenterMonitorFlashMutex` (ข้อ 1) · flash active → `download_error = UpdateError("flash_active", "Finish the firmware flash before updating.")` (dialog ใช้ `showwarning` ข้อความนี้ตรง ๆ ไม่มี "Update failed: ")
12. **dev / ตัวเลข (A12):** ใช้ `getattr(sys, "frozen", False)` · regex `^[vV]?([0-9]+)\.([0-9]+)\.([0-9]+)$` (ASCII) · `parse_version` ไม่ตัดช่องว่าง (มีช่องว่าง → None); `current_version` ตัดช่องว่าง/BOM ก่อน · **ไม่ frozen (รันจาก source):** เช็กได้ แต่ไม่ดาวน์โหลด/ไม่เปิด setup — `download_and_install()` ตั้ง `download_error = UpdateError("launch", "Updates install only in the installed app. Download the installer from the GitHub release page.")`
13. **manual check (A13):** guard ค้างจน dialog ผลลัพธ์ปิด (ปล่อยทันทีถ้า `ui.call` คืน False) · `messagebox` import จาก `tkinter` ที่ module ต้นทาง
14. **README (A14):** ระบุ `api.github.com`, `github.com` และ CDN ไฟล์ release ของ GitHub (`*.githubusercontent.com`)
15. **dev guard ฉีดได้ (A2-1):** `UpdateChecker(..., frozen=None)` — None → `getattr(sys, "frozen", False)` · เทสต์ส่ง `frozen=True` · ลำดับใน `download_and_install`: ไม่มี available/กำลังโหลด → no-op · `not frozen` → error `launch` (§14.12) · `flash_active()` → error `flash_active` · แล้วจึงดาวน์โหลด
16. **เช็ก flash ซ้ำก่อนเปิด setup (A2-2):** หลังดาวน์โหลดและตรวจ SHA ผ่าน เช็ก `flash_active()` อีกครั้ง **ก่อน** `launcher(path)` · active → error `flash_active` ไม่เปิด setup ไม่ปิด bridge (ไฟล์ที่โหลดแล้วเก็บไว้)
17. **quit_event (A2-3):** loop ของ tray รอด้วย `quit_event.wait(...)`/ช่วงสั้น ≤ 0.2 s เพื่อให้เห็นภายใน 0.2 s · quit ทำครั้งเดียว: ใช้ `stopping` แบบ check-and-set (ทั้งเมนู Quit และ quit_event) · `on_installed()` เรียกหลัง `launcher` สำเร็จ นอก try ของการโหลด และกลืน exception (ไม่ตั้ง `download_error`)
18. **lock ของ checker (A2-4):** `UpdateChecker` ห้ามถือ lock ภายในระหว่าง I/O เครือข่าย, `launcher`, `on_change()`, `on_installed()` · lock ใช้แค่ตอนอ่าน/เขียน state · `state()` ต้องเรียกจาก callback ได้ไม่ deadlock · เพิ่ม `flash_active` ในชุด kind ของ §4

### รอบรีวิว (Reviewer1, Reviewer2, Inspector B)

19. **redirect ต้องเป็น https (R2-1 High, R1-3):** default opener ของ updater สร้างด้วย `urllib.request.build_opener` + `HTTPRedirectHandler` ที่ override `redirect_request` — URL ปลายทางไม่ขึ้นต้น `https://` → raise `UpdateError("bad_data", "Insecure redirect refused")` (ไม่ติดตาม) · ใช้กับทุกคำขอ (API, SUMS, setup) · ต้องไม่มี exception อื่นหลุด
20. **กันสลับไฟล์ก่อนเปิด (R2-2, R1-2):** ก่อน `launcher(path)`: เปิดไฟล์ที่ตรวจแล้วโดยห้ามคนอื่นเขียน/ลบ (Windows: `CreateFileW(GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING)` ผ่าน ctypes — ไม่ให้ `FILE_SHARE_WRITE`/`FILE_SHARE_DELETE`) → อ่านผ่าน handle นั้นแล้ว hash ใหม่ → ไม่ตรงกับค่าใน SUMS → ลบไฟล์ (หลังปิด handle) และ `checksum` ไม่เปิด · ตรง → เรียก `launcher(path)` ขณะยังถือ handle → ปิด handle หลัง `launcher` คืน (สำเร็จหรือ error) · เปิด handle ไม่ได้ → `io` · ไม่ใช่ nt: hash ซ้ำอย่างเดียว · seam: `UpdateChecker(..., guard_open=None)` default ฟังก์ชันจริง (เทสต์ฉีด fake ได้) · ลำดับ: ตรวจ SHA ตอนโหลด → เช็ก flash (§14.16) → เปิด guard + hash ซ้ำ → launcher → ปิด guard → `on_installed`
21. **dialog ไม่บล็อกคิว BridgeUI (R1-1):** fn ที่ `__main__` ส่งผ่าน `ui.call` เพื่อแสดง messagebox ต้องแค่ `root.after(0, <ฟังก์ชันที่เปิด dialog>)` แล้วคืนทันที (dialog เปิดจาก Tk callback → คิวยังทำงาน, Settings/Flash/สัญญาณตัวที่สองยังเปิดได้ระหว่าง dialog เปิด) · guard ของ manual check (§14.13) ปล่อยเมื่อ dialog ปิด · ห้ามแตะ `ui_thread.py`
22. **เทสต์เพิ่ม (IB-1..8):** (a) `first_delay` สั้น + `interval` ยาว → เช็กครั้งแรกเร็วและไม่ซ้ำทันที · `first_delay` ยาว → ไม่เช็กก่อน stop (M19) · (b) `setup_size = 200*1024*1024` พอดี → ยังร้องขอ setup URL (M10) · (c) HTTP 404/403/429/500 ระหว่างดาวน์โหลด SUMS และ setup → `http`/`rate_limit`/`rate_limit`/`http` และไม่มี `.part` เหลือ · `test_download_network_failure_leaves_nothing` assert `kind == "offline"` (M34) · (d) `draft="false"`, `prerelease=1` → `bad_data` (M04) · (e) `flash_mutex_active()` ด้วย fake `ctypes.WinDLL`: ชื่อ `CenterMonitorFlashMutex`, signature, handle มี/ไม่มี, non-nt · (f) `last_check` คงเดิมเมื่อเช็กสำเร็จแล้วตามด้วยล้มเหลว · (g) response ที่มีแค่ `.getcode()` · (h) conftest กัน `http.client.HTTPConnection.connect`/`HTTPSConnection.connect` ด้วย · (i) redirect ไป http ถูกปฏิเสธ (§14.19) — ทดสอบ handler โดยไม่ใช้เครือข่าย · (j) ไฟล์ถูกสลับหลังตรวจ → ไม่ launch, `checksum` (§14.20) · (k) ระหว่าง dialog ผลอัปเดตเปิดอยู่ `ui.call` ตัวอื่นยังถูกรัน (§14.21)
23. **harness Tk (R1 stall):** อาการ "BridgeUI did not run the function" เกิดจากเทสต์สร้าง Tk interpreter ใหม่บน thread ใหม่ > ~120 ตัวใน process เดียว (Reviewer1 ทำซ้ำได้ด้วย tkinter ล้วน) ไม่ใช่ bug ของโปรแกรม (โปรแกรมสร้าง Tk ตัวเดียวต่อ process) · Test Author แก้ฝั่งเทสต์ให้จำนวน Tk ต่อ process ต่ำ (เช่น แชร์ `UiThread` ระดับ module/session ในเทสต์ที่ไม่ได้ทดสอบ lifecycle ของ UiThread เอง หรือแยกไฟล์ UI ไปรันใน subprocess) โดยไม่ลดสิ่งที่ assert
24. **fd รั่วใน `open_guarded` (R2 รอบ 2, Low):** ถ้า `os.fdopen()` (หรือขั้นใดหลัง `open_osfhandle`) ล้ม ต้อง `os.close(fd)` · ถ้าล้มก่อน `open_osfhandle` รับ handle ไป ต้อง `CloseHandle(handle)` · แล้ว raise ต่อ (ผลเป็น `io` ตาม §14.20) · เทสต์: บังคับ `os.fdopen` ให้ raise → fd/handle ถูกปิด (ไฟล์ลบได้ทันทีหลังล้ม) และผล `io`
