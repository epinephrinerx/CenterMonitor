# Phase 9 — Bridge: Tk thread เดียว + เปิด Settings เมื่อเปิดโปรแกรม/คลิก tray

Requirements: R-CM-012 (แครช) · R-CM-013 (เปิด Settings) · Coding Owner: Claude Opus 5.5 · 2026-12-25

## 1. Scope

แก้ได้เฉพาะ:

- `tools/bridge/ui_thread.py` (ใหม่)
- `tools/bridge/settings_ui.py` · `tools/bridge/flash_ui.py` · `tools/bridge/__main__.py` · `tools/bridge/tray.py` · `tools/bridge/autostart.py`
- `tools/bridge/tests/` (Test Author เท่านั้น)

ห้ามแตะ: `src/`, `lib/`, `installer/`, `tools/bridge/core.py`, `detect.py`, `flash.py`, `routing.py`, `config.py`, `requirements.txt` · ไม่เพิ่ม dependency · working tree มีงาน Phase 8 (firmware) ที่ยังไม่ commit — ห้ามแตะ/ย้อน

## 2. สาเหตุ (หลักฐาน)

- Event Log: `CenterMonitorBridge.exe` 0.3.1 แครชใน `tcl86t.dll` exception 0x80000003 (Tcl_Panic)
- `SettingsWindow._run` และ `FlashWindow._run` สร้าง `tk.Tk()` ใน thread ใหม่ทุกครั้งที่เปิดหน้าต่าง หลังปิด ตัว Tk interpreter (`root.tk`, tkapp) ติดอยู่ใน reference cycle ของ closure → garbage collector บน thread อื่น (main/tray/worker) dealloc tkapp → `Tcl_AsyncDelete: async handler deleted by the wrong thread` → process ตาย
- ทำซ้ำได้: `scratchpad/repro_tk.py` (เปิด SettingsWindow จริง ให้ `after(800, destroy)` บน thread UI แล้ว `gc.collect()` บน main) แครชรอบแรก exit 3 ข้อความเดียวกัน

**หลักที่แก้:** tkapp ต้องมีตัวเดียวตลอดอายุ process สร้างและ dealloc บน thread เดียวกัน · ไม่มี thread อื่นเรียก Tk API

## 3. `ui_thread.py` — `UiThread`

```python
class UiThread:
    def __init__(self): ...
    def start(self) -> None          # สร้าง thread ชื่อ "BridgeUI" (daemon=True) แล้วรอจน root พร้อม (≤ 5 s)
    def call(self, fn) -> bool       # ส่ง fn(root) ไปรันบน BridgeUI · thread-safe · คืน False ถ้ายังไม่ start หรือ stop แล้ว (fn ไม่ถูกรัน)
    def stop(self, timeout=2.0) -> None  # ขอให้จบ แล้ว join · เรียกซ้ำได้ · เรียกจาก BridgeUI เองห้าม join ตัวเอง
    @property
    def thread(self) -> threading.Thread | None
```

พฤติกรรม:

1. บน BridgeUI: `root = tk.Tk()` → `root.withdraw()` (ไม่มีหน้าต่างว่างโผล่) → poll คิวด้วย `root.after(50, …)` → `root.mainloop()`
2. fn แต่ละตัวรันใน try/except — exception ไม่ทำให้ loop ตาย (กลืนไว้; ห้ามพิมพ์ลง `sys.stderr` ถ้าเป็น None)
3. `stop`: BridgeUI รัน fn ที่ค้างในคิวทิ้ง (ไม่รัน) → `root.destroy()` → ลบ reference ของ root ทั้งหมด → `gc.collect()` **บน BridgeUI** → thread จบ · `UiThread` ห้ามเก็บ root เป็น attribute ที่อยู่ต่อหลัง thread จบ (เพื่อให้ tkapp dealloc บน BridgeUI)
4. ถ้า `tk.Tk()` ล้ม (TclError) → `start` คืนโดย thread จบ และ `call` คืน False ตลอด (ไม่ raise)
5. `report_callback_exception` ของ root ต้องไม่พึ่ง `sys.stderr` (exe แบบ windowed มี stderr = None)

## 4. หน้าต่าง Settings / Flash เป็น `Toplevel`

### 4.1 ทั่วไป

