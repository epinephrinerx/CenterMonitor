# PHASE 6 — Bridge หาพอร์ตบอร์ดเอง (R-CM-007)

Spec นี้เป็นตัวชี้ขาดของเฟส 6 · อ้างอิง `Requirements.md` R-CM-007 · ต่อยอด PHASE2B (bridge), PHASE3 (installer/flash), PHASE5 (host TCP) — ส่วนที่ไม่กล่าวถึงคงตามเดิม · ไม่แก้ firmware

## 1. ไฟล์

| ไฟล์ | งาน |
|---|---|
| `tools/bridge/detect.py` (ใหม่) | ลำดับพอร์ตและการ probe (§3) |
| `tools/bridge/config.py` | ค่า `board = "auto"` (§2) |
| `tools/bridge/core.py` | ใช้ตัวหาพอร์ตเมื่อ board เป็น auto, สถานะ (§4) |
| `tools/bridge/tray.py` | แสดงพอร์ตที่เจอ (§5) |
| `tools/bridge/settings_ui.py` | ตัวเลือก Auto + พอร์ตที่เจอ (§5) |
| `tools/bridge/flash_ui.py` · `tools/bridge/__main__.py` | Flash และ CLI (§6) |
| `installer/CenterMonitor.iss` | หน้าเลือกพอร์ตมี Auto เป็นค่าเริ่ม (§7) · `installer/VERSION` ไม่เปลี่ยนในเฟสนี้ (Integrator ตั้งตอนออกรุ่น) |
| `README.md` | อธิบาย Auto |
| `tools/bridge/tests/test_detect.py` (ใหม่, Test Author) + ปรับเทสต์เดิมที่อ้างค่าเริ่ม `COM5` | §2–§6 |

## 2. Config

- `board` รับ `"auto"` · เปรียบเทียบแบบไม่สนตัวพิมพ์ (`"Auto"`, `"AUTO"` → เก็บเป็น `"auto"` ทั้งใน `load()` และ `save()`)
- `DEFAULTS["board"]` = `"auto"` (ใช้เมื่อไม่มีทั้ง `bridge.json` และ `defaults.json`)
- ไฟล์ config ที่มี `board` เป็นชื่อ COM อยู่แล้ว → ใช้ค่านั้นต่อ ไม่แปลงเป็น auto
- ค่า `board` ที่เป็นสตริงว่างหรือมีแต่ช่องว่าง → `"auto"`
- "board เป็น auto" ในทุกหัวข้อต่อไปนี้ = `board_mode == "usb"` และ `board == "auto"` · โหมด `wifi` ไม่ใช้ตัวหาพอร์ต

## 3. การหาพอร์ต (`detect.py`)

### 3.1 รายชื่อพอร์ตที่จะลอง

จาก `serial.tools.list_ports.comports()`:

1. **ตัดออก:** พอร์ตที่ `vid is None` (ไม่ใช่ USB เช่น Bluetooth, COM1 บนเมนบอร์ด — เปิดพอร์ต Bluetooth อาจค้างหลายวินาที) · พอร์ตที่ `description` หรือ `hwid` มีคำว่า `com0com` (ไม่สนตัวพิมพ์) · พอร์ตที่ตรงกับ `sys`/`ai` ของ config เมื่อ `host_mode == "serial"`
2. **เรียงลำดับ:** (ก) พอร์ตที่เจอบอร์ดครั้งล่าสุดในโปรเซสนี้ (ถ้ายังอยู่ในรายการ) → (ข) `vid` 0x1A86 (CH340) หรือ 0x10C4 (CP210x) → (ค) USB อื่น · ภายในกลุ่มเรียงตามเลข COM จากน้อยไปมาก (`COM3` < `COM10`)

### 3.2 การ probe หนึ่งพอร์ต

