# PHASE 3 — ตัวติดตั้ง Windows + Flash ROM (R-CM-004)

Spec นี้เป็นตัวชี้ขาดของเฟส 3 · อ้างอิง `Requirements.md` R-CM-004 · ต่อยอด bridge เฟส 2B (`docs/specs/PHASE2B.md`)

## 1. ขอบเขต

สคริปต์ build คำสั่งเดียว → `CenterMonitor-Setup-<version>.exe` ที่ติดตั้ง bridge (.exe ไม่ต้องมี Python), com0com สองคู่, autostart และ flash firmware ได้ทั้งตอนติดตั้งและจาก tray · ไม่เซ็นโค้ด ไม่ publish

## 2. ไฟล์

| ไฟล์ | งาน |
|---|---|
| `installer/VERSION` | เลขรุ่นบรรทัดเดียว เริ่ม `0.1.0` |
| `installer/build.ps1` | build ทั้งหมด (§3) — PowerShell 7, UTF-8 with BOM |
| `installer/CenterMonitor.iss` | สคริปต์ Inno Setup 6 (§5) |
| `installer/vendor/` | ไฟล์ com0com ที่ดาวน์โหลด (gitignore) |
| `dist/firmware/` | `bootloader.bin` `partitions.bin` `boot_app0.bin` `firmware.bin` `manifest.json` — สร้างโดย build.ps1 (gitignore) |
| `tools/bridge/flash.py` | ตรรกะ flash (§4.1) — ไม่ import tk/pystray |
| `tools/bridge/flash_ui.py` | หน้าต่าง Flash (§4.2) |
| `tools/bridge/autostart.py` | เปิด/ปิด autostart (§4.3) |
| `tools/bridge/core.py` · `tray.py` · `settings_ui.py` · `config.py` · `__main__.py` | เพิ่มตาม §4 เท่านั้น |
| `tools/bridge/requirements.txt` | เพิ่ม `esptool>=5,<6` และ `pyinstaller>=6` |
| `tools/bridge/tests/` (Test Author) | เทสต์ §4 |
| `README.md` | วิธี build และติดตั้ง |

## 3. `installer/build.ps1`

ลำดับ (หยุดทันทีเมื่อขั้นใดล้ม · ข้อความบอกขั้นที่ล้ม):

1. `pio run -e cyd2usb -j N` (N = 3/4 ของ logical processor ปัดลง อย่างน้อย 1)
2. คัดลอก `.pio/build/cyd2usb/{bootloader,partitions,firmware}.bin` และ `boot_app0.bin` จาก framework (`~/.platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin`) ลง `dist/firmware/` · เขียน `manifest.json`:
   `{"version":"<VERSION>","chip":"esp32","flash_mode":"dio","flash_freq":"40m","flash_size":"4MB","parts":[{"offset":"0x1000","file":"bootloader.bin","sha256":"…"},{"offset":"0x8000",…partitions},{"offset":"0xe000",…boot_app0},{"offset":"0x10000",…firmware}]}`
3. PyInstaller **onedir** `--windowed --name CenterMonitorBridge --icon <ico>` จาก `tools/bridge/__main__.py` · รวม `dist/firmware/` ไว้ใต้ `firmware/` ของโปรแกรม
4. ดาวน์โหลด com0com signed (`com0com-3.0.0.0-i386-and-x64-signed.zip` จาก SourceForge) ลง `installer/vendor/` ถ้ายังไม่มี · ตรวจ SHA256 กับค่าที่ฝังในสคริปต์ (ไม่ตรง → หยุด) · แตกไฟล์
5. `ISCC.exe` (หาใน `Program Files (x86)\Inno Setup 6` และ `Program Files\Inno Setup 6`) → `installer/Output/CenterMonitor-Setup-<VERSION>.exe`

## 4. Bridge

### 4.1 `flash.py`