- `SettingsWindow(initial, on_save, bridge=None, ui=None)` · `FlashWindow(bridge, config, firmware_dir, ui=None)` — `ui` คือ `UiThread`; ถ้า None ให้ใช้ตัวที่ส่งมาภายหลังไม่ได้ → `show()` คืนเฉย ๆ (ไม่สร้าง thread Tk เอง)
- `show(...)` เรียกจาก thread ไหนก็ได้ → `ui.call(...)` เท่านั้น ห้ามแตะ Tk ใน `show`
- บน BridgeUI: ถ้าหน้าต่างของ instance นี้เปิดอยู่ (`winfo_exists()`) → `deiconify()`, `lift()`, `focus_force()` · ไม่งั้นสร้าง `tk.Toplevel(root)` แล้ววาง widget **เหมือนเดิมทุกตัว** (ข้อความ ลำดับ grid/pack ขนาด ค่าเริ่ม validation)
- `tk.StringVar/BooleanVar(master=<Toplevel>)` · `messagebox`/`filedialog` ใช้ `parent=<Toplevel>`
- ห้ามเรียก `mainloop()`/`wait_window()` ในหน้าต่าง
- ตัด `threading.Thread` ที่รัน Tk, `_ready`, `_raise_requested`/`_raise` และ polling ของ raise ออก (การยกหน้าต่างทำใน `_open` ตรง ๆ)
- worker thread เดิม (WiFi action, netsh scan, flash worker, `scan_worker`) คงเดิม: ส่งผลผ่าน `queue.Queue` ที่ poll ด้วย `after` บน BridgeUI เท่านั้น
- polling (`poll_wifi`, `poll_board_status`, `poll_events`) ต้องหยุดเมื่อหน้าต่างถูกทำลาย: ตรวจ `winfo_exists()` **ก่อน**แตะ widget และไม่ตั้ง `after` ต่อ · `after` id ที่ค้างให้ `after_cancel` ตอนปิดถ้าทำได้ · TclError จากหน้าต่างที่ถูกทำลายแล้วห้ามหลุดออก
- ปิดหน้าต่าง (Save สำเร็จ / Cancel / Close / ปุ่ม X / flash เสร็จแบบ close_when_done) → `destroy()` Toplevel → ล้าง reference ของ instance ไปยังหน้าต่าง → `root.after_idle(gc.collect)` (เก็บ cycle ของหน้าต่างบน BridgeUI)

### 4.2 Flash เพิ่มเติม

- `self.result` คงความหมายเดิม (None ระหว่างทำ / bool หลัง flash)
- เพิ่ม `self.closed: threading.Event` — clear ตอนเปิดหน้าต่างใหม่ · set เมื่อหน้าต่างถูกทำลาย หรือเมื่อจบโดยไม่สร้างหน้าต่าง (กรณี `board_mode == "wifi"` แสดง messagebox "USB only" ด้วย `parent=root` ที่ซ่อนอยู่ของ UiThread แล้ว set)
- `show(port=None, firmware=None)` ขณะเปิดอยู่ → แค่ยกหน้าต่าง (argument ใหม่ถูกละ เหมือนเดิม)

### 4.3 โหมด `--flash` (`_flash_mode`)

- กรณี `_tray_running()` คง messagebox เดิม (main thread, ไม่มี thread Tk อื่น) ไม่ต้องแก้
- ไม่งั้น: `ui = UiThread(); ui.start()` → `FlashWindow(None, config.load(), _firmware_dir(), ui=ui).show(args.port, args.firmware)` → รอ `window.closed` (ถ้า `ui.call` คืน False → คืน 1) → `ui.stop()` → คืน `0 if window.result is True else 1`
- main thread ห้ามแตะ Tk ในเส้นทางนี้

## 5. `__main__.py` — เปิดโปรแกรมแล้วเข้า Settings