- เปิดด้วย `port_factory` เดียวกับ core: 115200, `dtr=False`, `rts=False` ตั้งก่อน `open()` (บอร์ดไม่รีเซ็ต), `timeout` อ่าน ≤ 0.05 s, `write_timeout` 0.5 s
- เปิดไม่ได้ (ไม่ว่าง, access denied, หายไป) → ข้ามไปพอร์ตถัดไป ไม่นับเป็น error ของ bridge
- ทิ้งข้อมูลที่ค้างใน input buffer (`reset_input_buffer()`) แล้วเขียน `b"ping\n"`
- อ่านเป็นบรรทัดจนครบ **PROBE_TIMEOUT = 1.0 s** นับจากเขียนเสร็จ · บรรทัดที่หลังตัด `\r`/ช่องว่างหัวท้ายแล้ว **เท่ากับ** `pong aimonitor-cyd 1` → เจอบอร์ด · บรรทัดอื่น (เช่น `hello …`, JSON diag) ไม่นับและไม่ทำให้ล้ม · บรรทัดยาวเกิน 4096 ไบต์ทิ้ง
- เจอ → **ไม่ปิดพอร์ต** ส่ง handle ที่เปิดอยู่ให้ core ใช้ต่อ (กันโปรแกรมอื่นแย่งระหว่างปิด-เปิดใหม่) · ไม่เจอ / exception ระหว่างอ่านเขียน → ปิดพอร์ตนั้นก่อนไปพอร์ตถัดไป
- รอบหนึ่ง (scan) ลองทุกพอร์ตตามลำดับ หยุดทันทีที่เจอ · ไม่ probe สองพอร์ตพร้อมกัน

### 3.3 จังหวะการหา

- scan ทำใน **thread แยก** (ชื่อ `BoardDetect`) — loop ของ bridge ห้ามรอ scan · ระหว่าง scan ฝั่ง sys/ai ยังรับส่งตามปกติ (บรรทัดถึงบอร์ดนับ `board_dropped` ตามกติกาเดิมเมื่อบอร์ดยังไม่พร้อม)
- มี scan ได้ทีละหนึ่ง thread ต่อ `Bridge`
- เริ่ม scan เมื่อ board เป็น auto, ยังไม่มีบอร์ด, ไม่ได้ pause และไม่มี scan กำลังทำ โดยเงื่อนไขใดเงื่อนไขหนึ่ง:
  1. ครั้งแรกหลัง `start()` หรือ `reconfigure()` หรือ `resume_board()`
  2. บอร์ดที่ต่ออยู่หลุด (ทาง `_failed_board`)
  3. ชุดชื่อพอร์ต USB ที่ผ่าน §3.1 ข้อ 1 เปลี่ยนจากรอบก่อน (enumerate ทุก **2 s** — การ enumerate ไม่เปิดพอร์ต) · พอร์ตที่เพิ่งปรากฏถูกลองอีกครั้งหลัง **3 s** ถ้ารอบแรกไม่ตอบ (บอร์ดที่เพิ่งได้ไฟอาจยังบูตไม่เสร็จ)
  4. ผ่านไป **RESCAN_INTERVAL = 30 s** นับจาก scan ก่อนที่ไม่เจอ
- `stop()`, `reconfigure()`, `pause_board()` ระหว่าง scan → scan หยุดก่อน probe พอร์ตถัดไป และปิด handle ที่เปิดค้างอยู่ · ผลของ scan ที่จบหลังเหตุการณ์เหล่านี้ถูกทิ้ง (ปิด handle ไม่ส่งให้ core)

## 4. Core

- board เป็น auto: core ไม่เรียก `_make_port("auto")` · ใช้ handle จาก scan แทน · หลังได้ handle ตั้ง `timeout`/`write_timeout` เป็นค่าของบอร์ดตามเดิม (`READ_TIMEOUT`, `BOARD_WRITE_TIMEOUT`)
- board เป็นชื่อ COM: ทำงานเหมือนเดิมทุกประการ (ไม่ enumerate ไม่ probe)
- `status()` เพิ่มคีย์:
  - `board_auto`: bool
  - `board_port`: ชื่อ COM ที่ใช้อยู่จริง (auto: พอร์ตที่เจอ · fixed: ค่าใน config · wifi: `None`) · auto ที่ยังไม่เจอ → `None`
  - `board_search`: `"searching"` (scan กำลังทำ) | `"not_found"` (scan ล่าสุดไม่เจอ ยังไม่มีบอร์ด) | `None` (ต่ออยู่ หรือไม่ใช่ auto)
- auto ที่ยังไม่เจอ: `board_connected = False`, `board_error = "board not found"` เมื่อ `board_search == "not_found"` · สีของ tray ตาม `overall_color` เดิม (บอร์ดไม่ต่อ = แดง)
- บอร์ด auto หลุด → `board_port` เป็น `None` จนเจอใหม่ · พอร์ตที่เคยเจออยู่ลำดับแรกของ scan ถัดไป (§3.1 ก)
- `pause_board(port)`: เมื่อ board เป็น auto เทียบ `port` กับ `board_port` ปัจจุบัน (ไม่สนตัวพิมพ์) · ไม่ตรง → `False` เหมือนเดิม · ระหว่าง pause ไม่ scan
- `send_cmd` ไม่เปลี่ยน (ใช้บอร์ดที่ต่ออยู่)

