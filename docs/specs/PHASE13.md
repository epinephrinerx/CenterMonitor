# Phase 13 — Quit ปิด Bridge ได้จริง · ตัวติดตั้งปิดตัวที่ค้างให้เอง

Requirement: R-CM-023 (`Requirements.md`) · ต่อจาก commit `cb4aaa9` (0.6.0)
บทบาท: Coding Owner เขียน spec · Writing Owner 3 แก้ production · Test Author แก้ `tools/bridge/tests/` · §11 มีผลเหนือข้อความด้านบนเมื่อขัดกัน

อาการที่ผู้ใช้เห็น (0.5.0): tray → Quit แล้ว **ไอคอนยังอยู่** (`tray.py` `quit_app` เรียก `icon.stop()` ใน `finally` หลัง `quit_callback()` = `bridge.stop` คืนค่า → แปลว่า `quit_callback` หรือสิ่งที่ก่อนหน้านั้นค้าง หรือ `quit_app` ไม่ได้ไปถึง)

## 1. ไฟล์ที่แตะ

| ไฟล์ | ทำอะไร |
|---|---|
| `tools/bridge/tray.py` | ลำดับการปิดใน `quit_app` (§3) |
| `tools/bridge/__main__.py` | ตัวจับเวลาปิดทั้งโปรแกรม (§3) |
| `tools/bridge/core.py` (หรือไฟล์ที่พบสาเหตุ) | แก้สาเหตุที่ค้าง (§2) |
| `installer/CenterMonitor.iss` | ปิด Bridge เองโดยไม่ถาม (§4) |
| `installer/VERSION`, `#define AppVersion` | 0.6.1 — **Coding Owner ทำตอนออก release** ไม่ใช่ Writing Owner |

ไม่แตะ firmware (`src/`, `lib/`)

## 2. หาสาเหตุ (Writing Owner)

- ไล่ทางของ Quit: เมนู pystray → `quit_app` → `bridge.stop()` → การปิด serial/TCP/thread ทั้งหมด → `icon.stop()` → `finally` ของ `main()` (`checker.stop()`, `ui.stop()`, `bridge.stop()`, `_release_mutex()`)
- หาจุดที่บล็อกได้นาน (join ไม่มี timeout, lock ที่ถืออยู่, read/write serial ที่ค้าง, รอ thread ของ Tk/pystray เอง, thread ที่ไม่ใช่ daemon) แล้วสร้างให้เกิดซ้ำในเทสต์ด้วยของปลอม (fake serial/socket ที่บล็อก) ถ้าทำได้
- รายงานสาเหตุพร้อม file:line และหลักฐาน · แก้ที่สาเหตุ ไม่ใช่แค่พึ่ง §3
- ถ้าหาสาเหตุเดียวไม่ได้ ให้รายงานจุดที่บล็อกได้ทั้งหมดและแก้ทุกจุด

## 3. ลำดับการปิดและตัวจับเวลา (กันค้างทุกกรณี)

- `quit_app`: ตั้ง `stopping` แล้ว **ซ่อนไอคอนและหยุด pystray ก่อน** (`icon.visible = False`; `icon.stop()`) จากนั้นจึงสั่ง `quit_callback()` — ผู้ใช้เห็นผลทันทีแม้การปิดภายในจะช้า · การเรียกซ้ำยังเป็น no-op เหมือนเดิม
- `main()`: เมื่อเริ่มปิด (Quit หรือ `quit_event`) เริ่มตัวจับเวลา `QUIT_DEADLINE_S = 4.0` บน thread daemon แยก · ครบเวลาแล้ว process ยังไม่จบ → `_release_mutex()` แล้ว `os._exit(0)` · ปิดทันเวลาตามปกติ → ไม่มีผล
- ทุก join/wait ในทางปิดต้องมี timeout ที่รวมกันไม่เกิน `QUIT_DEADLINE_S`
- ห้ามบังคับปิดขณะ flash: ถ้ามี flash ทำงานอยู่ (`CenterMonitorFlashMutex` / สถานะ flash ใน bridge) ให้พฤติกรรม Quit ระหว่าง flash คงเดิม — Writing Owner รายงานว่าปัจจุบันเป็นอย่างไร และอย่าให้ตัวจับเวลาตัด flash กลางคัน
- ค่าคงที่และตรรกะ "ควรบังคับปิดหรือยัง" แยกเป็นฟังก์ชันที่ทดสอบได้ (เช่น `tray.py` หรือโมดูลเล็กใหม่ `tools/bridge/shutdown.py`)