1. parser เพิ่ม `--autostart` (`store_true`, help: "started by Windows at login")
2. โหมด tray (ไม่ใช่ `--no-tray`, `--flash`, `--set-autostart`, `--esptool-worker`):
   - **ได้ mutex (ตัวแรก):** สร้าง named event ทันทีหลังได้ mutex: `CreateEventW(None, False, False, "CenterMonitorBridgeShowSettings")` (auto-reset, session-local — ไม่มี `Global\`) → start `Bridge` เหมือนเดิม → `ui = UiThread(); ui.start()` → สร้าง `SettingsWindow(..., ui=ui)` และ `FlashWindow(..., ui=ui)` → start thread `"SettingsSignal"` (daemon) วน `WaitForSingleObject(event, 500)` จน stop; เมื่อ signaled → `settings.show()` → **ถ้าไม่มี `--autostart`** เรียก `settings.show()` หนึ่งครั้งก่อน `run_tray` → `run_tray(...)` เหมือนเดิม → `finally`: หยุด SettingsSignal (join ≤ 1 s) · `CloseHandle(event)` · `ui.stop()` · `bridge.stop()` · `_release_mutex()`
   - **ไม่ได้ mutex (มีตัวเปิดอยู่):** `_release_mutex()` → ถ้า **ไม่มี** `--autostart`: `OpenEventW(EVENT_MODIFY_STATE=0x0002, False, "CenterMonitorBridgeShowSettings")` → ได้ handle → `SetEvent` → `CloseHandle` → คืน 0 · เปิด event ไม่ได้ → คืน 1 · มี `--autostart` → คืน 1 เงียบ ๆ (ไม่ส่งสัญญาณ)
   - CLI override (`--board` ฯลฯ) ของตัวที่สองถูกละ (ไม่ส่งข้าม process)
   - non-Windows (`os.name != "nt"`): ไม่สร้าง/เปิด event · ตัวแรกยังเปิด Settings ตามข้อ `--autostart` ได้
3. ctypes: ตั้ง `argtypes/restype` ของ `CreateEventW`, `OpenEventW`, `SetEvent`, `WaitForSingleObject`, `CloseHandle` ให้ชัด (handle = `c_void_p`) แบบเดียวกับ `_acquire_mutex`
4. `save_settings` คงเดิม (เรียก `autostart.set_enabled` ซึ่งจะเขียนค่าใหม่ตามข้อ 6)

## 6. `autostart.py`

- `set_enabled(True, exe)` เขียน `REG_SZ` = `"<exe>" --autostart` (quote เฉพาะ path, เว้นวรรคหนึ่งตัว) · ส่วนอื่นคงเดิม
- `is_enabled()` คงเดิม (ค่าเก่าที่ไม่มี flag ก็นับว่าเปิด)
- installer เรียก `--set-autostart on` ทุกครั้งที่ติดตั้งโดยเลือก task "Start with Windows" (ไม่เลือก → `off` ลบค่า) → ค่าเก่าถูกเขียนใหม่ (ไม่ต้องแก้ installer)

## 7. `tray.py`

- เมนู "Settings…" เป็น `default=True` → pystray (win32) เรียกเมื่อคลิกซ้าย (`WM_LBUTTONUP`) · ดับเบิลคลิก = สองครั้ง → ครั้งที่สองแค่ยกหน้าต่าง
- ลำดับ ข้อความ และการทำงานของเมนูอื่นคงเดิม · signature `run_tray` คงเดิม

## 8. เทสต์ที่ต้องมี (Test Author)

1. **Regression แครช (subprocess):** สคริปต์ลูกใช้ Tk จริง: `UiThread` + `SettingsWindow` และ `FlashWindow` (bridge=None, `list_ports.comports` → [] ) เปิด–ปิด สลับกัน ≥ 5 รอบ (ปิดด้วย `ui.call` ที่ destroy หน้าต่าง) และสร้าง garbage + `gc.collect()` บน main thread ระหว่างรอบ แล้ว `ui.stop()` → exit code 0 และ stderr ไม่มี `Tcl_AsyncDelete` · ถ้าเครื่องไม่มี Tk/display → skip · timeout 60 s
2. `UiThread`: fn รันบน thread ชื่อ "BridgeUI" · `call` ก่อน `start`/หลัง `stop` คืน False และไม่รัน · exception ใน fn ไม่หยุด fn ถัดไป · `stop` ซ้ำได้และ thread จบ
3. Settings/Flash: `show()` สองครั้ง → Toplevel เดียว ครั้งที่สองยก (deiconify/lift/focus_force) · ปิดแล้ว `show()` → หน้าต่างใหม่ · ไม่มี Tk call จาก thread อื่นนอก BridgeUI
4. Flash: `closed` set เมื่อปิด และในกรณี wifi · `--flash` คืน 0/1 ตาม `result`
5. `__main__`: ตัวแรกไม่มี `--autostart` → `settings.show` ถูกเรียกก่อน `run_tray` · มี `--autostart` → ไม่ถูกเรียก · ตัวที่สองไม่มี `--autostart` → SetEvent ถูกเรียก คืน 0 · ตัวที่สองมี `--autostart` → ไม่ SetEvent · event signaled → `settings.show` (ใช้ fake kernel32)
6. `autostart.set_enabled(True, r"C:\P F\b.exe")` → `"C:\P F\b.exe" --autostart`
7. tray: item "Settings…" เป็น default และเรียก `open_settings`
8. เทสต์เดิมที่อ้าง `_run`/`tk.Tk` ของ FlashWindow (`test_detect.py` fixture `flash_window`, `test_flash_layout.py`) ปรับตาม interface ใหม่ โดยคงสิ่งที่เทสต์ตรวจไว้เท่าเดิม

## 9. Definition of Done

- เทสต์ bridge ทั้งหมดผ่าน (ยกเว้น flaky ที่รู้จัก `test_client_outbound_buffer_64kb_cap_closes_client_before_stall_timeout` ถ้าล้มต้องรันแยกผ่าน)
- Integrator รันสคริปต์ทำซ้ำนอก repo (scratchpad) แบบที่ปรับใช้ interface ใหม่ แล้วไม่แครช (ไม่ใช่งานของ Writing Owner)
- ไม่มีไฟล์นอก §1 เปลี่ยน · `git diff --check` สะอาด
- บนเครื่องจริง (ผู้ใช้): เกณฑ์ R-CM-012/013

## 11. Decisions

ข้อใน §11 ทับข้อความใน §1–§9 เมื่อขัดกัน

1. **ทางปิดเดียว (A1, A6):** ทุกหน้าต่าง bind `<Destroy>` บน Toplevel (ทำงานเฉพาะ `event.widget is win`) ไปที่ `_cleanup()` ตัวเดียว · ทุกทางออก (Save สำเร็จ, Cancel, Close, ปุ่ม X, `close_when_done`, `UiThread.stop`) แค่ `win.destroy()` · `_cleanup()` ทำบน BridgeUI ตามลำดับ: `after_cancel` ทุก id ที่ค้าง (ข้อ 3) → set `closing` (Settings) / `scan_cancel` (Flash) → `self._win = None` และล้าง attribute อื่นของ instance ที่อ้าง widget/Variable → Flash: `closed.set()` → `root.after_idle(gc.collect)` · เรียกซ้ำได้ไม่พัง
2. **ไม่มีอะไรนอก BridgeUI ถือ tkapp หลัง `stop()` (A1, A2):** `UiThread.stop` บน BridgeUI: `for w in root.winfo_children(): w.destroy()` (→ `<Destroy>` → cleanup) → `root.destroy()` → ลบตัวแปร root → `gc.collect()` → thread จบ · หลัง `stop()` คืน ไม่มี object ที่ thread อื่นเข้าถึงได้ซึ่งอ้าง tkapp (instance ของหน้าต่าง, closure, Variable) · `Variable.__del__` ที่ถูก GC จาก thread อื่นระหว่าง root ยังรัน mainloop ยอมรับได้ (tkinter ส่งต่อให้ thread เจ้าของ ไม่ crash) — สิ่งที่ห้ามคือ tkapp ถูก dealloc นอก BridgeUI
3. **`after` (A3):** ทุก `after(...)` ของหน้าต่างเก็บ id ไว้ (poll_wifi, poll_board_status, poll_events, auto-start `after(150, …)`) และ `after_cancel` ใน cleanup — บังคับ · การเช็ก `winfo_exists()` ครอบ `tk.TclError` (ถือเป็น "ไม่มี")
4. **`show()` (A4):** `SettingsWindow.show()` และ `FlashWindow.show(port=None, firmware=None)` คืน `bool`: False เมื่อ `ui is None` หรือ `ui.call(...)` คืน False · True เมื่อส่งเข้าคิวได้ · `ui` กำหนดตอน `__init__` เท่านั้น · หน้าต่างพึ่ง `ui.call(fn)` อย่างเดียว (duck-typed — เทสต์ส่ง fake ที่รัน `fn(root)` ทันทีได้) · งานบน BridgeUI คือเมธอด `_open(root)` (Settings) และ `_open(root, port, firmware)` (Flash)
5. **`FlashWindow.closed` / `result` (A5):** `closed` สร้างแบบ **set** (ยังไม่เปิด) · `show()` บน thread ผู้เรียก: ถ้า `self._win is None` → `closed.clear()` ก่อน `ui.call` · `ui.call` คืน False → `closed.set()` แล้วคืน False · `_open` เปิดหน้าต่างใหม่ → `result = None` · `_open` เจอหน้าต่างเปิดอยู่ → แค่ยก (ไม่แตะ `result`/`closed`)
6. **Flash โหมด wifi (A7):** ห้าม `root.destroy()` ใน path นี้ · `messagebox.showinfo("Flash firmware", "USB only", parent=root)` บน BridgeUI แล้ว `closed.set()` · กันซ้ำด้วย flag `_dialog_open` (ตั้งก่อนแสดง ล้างหลังปิด) — `_open` ระหว่าง flag ตั้งอยู่ → ไม่ทำอะไร · `UiThread.stop` ขณะ modal เปิดอยู่: ยอมให้ `stop` หมดเวลา 2 s แล้วคืน (BridgeUI เป็น daemon; process จบโดย tkapp ไม่ถูก dealloc บน thread อื่น)
7. **Quit ระหว่าง flash (A8):** นอก scope — พฤติกรรมเดิม (worker เป็น daemon) คงไว้ ไม่เพิ่มการกันใน Phase 9
8. **`UiThread` lifecycle (A9):** `call` ไม่ block · ใช้ครั้งเดียว: `start()` ซ้ำขณะรัน = no-op · `start()` หลัง `stop()` = no-op (call คืน False) · `stop()` ก่อน `start()` = no-op · ครอบ `Exception` ทุกชนิดรอบ `tk.Tk()` และแจ้ง ready ใน `finally` · ถ้า 5 s ยังไม่ ready → ถือว่าล้ม (`call` คืน False ตลอด) · `report_callback_exception` ของ root = กลืนเงียบ (ไม่เขียนที่ใด)
9. **ตัวที่สองเปิดเร็วเกิน (A10):** `_signal_show_event()` ลอง `OpenEventW` ซ้ำทุก 50 ms รวม ≤ 1 s ก่อนยอมแพ้
10. **Win32 event (A11):** `CreateEventW` คืน falsy → ไม่ start SettingsSignal และไม่ `CloseHandle` · SettingsSignal: เช็ก stop ก่อนและหลัง wait · `WaitForSingleObject` คืน 0 (`WAIT_OBJECT_0`) และไม่ได้กำลังหยุด → `settings.show()` · 0x102 → วนต่อ · อื่น ๆ (รวม 0xFFFFFFFF) → จบ thread · ตอนหยุด: set stop → `SetEvent(event)` เพื่อปลุก → join ≤ 1 s → `CloseHandle(event)` เฉพาะเมื่อ thread จบแล้ว · ตัวที่สอง: คืน `0 if SetEvent(h) else 1` และ `CloseHandle(h)` เสมอ
11. **installer / เทสต์ autostart (A12):** postinstall "Open CenterMonitor Bridge" เปิด Settings ด้วย — ตั้งใจ (นับเป็นผู้ใช้เปิดเอง) · `test_autostart.py::test_enable_writes_quoted_exe` และ `::test_enable_twice_overwrites` ปรับเป็นค่าใหม่ `"<exe>" --autostart` (เพิ่มใน §8 ข้อ 8)
12. **สคริปต์ทำซ้ำ (A13):** ดู §9 ที่แก้แล้ว — ไม่อยู่ใน repo
13. **Regression subprocess (A14):** สคริปต์ลูกต้องนับว่าเปิด Toplevel จริง ≥ 5 ครั้ง (นับใน fn ที่ส่งผ่าน `ui.call` และ assert `call` คืน True) แล้วพิมพ์จำนวนออก stdout ให้เทสต์ตรวจ · ปิดหน้าต่างด้วย `ui.call(lambda root: [w.destroy() for w in root.winfo_children()])` (ผ่าน `<Destroy>` cleanup) · รอบสุดท้ายเปิดหน้าต่างค้างไว้แล้ว `ui.stop()` (ทดสอบ stop ขณะหน้าต่างเปิด) → `gc.collect()` บน main → exit ปกติ · เทสต์ผ่านเมื่อ exit 0, จำนวน ≥ 5, stderr ไม่มี `Tcl_AsyncDelete` · Tk เปิดไม่ได้ (`call` คืน False ตั้งแต่ต้น) → สคริปต์ exit 77 → เทสต์ skip (ไม่นับผ่าน)
14. **seam ของ `__main__` (A15):** helper ระดับ module: `_kernel32()` (คืน WinDLL หรือ None เมื่อไม่ใช่ nt) · `_create_show_event()` → handle|None · `_signal_show_event(timeout=1.0) -> bool` · `_start_show_watcher(handle, on_signal) -> (thread, stop_fn)` · `_acquire_mutex/_release_mutex/_tray_running` คงเดิม (เทสต์ monkeypatch ได้) · `SettingsWindow/FlashWindow/run_tray/UiThread` ยัง import ใน `main()` ได้ — เทสต์ patch ที่ module ต้นทาง
15. **harness เทสต์เดิม (A16):** `test_detect.py` fixture `flash_window`: ใช้ fake ui ที่ `call(fn)` รัน `fn(fake_root)` ทันที · `flash_ui.tk` fake มี `Toplevel=lambda parent: ui` · หลัง `show()` เทสต์ขับ timer/script ของ FakeUI เอง (แทน `mainloop`) · `test_flash_layout.py`: real `tk.Tk()` ที่ withdraw เป็น root, ใส่ scaling บน root, `-alpha 0` และ inspect บน Toplevel ที่สร้าง — สิ่งที่ assert คงเดิม
16. **กัน dialog wifi ซ้ำ (A2-1, ทับ §11.6 ส่วน flag):** `_dialog_open` ถูกตั้ง **ใน `show()` บน thread ผู้เรียก** (ภายใต้ lock ของ instance) ก่อน `ui.call` เมื่อ config ปัจจุบันเป็น `board_mode == "wifi"` · `show()` ขณะ `_dialog_open` เป็น True → คืน True ทันที ไม่ `closed.clear()` ไม่ `ui.call` · `_open` ล้าง flag หลัง messagebox ปิด (ใน `finally`) แล้ว `closed.set()` · ถ้า `ui.call` คืน False → ล้าง flag, `closed.set()`, คืน False
17. **`stop_fn` (A2-2):** `_start_show_watcher(handle, on_signal)` คืน `(thread, stop_fn)` · `stop_fn()` ทำครบลำดับ §11.10: set stop → `SetEvent(handle)` → `thread.join(1.0)` → `CloseHandle(handle)` เฉพาะเมื่อ `not thread.is_alive()` · เรียกซ้ำได้ (ครั้งที่สองไม่ทำอะไร) · `main()` เรียกแค่ `stop_fn()`
18. **คิวตอน stop (Test Author):** §3 ข้อ 3 หมายถึง fn ที่ค้างในคิวตอน `stop` ถูก **ทิ้งโดยไม่รัน** · `call` หลังขอ stop คืน False
19. **wifi `show()` ครั้งแรก (Test Author):** ครั้งแรก (`_dialog_open` ยังไม่ตั้ง) ทำตาม §11.5 — `closed.clear()` ก่อน `ui.call` แล้ว `closed.set()` หลัง messagebox ปิด · "ไม่ `closed.clear()`" ใน §11.16 ใช้กับ `show()` ซ้ำระหว่าง dialog เปิดอยู่เท่านั้น
20. **title (Test Author):** Toplevel ต้องตั้ง `title(...)` เดิม ("CenterMonitor bridge settings" / "Flash CenterMonitor firmware")

### รอบรีวิว (Reviewer1, Reviewer2, Inspector B)

21. **`closing` ของ Settings (R1-1, R2-1, IB-3):** worker WiFi ต้องเช็ก event ตัวเดียวกับที่ `_cleanup` set (`self._closing` ของหน้าต่างนั้น) — ห้ามมี `closing` ตัวที่สอง · ปิด Settings ระหว่าง action → worker จบภายใน ≤ 0.2 s, คืน `_action_lock` และคืน `bridge.on_cmd_reply` เดิม · เปิด Settings ใหม่ ปุ่ม WiFi ใช้ได้ตามสถานะ bridge ทันที
22. **`after` id (R1-2, R2-2):** แต่ละ poller (`poll_wifi`, `poll_board_status`, `poll_events`) เก็บ id ล่าสุดของตัวเองแค่ตัวเดียว (แทนที่ทุกครั้งที่ตั้งใหม่) · one-shot `after(150, …)` ลบ id ออกเมื่อทำงาน · จำนวน id ที่เก็บต่อหน้าต่าง ≤ จำนวน poller + 1 ตลอดเวลา · cleanup ยัง `after_cancel` ทุก id ที่เก็บ (§11.3)
23. **`_dialog_open` ค้าง (R1-3):** `_open` ล้าง `_dialog_open` ในทุกทาง (ทั้ง wifi และ usb) ก่อน return/raise
24. **ห้าม BridgeUI รอ lock ที่ thread อื่นถือ (R1-4):** โค้ดที่รันบน BridgeUI (`poll`, `_open`, `_cleanup`, callback ของหน้าต่าง) ห้าม acquire `UiThread._lock` หรือ `FlashWindow._lock` · อ่าน/เขียน flag บูลีนเดี่ยว (`_stopped`, `_dialog_open`) ทำได้โดยไม่ใช้ lock · `call()` ฝั่งผู้เรียกยังใช้ lock ได้
25. **`_open` ล้มก่อนสร้างหน้าต่าง (R1-5):** ถ้า `_open` raise ก่อนหรือระหว่างสร้าง Toplevel → ทำลายสิ่งที่สร้างไปแล้ว, `_win = None`, `_dialog_open = False`, `closed.set()` แล้วกลืน exception · `_flash_mode` รอด้วย `closed.wait(0.5)` วนตราบที่ `ui.thread` ยัง alive (thread ตาย → เลิกรอ คืน 1 ถ้า `result is not True`)
26. **เทสต์ที่ต้องเพิ่ม (IB-1..6):** (a) Flash: นับ pending `after` **ใน callback เดียวกับ** `win.destroy()` (ก่อนคืน event loop) → ไม่มี id ของหน้าต่างค้าง · (b) Flash `show(port="COM5")` แล้วปิดก่อน 150 ms → ไม่มี pending id และ `run_flash` ไม่ถูกเรียก · (c) Settings: fake bridge ที่ `send_cmd` สำเร็จแต่ไม่ตอบ → กด "Board status" → ปิด → worker คืน `_action_lock` ภายใน 0.5 s และ `on_cmd_reply` กลับเป็นค่าเดิม · (d) `UiThread` ready timeout: ทำให้ `tk.Tk` ค้าง + patch timeout ให้สั้น → `start()` คืน และ `call` คืน False · (e) `Variable` master เป็น Toplevel · messagebox ของ Flash อย่างน้อยหนึ่งตัว `parent` เป็น Toplevel · (f) wifi `showinfo` raise → `closed` set และ `show()` ถัดไปเข้าคิวได้ · (g) จำนวน `after` id ที่เก็บไม่โตตามเวลา (§11.22) · (h) `_open` ที่ `tk.Toplevel` raise → `closed` set (§11.25) · (i) `_dialog_open` ค้างตาม R1-3 ไม่เกิด (§11.23)
27. **`closing` ต่อหน้าต่าง (R1-N1, R2 รอบ 2):** `_open` สร้าง `threading.Event()` **ใหม่** ทุกครั้งที่สร้างหน้าต่างใหม่ (ห้าม `clear()` ตัวเดิม) · worker จับ event ของหน้าต่างที่สั่งมันไว้ตั้งแต่เริ่ม · `_cleanup` set event ของหน้าต่างนั้น · ปิดแล้ว `_open` ใหม่ใน callback เดียวกัน → worker เก่ายังจบภายใน ≤ 0.2 s · เทสต์: destroy + `_open` ใน `ui.call` เดียวกันระหว่าง "Board status" ค้าง → ภายใน 0.5 s `_action_lock` ว่าง และ `on_cmd_reply` คืนค่าเดิม