## 5. Tray และ Settings

- tray (บรรทัด Board ในเมนูและ tooltip) เมื่อ auto:
  - ต่ออยู่: `Board: Auto → COM7 ok`
  - กำลังหา: `Board: Auto (searching…)`
  - ไม่เจอ: `Board: Auto — not found`
  - fixed / wifi แสดงตามเดิม
- Settings ช่อง Board: รายการแรกคือ `Auto (detect)` ตามด้วยพอร์ตแบบเดิม (`COM5 — description`) · เลือก `Auto (detect)` → บันทึก `board = "auto"` · ค่าเริ่มของช่อง = ค่าใน config (`auto` แสดงเป็น `Auto (detect)`)
- ใต้ช่อง Board มีป้ายสถานะ อัปเดตทุก 1 s ขณะหน้าต่างเปิด: `Detected: COM7` · `Searching…` · `Not found` · ซ่อน/ว่างเมื่อ board ไม่ใช่ auto
- กฎ "พอร์ตห้ามซ้ำ" (โหมด host serial): `auto` ไม่นับเป็นชื่อพอร์ต จึงไม่ชนกับ sys/ai
- ส่วน WiFi "Send to board" ทำงานได้เมื่อบอร์ด auto ต่ออยู่ (เงื่อนไขเดิม: usb + board_connected)

## 6. Flash และ CLI

- `--board auto` ตั้ง board เป็น auto สำหรับรอบนั้น (ไม่บันทึก) · `_validate` ไม่ถือ `auto` เป็นพอร์ตซ้ำ
- หน้าต่าง Flash จาก tray เมื่อ board เป็น auto: ช่องพอร์ตค่าเริ่ม = `board_port` ถ้าเจอแล้ว · ยังไม่เจอ → ช่องว่าง และข้อความผล `Board not detected — choose a port` · เลือกพอร์ตที่ตรงกับ `board_port` → pause/resume bridge ตามกติกาเดิม (§4)
- `--flash --port auto` (ใช้โดยตัวติดตั้ง) และ `--flash` แบบ standalone ที่ไม่มี `--port` ขณะ config เป็น auto: เปิดหน้าต่าง Flash แล้ว scan หนึ่งรอบด้วยตัวหาพอร์ตเดียวกัน (ในเบื้องหลัง ไม่ค้างหน้าต่าง) โดยปิด handle ที่เจอทันที (esptool เปิดพอร์ตเอง) · เจอ → ใส่พอร์ตในช่องแล้วเริ่ม flash อัตโนมัติตามพฤติกรรมเดิมของ `--flash --port` · ไม่เจอ → ไม่เริ่ม แสดง `Board not detected — choose a port` ให้ผู้ใช้เลือกเองและกด Flash · log บรรทัด `Detected board on COM7`
- หมายเหตุ: บอร์ดที่ไม่มี firmware CenterMonitor (ตอบ ping ไม่ได้) หาเองไม่เจอ ต้องเลือกพอร์ตเอง

## 7. ตัวติดตั้ง

- หน้า "Board serial port": รายการแรก `Auto (detect)` เป็นค่าที่เลือกไว้ ตามด้วย COM จาก registry แบบเดิม · ข้อความอธิบายเพิ่ม `Auto finds the CenterMonitor board by itself.`
- `NextButtonClick` ยอมรับ `Auto (detect)` (ไม่สนตัวพิมพ์) หรือ COM ที่ถูกต้อง · ช่องว่าง → ถือเป็น Auto
- `defaults.json`: `"board":"auto"` เมื่อเลือก Auto · COM เมื่อเลือก COM
- task flash: Auto → `--flash --port auto` (§6)
- หน้าสุดท้าย: `Board: Auto` หรือ `Board: COM7`
- อัปเกรด: `defaults.json` ถูกเขียนใหม่ตามหน้าที่เลือก แต่ `%APPDATA%\CenterMonitor\bridge.json` ของผู้ใช้ไม่ถูกแตะ (ค่าเดิมชนะตาม §2)

## 8. Definition of Done