## 4. ตัวติดตั้ง

- ลบ `AppMutex=CenterMonitorBridgeMutex` และตั้ง `CloseApplications=no` — ไม่ให้ Inno ถามผู้ใช้ให้ปิดโปรแกรม
- `StopBridge` (ใช้ทั้งตอนติดตั้งและถอนการติดตั้ง):
  1. `CenterMonitorFlashMutex` มีอยู่ → คืน False (ข้อความเดิม) — ไม่ปิดขณะ flash
  2. สั่ง `taskkill /IM CenterMonitorBridge.exe /F /T` **เสมอ** (ไม่ขึ้นกับ mutex — ตัวที่ค้างครึ่งทางอาจปล่อย mutex แล้วแต่ process ยังอยู่)
  3. รอสูงสุด 10 วินาที (เช็กทุก 250 ms) จนไม่มี `CenterMonitorBridgeMutex` และไม่มี process ชื่อนั้น (ตรวจด้วย `tasklist /FI "IMAGENAME eq CenterMonitorBridge.exe" /NH` หรือ WMI)
  4. ยังเหลือ → คืน False · ข้อความใน `PrepareToInstall` เปลี่ยนเป็น: `"CenterMonitor Bridge could not be closed. Close it in Task Manager, then retry."` (ยกเว้นกรณี flash ใช้ข้อความเดิม)
- ไม่ปิดโปรแกรมอื่น

## 5. เทสต์ (Test Author)

- ทางปิดใน `tray.py`: `quit_app` ซ่อน/หยุดไอคอนก่อนเรียก `quit_callback` (ใช้ icon ปลอม) · เรียกซ้ำเป็น no-op · `quit_callback` ที่โยน exception ยังหยุดไอคอน
- ตัวจับเวลา: ฟังก์ชันตัดสินใจบังคับปิดตาม §3 (ไม่ต้อง `os._exit` จริง — ฉีด exit ปลอม) ครบเวลา → เรียก exit ครั้งเดียว · ปิดทันก่อน → ไม่เรียก · ระหว่าง flash → ไม่เรียก
- สาเหตุที่ Writing Owner พบใน §2: เทสต์ที่ทำให้เกิดซ้ำได้ (ถ้าทำได้) ต้องผ่านภายในเวลา
- ตัวติดตั้ง: ทดสอบอัตโนมัติไม่ได้ — ตรวจด้วย build + รีวิว + ลองบนเครื่อง
- คำสั่ง: `uv run --no-project --python 3.12 --with-requirements tools/bridge/requirements.txt --with pytest python -m pytest tools/bridge/tests -q -p no:cacheprovider`

## 6. ไม่รวม

ไม่แก้ 0.6.0 ที่ออกไปแล้ว · ไม่ปิดโปรแกรมอื่น · ไม่เปลี่ยนเมนู tray อื่น · ไม่แตะ firmware

## 11. คำตัดสิน

### รอบ Inspector ขั้น A (IA-1 ถึง IA-16)

1. **สาเหตุที่เป็นไปได้มากที่สุด (IA-1, IA-2):** `Bridge` เรียก `port.close()` ขณะถือ `self._lock` (`core.py` `_close_all`, `_run` finally, `_loop`, `_failed_board`) และ `Bridge.stop()` รอ lock แบบไม่จำกัด · แก้: ห้ามเรียก `port.close()` ขณะถือ `self._lock` (ถอด port ออกจากสถานะภายใต้ lock แล้วปิดนอก lock) · ใน `stop()` การปิด port ทำบน thread daemon และรอไม่เกิน 0.5 วินาที แล้วไปต่อ · `status()` ต้องไม่ถูกบล็อกโดยการปิด port · Writing Owner ยังต้องรายงานว่าพบหลักฐานจุดอื่นหรือไม่ (§2)
2. **งบเวลา `finally` (IA-3, IA-10):** คงลำดับเดิม `stop_watcher → checker.stop → ui.stop → bridge.stop → _release_mutex` · timeout: `stop_watcher` 0.5 s · `checker.stop` 0.8 s · `ui.stop` 1.0 s · `bridge.stop` รวม ≤ 1.0 s · `bridge.stop()` เรียกซ้ำได้ และครั้งที่สองคืนทันทีเมื่อหยุดแล้ว · `bridge.stop()` ปลอดภัยเมื่อเรียกพร้อมกันสองทาง (IA-6)
3. **วงอัปเดตของ tray (IA-4):** `setup` เลิกอัปเดต icon/title/menu เมื่อ `stopping` ถูกตั้ง · คำสั่ง `icon.visible = False` / `icon.stop()` อยู่ใน try/except (กลืน error)
4. **ตัวจับเวลา (IA-5, IA-15):** โมดูลใหม่ `tools/bridge/shutdown.py`:
   ```python
   QUIT_DEADLINE_S = 4.0
   def arm_quit_watchdog(on_timeout, deadline=QUIT_DEADLINE_S, timer_factory=threading.Timer):
       """เริ่มจับเวลาบน timer daemon คืนฟังก์ชัน cancel() · ครบเวลาเรียก on_timeout() ครั้งเดียว · cancel ก่อนครบ → ไม่เรียก · cancel ซ้ำได้"""
   ```
   `main()` ส่ง `quit_callback` เป็นตัวห่อที่ (ก) arm ตัวจับเวลาด้วย `on_timeout=_force_exit` (ข) เรียก `bridge.stop()` · `_force_exit()` ใน `__main__.py` = `_release_mutex()` แล้ว `os._exit(0)` · `finally` ของ `main()` เรียก `cancel()` หลังเก็บกวาดเสร็จ · ทาง `quit_event` (หลังอัปเดต) ผ่าน `quit_app` จึงได้ตัวห่อเดียวกัน