- `load_manifest(dir) -> dict`: อ่าน `manifest.json` ตรวจทุกไฟล์มีอยู่และ SHA256 ตรง · offset ต้องเป็น 0x1000/0x8000/0xe000/0x10000 เท่านั้น (ห้ามแตะ NVS 0x9000–0xDFFF) · ผิด → `FlashError` พร้อมเหตุผล
- `esptool_args(manifest, dir, port, baud=460800) -> list[str]`: `["--chip","esp32","--port",port,"--baud",str(baud),"--before","default-reset","--after","hard-reset","write-flash","--flash-mode",…,"--flash-freq",…,"--flash-size",…, offset, path, …]` เรียงตาม offset · **ไม่มี** `erase-flash` และ `--erase-all`
- ไฟล์ .bin เดี่ยวที่ผู้ใช้เลือก → เขียนที่ 0x10000 อย่างเดียว (app)
- `run_flash(args, on_line) -> bool`: เรียก `esptool.main(args)` ใน thread เดียวกัน ส่งทุกบรรทัด output ให้ `on_line` · จับ exception ทุกชนิดคืน False · พอร์ตไม่ว่าง (`could not open port`/`PermissionError`/`Access is denied`) → บรรทัดสุดท้าย `Port <p> is busy — close other programs using it` · ห้ามค้าง: ถ้าเกิน 120 วินาทีถือว่าล้ม
- โปรแกรมรันด้วย `--flash --port COMx [--firmware DIR|FILE]` → เปิดหน้าต่าง §4.2 ที่เริ่ม flash ทันที exit code 0 สำเร็จ, 1 ล้ม (ใช้จากตัวติดตั้ง) · ไม่เริ่ม bridge ในโหมดนี้

### 4.2 `flash_ui.py` และเมนู tray

- tray เพิ่ม `Flash firmware…` เหนือ `Settings…` → หน้าต่าง: เลือกพอร์ต (ค่าเริ่ม = board ใน config), ไฟล์ (ค่าเริ่ม = `firmware/` ที่แนบ หรือ Browse .bin), ปุ่ม Flash, ช่องข้อความ log, ผล ✓/✗ · คำเตือน "Close SystemMonitor/AIMonitor serial apps using the board port" ก่อนเริ่ม
- ระหว่าง flash: `Bridge.pause_board()` ปิดพอร์ตบอร์ดและไม่เปิดใหม่จนกว่า `resume_board()` (ฝั่ง host ทำงานต่อ บรรทัดที่เข้าระหว่างนั้นทิ้งและนับ `board_dropped`) · เสร็จ (สำเร็จหรือล้ม) → `resume_board()` เสมอ · พอร์ตที่ flash ไม่ใช่ board ของ bridge → ไม่ pause
- tk ทำงานใน thread ของหน้าต่างเอง เหมือน Settings (ไม่มี tk call ข้าม thread)

### 4.3 `autostart.py` และ config

- `set_enabled(bool, exe_path)` / `is_enabled()` ใช้ `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` ค่า `CenterMonitorBridge` = `"<exe_path>"` · รับ `winreg` แบบ inject ได้ (เทสต์) · ทำงานเฉพาะเมื่อรันเป็น .exe (frozen) — รันจาก Python ไม่แตะ registry
- Settings: checkbox `Start with Windows` ผูกกับ `config.autostart` · Save → `set_enabled`
- `config.load`: ไม่มีไฟล์ของผู้ใช้ → อ่านค่าเริ่มจาก `%ProgramData%\CenterMonitor\defaults.json` (ที่ตัวติดตั้งเขียน) ถ้ามี แล้วจึงใช้ค่าเริ่มในโค้ด

## 5. `CenterMonitor.iss`