- pytest ทั้งชุดผ่าน รวม `test_detect.py` ด้วย `port_factory` และ `comports` จำลอง (ไม่ใช้พอร์ตจริง ไม่ใช้เวลาจริงเกินจำเป็น — timeout/interval ฉีดค่าได้ผ่านพารามิเตอร์)
- ครอบคลุมอย่างน้อย: เลือกพอร์ตที่ตอบ pong จากหลายพอร์ต และปิดพอร์ตอื่น · พอร์ตไม่ว่างถูกข้าม · ไม่มีใครตอบ → `not_found` แล้ว rescan · ลำดับ §3.1 · พอร์ต non-USB / com0com ไม่ถูกเปิด · บรรทัดอื่นก่อน pong ไม่ทำให้พลาด · ไม่ตอบใน timeout → ไม่เจอ · loop ไม่ถูกบล็อกระหว่าง scan (ฝั่ง TCP ยังส่งต่อ) · หลุดแล้วเจอใหม่ที่พอร์ตอื่น · stop/reconfigure ระหว่าง scan ไม่ทิ้ง handle ค้าง · config `auto` load/save/ตัวพิมพ์ · fixed port ไม่ enumerate · `pause_board` กับ auto · CLI `--board auto`
- build ตัวติดตั้งผ่าน (`installer/build.ps1`)
- ผู้ใช้ตรวจเกณฑ์บนเครื่องจริงตาม R-CM-007

## 11. คำตัดสิน Coding Owner

หลัง Inspector ขั้น A (12 ข้อ) — ข้อในส่วนนี้ชนะ §1–§8

1. **API (Writing Owner และ Test Author ใช้ชื่อเดียวกัน):**
   - `detect.py` ค่าคงที่: `PONG = b"pong aimonitor-cyd 1"`, `PROBE_TIMEOUT = 1.0`, `ENUM_INTERVAL = 2.0`, `NEW_PORT_DELAY = 3.0`, `RESCAN_INTERVAL = 30.0`, `MAX_LINE = 4096`
   - `candidates(ports, exclude=(), last=None) -> list[str]` · `ports` = iterable ของวัตถุที่มี `device`, `vid`, `description`, `hwid` (แบบ `ListPortInfo`) · `exclude` = ชื่อ COM ที่ห้ามลอง (ไม่สนตัวพิมพ์) · คืนชื่อ device ตามลำดับ §3.1
   - `probe(device, port_factory, timeout=PROBE_TIMEOUT, cancel=None) -> (handle, leftover: bytes) | None` · `cancel` = `threading.Event` หรือ `None`
   - `find_board(ports, port_factory, exclude=(), last=None, timeout=PROBE_TIMEOUT, cancel=None) -> (device, handle, leftover) | None` · ใช้ร่วมกันทั้ง `Bridge` และ `flash_ui`
   - `Bridge(config, port_factory=None, reconnect_interval=2.0, comports=None, probe_timeout=PROBE_TIMEOUT, enum_interval=ENUM_INTERVAL, new_port_delay=NEW_PORT_DELAY, rescan_interval=RESCAN_INTERVAL)` · `comports` = callable ไม่มีอาร์กิวเมนต์ คืน list (ค่าเริ่ม `serial.tools.list_ports.comports`)