5. **Quit ระหว่าง flash (IA-7):** ไม่ปิด · `run_tray` รับพารามิเตอร์ใหม่แบบไม่บังคับ `can_quit=None` (callable คืน bool) · `quit_app` เรียก `can_quit()` ก่อนทำอะไร ถ้า False → ไม่ตั้ง `stopping`, ไม่หยุดไอคอน, เรียก `on_quit_refused()` (พารามิเตอร์ไม่บังคับอีกตัว) ซึ่ง `main()` ใช้แสดง warning ผ่าน `ui` ว่า `"Firmware flashing is in progress. Quit after it finishes."` · `main()` ส่ง `can_quit = lambda: not <flash ทำงานอยู่>` (ใช้ตัวตรวจ flash mutex/สถานะที่มีอยู่) · ทาง `quit_event` (อัปเดต) ก็ผ่านการตรวจนี้เหมือนกัน · Test Author ปรับ fake `run_tray` ในเทสต์เดิมให้รับพารามิเตอร์ใหม่
6. **ลำดับใน `quit_app` (IA-16):** `can_quit` → ตั้ง `stopping` → `icon.visible = False` → `icon.stop()` → `quit_callback()` · exception จาก `quit_callback` ยังส่งต่อเหมือนเดิม · การเรียกซ้ำเป็น no-op
7. **`.part` ของการอัปเดต (IA-8):** ยอมรับว่าการบังคับปิดอาจทิ้งไฟล์ `.part` ไว้ (ครั้งถัดไปเขียนทับ)
8. **mutex (IA-9):** `_acquire_mutex` / `_release_mutex` ใช้ `threading.Lock` · `_release_mutex` เรียกซ้ำ/พร้อมกันได้ ปิด handle ครั้งเดียว
9. **taskkill (IA-11):** ไม่ใช้ `/T` · `taskkill /IM CenterMonitorBridge.exe /F` · ไม่สนใจ exit code ใช้ผลการรอแทน
10. **`CloseApplications=no` (IA-12):** ยอมรับ: ไฟล์ใน `{app}` ที่โปรแกรมอื่นล็อกจะทำให้ติดตั้งล้มตามปกติของ Inno
11. **ตรวจ process (IA-13):** `Exec(cmd /C tasklist /FO CSV /NH /FI "IMAGENAME eq CenterMonitorBridge.exe" > {tmp}\\cmtasks.txt)` แล้วอ่านไฟล์ · พบ `CENTERMONITORBRIDGE.EXE` (ตัวพิมพ์ใหญ่) = ยังทำงาน · `Exec` ล้มหรืออ่านไฟล์ไม่ได้ = ถือว่ายังทำงาน · ตรวจก่อนแล้วจึง sleep 250 ms · รวมไม่เกิน 10 s (ทั้ง mutex และ process ต้องหาย)
12. **ข้อความ (IA-14):** `StopBridge: String` (`''` = สำเร็จ · ข้อความ flash เดิมเมื่อมี `CenterMonitorFlashMutex` · `'CenterMonitor Bridge could not be closed. Close it in Task Manager, then retry.'` เมื่อยังเหลือ) · `PrepareToInstall` คืนข้อความนั้น · `CurUninstallStepChanged` `RaiseException` ด้วยข้อความนั้น
13. **เทสต์ที่ต้องมีเพิ่ม (IA-16):** `Bridge.stop()` กับ port ปลอมที่ `close()` บล็อก 10 s คืนภายใน 1.2 s และ `status()` ระหว่างนั้นตอบภายใน 0.2 s · wiring ใน `main()`: Quit arm ตัวจับเวลา, ปิดทันเวลา → cancel และไม่เรียก `_force_exit`, ครบเวลา → `_release_mutex` ก่อน `os._exit` (monkeypatch) · `can_quit` False → ไม่หยุดไอคอนและเรียก `on_quit_refused` · `shutdown.arm_quit_watchdog` ด้วย timer ปลอม
14. **ตัวตรวจ flash (เสริมข้อ 5):** ใช้ `updater.flash_mutex_active()` ที่มีอยู่แล้ว