- ติดตั้งลง `{autopf}\CenterMonitor` (admin) · Start menu: `CenterMonitor Bridge`, `Flash firmware`, `Uninstall` · `CloseApplications=yes` และปิด `CenterMonitorBridge.exe` ก่อนติดตั้งทับ/ถอน
- **com0com:** ติดตั้งไดรเวอร์จาก vendor ด้วย `setupc.exe` (silent) สร้าง 2 คู่ `COM20↔COM21`, `COM22↔COM23` · ถ้ามีคู่ com0com ชื่อเหล่านี้อยู่แล้วไม่สร้างซ้ำ · ถ้าเลขใดถูกพอร์ตอื่นใช้ เลื่อนทั้งคู่ไปเลขว่างถัดไป · บันทึกคู่ที่ตัวติดตั้งสร้างใน `{app}\com0com_pairs.txt` · เขียน `%ProgramData%\CenterMonitor\defaults.json` = `{"board":<เลือก>,"sys":"COM21","ai":"COM23","autostart":<checkbox>}` (เลขตามจริง)
- **Tasks:** `Start with Windows` (ติ๊กไว้) → เขียน Run key ของผู้ใช้ที่ติดตั้ง (HKCU ของ original user ผ่าน `runasoriginaluser`) · `Flash firmware to the board now` (ไม่ติ๊ก)
- **หน้า wizard เลือกพอร์ตบอร์ด:** combobox รายการพอร์ตจาก `HKLM\HARDWARE\DEVICEMAP\SERIALCOMM` ยกเว้นพอร์ต com0com · ใช้ทั้งเป็น board ใน defaults และเป็นพอร์ตที่ flash
- flash ติ๊ก → รัน `CenterMonitorBridge.exe --flash --port <p>` รอจนจบ · exit ≠ 0 → MsgBox บอกว่า flash ล้มและให้ลองจากเมนู tray (การติดตั้งยังสำเร็จ)
- หน้าสุดท้าย: บอกพอร์ตที่ต้องตั้งใน SystemMonitor (`COM20`) และ AIMonitor (`COM22`) ตามเลขจริง · ตัวเลือกเปิด bridge
- **ถอนการติดตั้ง:** ปิด bridge · ลบ Run key · `setupc remove` เฉพาะคู่ใน `com0com_pairs.txt` · ลบไฟล์โปรแกรมและ `%ProgramData%\CenterMonitor` · ไม่ลบ `%APPDATA%\CenterMonitor` ของผู้ใช้ · ไม่ถอนไดรเวอร์ com0com ถ้ามีคู่อื่นเหลือ

## 6. ทดสอบ

- เทสต์ pytest (ไม่ต้องใช้บอร์ด/registry จริง): `load_manifest` (ไฟล์หาย, hash ผิด, offset ต้องห้าม), `esptool_args` (ลำดับ, ไม่มี erase, ไฟล์เดี่ยว → 0x10000), `run_flash` ด้วย fake esptool (สำเร็จ, exception, port busy, timeout), `pause_board`/`resume_board` ด้วย fake ports เดิม, `autostart` ด้วย fake winreg, `config.load` fallback defaults.json
- build.ps1 รันจริงบนเครื่องนี้ได้ (Coding Owner รัน) · การติดตั้งจริง com0com/registry/flash ผ่านตัวติดตั้ง = ผู้ใช้ตรวจรับ (ติดตั้งไดรเวอร์ต้องได้รับอนุญาต)

## 11. คำตัดสิน Coding Owner

หลัง Inspector ขั้น A (14 ข้อ) — รับทางแก้ที่ Inspector เสนอทุกข้อ ยกเว้นที่ระบุต่าง · ข้อในส่วนนี้ชนะ §1–§6