2. **ตัวนับ:** แก้ §3.3 — ระหว่าง scan บรรทัดจากแอปที่ส่งถึงบอร์ดไม่ได้ นับใน `sys.dropped`/`ai.dropped` ตาม PHASE2B §4 และ PHASE3 §11.6 · `board_dropped` คงความหมายเดิม
3. **Flash กับ auto:** เมื่อ board เป็น auto, `pause_board(port)` **pause เสมอ** ไม่ว่า `port` จะเป็นอะไรหรือ `board_port` จะเป็น `None` (scan อาจแตะพอร์ตใดก็ได้) · `flash_ui` เมื่อ bridge เป็น auto เรียก `pause_board(selected_port)` ทุกครั้งก่อน flash และ `resume_board()` หลังเสร็จ · fixed port คงกติกาเดิม (ตรงพอร์ตเท่านั้น)
4. **ยกเลิก scan:** `probe()` ตรวจ `cancel` ทุกรอบอ่าน (≤ 0.05 s) · ถูกยกเลิก → ปิด handle แล้วคืน `None` · `pause_board()` คืน `True` ได้เมื่อบอร์ดปิดแล้ว **และ** ไม่มี handle ของ scan เปิดอยู่ (ภายใน timeout 3 s เดิม) · `stop()` set cancel แล้ว join `BoardDetect` ไม่เกิน 0.5 s · ผลที่ได้หลังยกเลิกถูกปิดทิ้ง
5. **พอร์ตใหม่:** พอร์ตที่มีอยู่ใน snapshot แรกหลัง `start()` ไม่นับเป็น "ใหม่" · พอร์ตใหม่ทำให้ scan เต็มรอบทันที · ถ้าไม่เจอ นัด scan เต็มรอบ **หนึ่งครั้ง** หลัง scan นั้นจบ `new_port_delay` วินาที · ยกเลิกนัดถ้าพอร์ตนั้นหายไป เจอบอร์ด หรือมี pause/reconfigure/stop
6. **หลังหลุด:** scan ทันทีหลัง `_failed_board` · แต่ scan ที่เกิดจากการหลุดเริ่มได้ไม่เกินหนึ่งครั้งต่อ `reconnect_interval` (กันวนเปิดปิดกับสายหลวม) · ไม่เจอ → ใช้ข้อ 3/4 ของ §3.3 ต่อ
7. **อ่านคำตอบ:** เทียบแบบ bytes `line.strip(b" \t\r\n") == PONG` (ไม่ decode) · บรรทัดยาวสุด `MAX_LINE` ไบต์ไม่นับ `\n` · ยาวกว่านั้นทิ้งจนถึง `\n` ถัดไป · ไบต์ที่อ่านมาแล้วหลัง `\n` ของบรรทัด pong คืนเป็น `leftover` และ core ใส่เป็นจุดเริ่มของ `_board_buf`
8. **fake port:** เรียก `reset_input_buffer()` เฉพาะเมื่อมี (`hasattr`) · `write_timeout` ตั้งเป็น attribute ตามแบบเดิม · fake ไม่ต้องมีเมธอดเพิ่ม
9. **`--flash` ไม่มี `--port`:** คงตาม PHASE3 §11.8 — scan เพื่อเติมช่องพอร์ตเท่านั้น ไม่เริ่มเอง · เฉพาะ `--flash --port auto` ที่เริ่มเองเมื่อเจอ (แทนข้อความใน §6)
10. **ค่าว่างและตัวพิมพ์:** `auto` ไม่สนตัวพิมพ์และตัดช่องว่างหัวท้าย ใน `config.load`/`save`, `Bridge.__init__`/`reconfigure`, CLI `--board`, Settings และตัวติดตั้ง · ค่าว่าง → `auto` **เฉพาะ** `config.load`/`save` และตัวติดตั้ง · CLI `--board ""` และ Settings ที่ว่างยัง error เหมือนเดิม
11. **สถานะเมื่อหยุด/พัก/กำลังหา:** `running == False` หรือ pause → `board_search = None` และไม่ตั้ง `board_error` เป็น `"board not found"` · `"searching"` → `board_error = None` · tray auto: หยุด → `Board: Auto — stopped` · พัก → `Board: Auto — paused` · ป้ายใน Settings อ่านจาก `bridge.status()` (ไม่ใช่ค่าที่ยังไม่บันทึกในช่อง) แสดงเมื่อ `board_auto` เป็นจริง: `Detected: COMn` · `Searching…` · `Not found` · `Stopped` · `Paused` · ไม่ใช่ auto หรือไม่มี bridge → ว่าง
12. **ขอบเขตเล็ก ๆ:** `comports()` โยน exception → ถือเป็น list ว่าง · `description`/`hwid` เป็น `None` → `""` · ชื่อที่ไม่ใช่ `COM<n>` เรียงตามตัวอักษรต่อท้าย `COM<n>` ในกลุ่มเดียวกัน · พอร์ตที่เจอล่าสุด (`last`) เก็บข้าม `stop()`/`start()` และ `reconfigure()` ที่ยังเป็น auto · ล้างเมื่อ reconfigure เป็นค่าอื่นที่ไม่ใช่ auto · หน้าต่าง Flash ระหว่าง scan ปิดปุ่ม Flash/ช่องพอร์ต และปิดหน้าต่าง → ยกเลิก scan · ตัวติดตั้งรับ `auto`, `Auto (detect)` (ไม่สนตัวพิมพ์) หรือช่องว่าง และส่ง `--flash --port auto` เสมอเมื่อเป็น Auto (ห้ามส่ง `--port` ว่าง)