### รอบรีวิว (Reviewer2 R2-1/R2-2 · Inspector B M9/M11 · Reviewer1 ไม่มีข้อที่ต้องแก้)

15. **Quit ชนกับจังหวะเริ่ม flash (R2-1):** ใช้ธงร่วม `quitting` (threading.Event ระดับโปรเซส เช่นใน `shutdown.py`) แบบสองทาง · ทาง Quit: ตั้ง `quitting` **ก่อน** แล้วจึงตรวจ `flash_mutex_active()` ถ้าพบว่ากำลัง flash → ล้าง `quitting` และปฏิเสธตามข้อ 5 · ทาง flash: หลังได้ `CenterMonitorFlashMutex` แล้ว ตรวจ `quitting` ถ้าตั้งอยู่ → ปล่อย mutex ไม่เริ่ม esptool และแจ้งในหน้าต่าง Flash ว่า `"Bridge is quitting. Flash cancelled."` · ลำดับ "ตั้งก่อนแล้วตรวจอีกฝั่ง" ทั้งสองทางรับประกันว่าอย่างน้อยฝั่งหนึ่งเห็นอีกฝั่ง
16. **Stop ตัวเก่าปิดพอร์ตของ start ใหม่ (R2-2):** `stop()` ถอดพอร์ตของรอบที่หยุดออกจากสถานะภายใต้ lock **ก่อน** ส่งให้ thread ปิด · thread ปิดเฉพาะพอร์ตที่ถอดมาแล้ว ห้ามอ่านสถานะปัจจุบันของ Bridge · `_pause_changed.set()` จากรอบเก่าต้องไม่ไปมีผลกับรอบใหม่ (ผูกกับรอบที่หยุด หรือไม่ตั้งเมื่อมีรอบใหม่เริ่มแล้ว — ครอบ Low ข้อ 1 ของ Reviewer1)
17. **เทสต์เพิ่ม (M9, M11 และข้อ 15–16):** refused `quit_event` แล้ว thread `setup` ยังทำงานอยู่ ไม่เตือนซ้ำ และ Quit ครั้งถัดไปยังปิดได้ · `stop()` เมื่อ worker ตายแล้วแต่ยังมีพอร์ตที่ `close()` ค้าง คืนภายใน 0.8 s และ `status()` ไม่ถูกบล็อก · ข้อ 15 ทั้งสองลำดับ (Quit ก่อน flash → flash ถูกยกเลิก · flash ก่อน Quit → Quit ถูกปฏิเสธ) · ข้อ 16: stop → start → พอร์ตใหม่ไม่ถูกปิดโดย closer ของรอบเก่า
18. **R2-3 (Reviewer2 รอบตรวจซ้ำ, ยอมรับเป็นความเสี่ยง ไม่แก้ใน Phase นี้):** ถ้า `close()` ของบอร์ดค้างภายใน worker แล้วผู้ใช้กด tray **Stop** (ไม่ใช่ Quit) `stop()` จะคืนภายในเวลาแต่ไม่ปิดพอร์ตฝั่ง host เพราะ worker ยังมีชีวิต พอร์ตจึงค้างจนกว่าโปรเซสจะจบ · เหตุผลที่ยอมรับ: R-CM-023 ขอให้ Quit ปิดได้ และ Quit จบโปรเซสซึ่งปล่อยทุกพอร์ต (ตัวจับเวลา 4 s) · กรณีนี้ต้องให้ไดรเวอร์ค้างระดับ kernel ซึ่งรุ่นเดิมจะค้างทั้งโปรแกรม · การถอดพอร์ตออกจาก worker ที่ยังทำงานอยู่เพิ่มความเสี่ยงชนกันมากกว่าที่ได้ · ถ้าผู้ใช้เจอจริง เปิดเป็น requirement ใหม่