1. esptool รันใน **process ลูก**: `CenterMonitorBridge.exe --esptool-worker <args…>` (ตอนรันจาก Python: `sys.executable -m esptool <args…>`) ด้วย `CREATE_NO_WINDOW` · อ่าน stdout+stderr รวมกัน แยกบรรทัดด้วย ``/`
` · เกิน 120 s → `kill()` ล้ม · `run_flash(args, on_line, runner=None, timeout=120)` รับ runner แบบ inject ได้สำหรับเทสต์ · พอร์ตสำหรับข้อความ busy อ่านจากค่าหลัง `--port` ใน args · process หลักไม่เรียก `esptool.main` เอง
2. com0com: `ArchitecturesInstallIn64BitMode=x64compatible` · รัน NSIS ของ zip ตามสถาปัตยกรรมแบบ `/S` ปิดการสร้างคู่ `CNCA0↔CNCB0` และ shortcut ของ com0com · ล้มเหลว (เช่น HVCI/Secure Boot) → แจ้งชัด ติดตั้งส่วนอื่นต่อ และหน้าสุดท้ายบอกว่าต้องติดตั้ง com0com เอง · หา `setupc.exe` จากโฟลเดอร์ติดตั้งของ com0com (บันทึก path ไว้ใน `{app}\com0com_path.txt`)
3. Autostart และการเปิด bridge จากตัวติดตั้ง: `[Run]` เรียก `CenterMonitorBridge.exe --set-autostart on|off` ด้วย `runasoriginaluser` (ไม่ใช้ `[Registry]` HKCU) · ปุ่มเปิด bridge หน้าสุดท้าย `runasoriginaluser nowait postinstall skipifsilent` · ถอน: ลบ Run key ของผู้ใช้ปัจจุบัน และไล่ `HKU\<SID>\…\Run` ที่โหลดอยู่ ลบค่า `CenterMonitorBridge`
4. PyInstaller: entry shim `installer/bridge_entry.py` · `--collect-data esptool` · `--hidden-import pystray._win32` · `--contents-directory .` เพื่อให้ `firmware/` อยู่ข้าง exe · icon = `assets/centermonitor.ico` สร้างจาก icon ของ SystemMonitor+AIMonitor ไม่ได้ → ใช้ `assets/sysmonitor.ico` ชั่วคราว (ผู้ใช้เปลี่ยนได้ภายหลัง)
5. `load_manifest` ตรวจช่วง `[offset, offset+size)`: bootloader ≤ 0x7000 ไบต์, partitions ≤ 0x1000, boot_app0 ≤ 0x2000, firmware > 0 และ ≤ 0x140000 · ห้ามทับกันและห้ามแตะ 0x9000–0xDFFF · ไฟล์ .bin เดี่ยวใช้เกณฑ์ firmware
6. ระหว่าง pause บรรทัด host→board ที่ทิ้งนับใน `sys.dropped`/`ai.dropped` (ตาม PHASE2B §4) ไม่ใช่ `board_dropped` · `pause_board()` คืนเมื่อพอร์ตปิดจริงแล้ว (หรือ timeout 3 s → `RuntimeError`) · เทียบชื่อพอร์ตไม่สนตัวพิมพ์ · bridge หยุดอยู่ → pause/resume ไม่ทำอะไร
7. `config.load(path=None, defaults_path=None)`: fallback ไป defaults.json เฉพาะเมื่อ `path is None` (ใช้ `%ProgramData%`) หรือส่ง `defaults_path` มา · defaults.json เสีย/ไม่มี → ค่าในโค้ด
8. `--flash` ไม่มี `--port` = โหมดโต้ตอบ ไม่เริ่มเอง · `--flash --port` เริ่มเอง แล้วหน้าต่างค้างจนกด Close จึงคืน exit code · ไม่มี shortcut `Flash firmware` ใน Start menu (ใช้เมนู tray) · ถ้า bridge อื่นกำลังรันอยู่ (mutex ข้อ 10 มีอยู่) หน้าต่าง flash แสดงคำเตือนให้ใช้เมนู tray หรือปิด bridge ก่อน
9. `com0com_pairs.txt` บรรทัดละ `<index> <COMa> <COMb>` · เช็กพอร์ตใช้งานทั้งจาก `setupc list` และ `SERIALCOMM` · ชนแล้วเลื่อนแต่ละคู่อิสระไปคู่ว่างถัดไป (COM24↔COM25, …) · ถอนตรวจกับ `setupc list` ว่า index ยังเป็นชื่อเดิมก่อน `setupc remove <index>`
10. tray mode สร้าง mutex `CenterMonitorBridgeMutex` · `.iss` ตั้ง `AppMutex` และใน `PrepareToInstall`/`InitializeUninstall` สั่ง `taskkill /IM CenterMonitorBridge.exe /F`
11. หน้าเลือกพอร์ต: กรองค่าที่ชื่อมี `com0com` · combobox แก้เองได้ ค่าเริ่มพอร์ตแรกที่ไม่ใช่ com0com หรือ `COM5` · ติ๊ก flash แล้วพอร์ตว่าง → ไปต่อไม่ได้ · แสดงคำเตือนให้ปิดโปรแกรมอื่นที่ใช้พอร์ต
12. หน้าต่าง Flash: เปิดได้หน้าต่างเดียว · รายการ `COMx — description` + ปุ่ม Refresh · ระหว่าง flash ปิดปุ่มและถามยืนยันก่อนปิดหน้าต่าง · `resume_board()` ใน `finally`
13. ตอน frozen checkbox อ่านจาก `autostart.is_enabled()` แล้ว sync `config.autostart` ตอน Save · ตัวติดตั้งที่ไม่ติ๊ก autostart เรียก `--set-autostart off`
14. build.ps1: `$env:PLATFORMIO_CORE_DIR` หรือ `$HOME\.platformio` · ตรวจ pio/python/pyinstaller/ISCC ก่อนเริ่ม · ตรวจ SHA256 ของ zip ทุกครั้ง (ทั้งดาวน์โหลดใหม่และที่ cache)
15. ชื่อ API (ยืนยันตามที่ Test Author ใช้):
    - `flash.FlashError`, `load_manifest(path)` รับโฟลเดอร์ (มี manifest.json) หรือไฟล์ `.bin` เดี่ยว (คืน manifest ส่วนเดียวที่ `"0x10000"`) · manifest เป็น dict `{"version","chip","flash_mode","flash_freq","flash_size","parts":[{"offset":"0x1000","file","sha256"}…]}` offset เป็นสตริงฐาน 16 · `esptool_args(manifest, dir, port, baud=460800)`
    - runner ของ `run_flash`: `runner(args)` คืนวัตถุแบบ Popen (`stdout` แบบไบต์, `poll()`, `wait(timeout)`, `kill()`, `returncode`) · args ที่ส่งให้ runner อาจมีคำสั่ง interpreter นำหน้า แต่ต้องลงท้ายด้วย esptool args · timeout ใช้ `kill()`
    - `Bridge.pause_board(port=None)` — ระบุพอร์ตแล้วไม่ตรงกับ board (ไม่สนตัวพิมพ์) → ไม่ pause · `resume_board()` · ระหว่าง pause `status()["board_connected"]` เป็น False และ `running` ยัง True
    - `autostart.set_enabled(enabled, exe_path, winreg=None)` · `is_enabled(winreg=None)` · ตรวจ frozen จาก `sys.frozen` · ไม่ frozen → `is_enabled()` คืน False และไม่แตะ registry
    - `config.load(path=None, defaults_path=None)` · `%ProgramData%` อ่านจาก env `ProgramData`/`PROGRAMDATA` · defaults.json ที่มีไม่ครบเติมคีย์ที่ขาดจากค่าในโค้ด