หลัง Test Author ส่งเทสต์ (6 ข้อ):

13. `status()` เพิ่ม `board_paused: bool` · tray ใช้คีย์นี้แสดง `Board: Auto — paused`
14. `leftover` ที่มีบรรทัดครบ (จบ `\n`) → core ประมวลผลทันทีเหมือนข้อมูลที่เพิ่งอ่านจากบอร์ด (route ไปแอปตามเดิม) ไม่ต้องรอข้อมูลรอบถัดไป · ส่วนที่ยังไม่ครบบรรทัดอยู่ใน `_board_buf`
15. พอร์ตที่**หายไป**ไม่ทำให้เกิด scan · มีผลแค่ยกเลิกนัด retry ของพอร์ตนั้น (§11.5) · scan ตามข้อ 3 ของ §3.3 เกิดจากพอร์ตใหม่เท่านั้น
16. โหมด `wifi` → `board_auto = False` ไม่ว่า `board` จะเป็นค่าอะไร
17. `pong aimonitor-cyd 1` ที่ยังไม่มี `\n` ภายใน timeout → ไม่นับ (ไม่เจอ)
18. เทียบ `last` กับชื่อ device แบบไม่สนตัวพิมพ์

หลังรีวิวโค้ด (Reviewer1 + Reviewer2):

19. **leftover ต้องมาก่อนเสมอ:** การรับ handle จาก scan (ตั้ง `_board`, ใส่ leftover) และการประมวลผล leftover ต้องเกิดก่อนการอ่านบอร์ดครั้งแรกของ handle นั้น ไม่ว่า scan จะจบตอนไหนของรอบ loop · `_board_buf` ไม่ถูกล้างหลังจาก loop เริ่มอ่าน handle ใหม่แล้ว (ทางที่แนะนำ: BoardDetect ไม่ตั้ง `_board` เอง แต่ส่งผลผ่านช่องที่ loop รับเองภายใต้ `_lock` ณ จุดเดียว แล้วประมวลผล leftover ทันทีก่อน `_poll_board`)
20. **enumerate ห้ามอยู่ใน loop thread:** การเรียก `comports()` ทุก `enum_interval` ทำใน thread ของ detector (หรือ thread แยก) ไม่ใช่ `CenterMonitorBridge` · `comports()` ที่ช้าหรือค้างต้องไม่ทำให้ sys/ai, pause หรือ reconfigure ช้าลง
21. **รับ handle ล้มเหลว:** exception ระหว่างตั้ง `timeout`/`write_timeout` หรือรับ handle → ปิด handle, `board_search = "not_found"`, BoardDetect จบอย่างปกติ (ไม่มี traceback หลุด) และรอบถัดไปเป็นไปตาม §3.3
22. **สถานะระหว่างรอ scan:** auto, running, ไม่ pause, ยังไม่มีบอร์ด และมี scan ที่นัดไว้หรือกำลังจะเริ่ม (เช่น drop throttle §11.6, หลัง start/resume/reconfigure) → `board_search = "searching"` · ป้าย Settings และ tray ใช้ `board_paused` (§11.13) ตัดสินคำว่า Paused เท่านั้น ห้ามใช้เป็นค่า fallback
23. **หลัง resume (เช่นหลัง flash):** scan ทันทีตาม §3.3 ข้อ 1 · ถ้าไม่เจอ นัด scan ซ้ำ**หนึ่งครั้ง**หลัง `new_port_delay` วินาที (บอร์ดเพิ่งถูกรีเซ็ตโดย esptool อาจยังบูตไม่เสร็จ) แล้วจึงกลับไปใช้ `RESCAN_INTERVAL`

หลัง Test Author รอบ 3:

24. **searching กับ not_found:** scan ที่นัดไว้ภายใน `new_port_delay` (retry ของพอร์ตใหม่ §11.5, follow-up หลัง resume §11.23) หรือรอ drop throttle (§11.6) → `"searching"` · รอแค่ `RESCAN_INTERVAL` → `"not_found"`
25. **ลำดับคำ:** หยุด (`running == False`) ชนะพัก — ทั้ง tray และป้าย Settings แสดง Stopped
26. **IM21:** ทดสอบด้วย `--sys auto` ในโหมด host serial ถูกต้องตามเจตนา (`auto` ไม่นับเป็นชื่อพอร์ตในกฎห้ามซ้ำ)