16. (หลัง Inspector ขั้น B) `load_manifest`: `file` ต้องเป็นชื่อไฟล์เปล่าใน dir เดียวกัน (ไม่มี `/`, `\`, `..`, ไม่ใช่ absolute) · `parts` ว่าง → `FlashError` · `chip` ต้องเป็น `esp32` · ไฟล์เดี่ยวต้องลงท้าย `.bin`
17. (หลังรีวิวโค้ด) esptool แจ้ง `FileNotFoundError` → บรรทัดสุดท้าย `Port <p> not found — check the cable` (ไม่ใช่ busy) · offset ต้องตรง `^0[xX][0-9a-fA-F]+$` และส่งให้ esptool เป็น `hex(int(offset,16))` · สถานะ pause ของบอร์ดคงอยู่ข้าม stop/start/reconfigure ล้างได้เฉพาะ `resume_board()` · ถอนการติดตั้ง: ถ้าตัวติดตั้งนี้เป็นผู้ติดตั้ง com0com และไม่มีคู่เหลือ → ถอน com0com แบบเงียบด้วย · `ArchitecturesAllowed=x64compatible` (ไม่รองรับ x86/ARM64)
18. `pause_board()` timeout 3 s → ยกเลิกสถานะ pause เอง (เหมือนเรียก `resume_board()`) ก่อน raise `RuntimeError` — bridge ไม่ค้างในสถานะ pause
