# เฟส 2B — bridge ฝั่ง PC + tray (R-CM-003)

ผู้เขียน spec: Coding Owner · 2026-12-05 · ครอบ requirement: **R-CM-003** (`Requirements.md`)
Scope ไฟล์: `tools/bridge/` เท่านั้น (+ ย่อหน้าใน `README.md` ถ้ามีไฟล์แล้ว ไม่มีให้สร้าง `tools/bridge/README.md`)

## 1. ภาพรวม

```
SystemMonitor ──► COM20 ═com0com═ COM21 ─┐
                                          ├─► bridge ──► COM5 (บอร์ด CYD)
AIMonitor     ──► COM22 ═com0com═ COM23 ─┘        ◄── คำตอบของบอร์ด แยกกลับให้ถูกฝั่ง
```

Python 3.11+ · dependency: `pyserial`, `pystray`, `Pillow` (tray) — ใส่ใน `tools/bridge/requirements.txt` · tkinter (มากับ Python) สำหรับหน้าต่างตั้งค่า

## 2. โมดูล

| ไฟล์ | หน้าที่ | ข้อห้าม |
|---|---|---|
| `core.py` | `Bridge` — เปิดพอร์ต, ประกอบบรรทัด, ส่งต่อ, แยกคำตอบ, เชื่อมใหม่, สถิติ | ห้าม import pystray/tkinter/PIL |
| `routing.py` | `route_reply(line: bytes) -> "sys" \| "ai"` (pure) | pure function |
| `config.py` | โหลด/บันทึก config | |
| `tray.py` | ไอคอน tray + เมนู | |
| `settings_ui.py` | หน้าต่างตั้งค่า (tkinter) | |
| `__main__.py` | จุดเริ่ม: `python -m tools.bridge` (รันจาก root ของ repo) และ `pythonw -m tools.bridge` | |
| `tests/` | pytest | ห้ามเปิดพอร์ตจริง |

`Bridge(config, port_factory=serial.Serial, reconnect_interval=2.0)` — `port_factory()` เรียก**ไม่มีอาร์กิวเมนต์** คืนวัตถุแบบ pyserial ที่**ยังไม่เปิด** มี attribute `port`, `baudrate`, `timeout`, `dtr`, `rts`, `is_open`, `in_waiting` และ method `open()`, `read(n)`, `write(b)`, `close()` · Bridge ตั้ง attribute แล้วจึง `open()` ทุกพอร์ต · เทสต์ใส่ fake และ `reconnect_interval` เล็ก ๆ ได้

## 3. พอร์ต

- บอร์ด: baudrate 115200, timeout อ่านสั้น (≤ 0.05 s) · **เปิดแบบ DTR/RTS ปิด**: สร้าง `serial.Serial()` เปล่า ตั้ง `port`, `baudrate`, `dtr=False`, `rts=False` แล้วจึง `open()` (กันบอร์ดรีเซ็ต)
- ฝั่ง sys / ai: พอร์ตเสมือน (ปลายฝั่ง bridge ของคู่ com0com) 115200 · ค่าว่าง = ปิดฝั่งนั้น
- เปิดไม่ได้หรือหลุดระหว่างใช้ (`SerialException`/`OSError`) → ปิดพอร์ตนั้น บันทึกสาเหตุล่าสุด แล้วลองเปิดใหม่ทุก 2 วินาที โดยฝั่งอื่นยังทำงานต่อ
- ไม่มี thread ไหนค้างเกิน 1 วินาทีตอนสั่ง `stop()`

## 4. การส่งต่อ

- ขีดจำกัดบรรทัดทุกทิศทาง: 16384 ไบต์ **ไม่รวม** `\n` — เกินนั้นทิ้งจนถึง `\n` ถัดไป และนับ `dropped` ของฝั่งนั้น (บอร์ด→host นับในฝั่ง `board_dropped`)
- **host → บอร์ด:** แต่ละฝั่ง (sys, ai) มี buffer ของตัวเอง สะสม byte จนเจอ `\n` แล้วเขียนทั้งบรรทัด (รวม `\n`) ลงบอร์ดใน **ครั้งเดียวภายใต้ lock** — บรรทัดจากสองฝั่งต้องไม่ปนกัน
  - ไม่แก้เนื้อหา ไม่เติม/ตัด `\r`
  - ถ้าบอร์ดยังไม่เชื่อมต่อ หรือ `write()` ลงบอร์ดล้มเหลว บรรทัดถูกทิ้ง (นับ `dropped` ไม่นับ `lines_in`) ไม่เก็บค้าง · write ล้มเหลว = บอร์ดหลุด (§3)
- **บอร์ด → host:** ประกอบเป็นบรรทัดเหมือนกัน แล้ว `route_reply`:

| บรรทัด — ตัดสินบน `bytes` ไม่ decode: `line.strip(b" \t\r\n")` | ไปฝั่ง |
|---|---|
| ว่าง (คำตอบ diag ของ SYS ที่ไม่มีข้อมูล) | sys |
| ขึ้นต้นด้วย `{` | sys |
| ขึ้นต้นด้วย `#` (log ของ firmware) | sys |
| ขึ้นต้นด้วย `hello sysmon` | sys |
| อื่น ๆ ทั้งหมด (`pong`, `ok`, `err …`, `style N`, `rotation N`, `hello aimonitor…`) | ai |

  เขียนบรรทัดเดิม (ไม่แก้) ไปฝั่งนั้นถ้าเปิดอยู่ ไม่เปิดก็ทิ้ง

## 5. สถานะ

`Bridge.status()` คืน dict (หรือ dataclass) ที่มี: `running`, `board_connected`, `board_error` (ข้อความล่าสุดหรือ None) และต่อฝั่ง `sys`/`ai`: `port`, `open`, `error`, `lines_in` (host→บอร์ด), `lines_out` (บอร์ด→host), `dropped`, `last_rx` (เวลาที่ได้บรรทัดล่าสุดจาก host, monotonic)
- ฝั่ง **active** = `open` และ `last_rx` ไม่ใช่ None และ `now - last_rx <= 120`
- `overall_color(status, now) -> "red"|"yellow"|"green"` (pure): **red** = bridge หยุดหรือบอร์ดไม่เชื่อมต่อ · **green** = บอร์ดเชื่อมต่อ และมีอย่างน้อยหนึ่งฝั่งที่ตั้งพอร์ตไว้ และทุกฝั่งที่ตั้งพอร์ตไว้ active · **yellow** = กรณีอื่น (รวมไม่ได้ตั้งพอร์ตฝั่งใดเลย)

## 6. Config

- ไฟล์ `%APPDATA%\CenterMonitor\bridge.json` (สร้างโฟลเดอร์ถ้าไม่มี) — ใช้ที่นี่แทน "ข้างโปรแกรม" เพราะเมื่อติดตั้งลง Program Files (เฟส 3) จะเขียนไม่ได้ · `load(path=None)` / `save(cfg, path=None)` รับ path เพื่อให้เทสต์ไม่แตะไฟล์จริง
- รูปแบบ: `{"board": "COM5", "sys": "COM21", "ai": "COM23", "autostart": true}` · ไฟล์ไม่มี/เสีย → ใช้ค่าเริ่ม `COM5`/`COM21`/`COM23`/`true` และไม่ลบไฟล์เสีย (เขียนทับเมื่อบันทึกครั้งถัดไป)
- `autostart` ยังไม่ใช้ในเฟสนี้ (เฟส 3 ใช้) แต่ต้องอ่าน/เขียนคงค่าไว้
- CLI `--board`, `--sys`, `--ai` ทับค่าจากไฟล์เฉพาะรอบนั้น (ไม่บันทึก) · `--no-tray` รันแบบ console พิมพ์สถานะทุก 10 วินาที จน Ctrl+C

## 7. Tray

- ไอคอนวงกลม 64×64 สีตาม `overall_color` อัปเดตทุก 1 วินาที (เปลี่ยนรูปเมื่อสีเปลี่ยนเท่านั้น)
- tooltip: `CenterMonitor bridge — Board: COM5 ok · System: active · AI: idle` (ไม่เกิน 127 ตัวอักษร)
- เมนู (คลิกขวา):
  1. บรรทัดสถานะ 3 บรรทัด (กดไม่ได้): `Board COM5: connected` / `System COM21: 1234 lines` / `AI COM23: no data` — ตัวเลขคือ `lines_in` · `no data` = ยังไม่เคยได้บรรทัด · ไม่ได้ตั้งพอร์ต = `off`
  2. `Settings…`
  3. `Stop bridge` / `Start bridge` (สลับ) — stop ปิดพอร์ตทั้งหมด (ปล่อย COM5)
  4. `Quit`

## 8. หน้าต่าง Settings

- tkinter หน้าต่างเดียว (ห้ามเปิดซ้อน — เปิดอยู่แล้วให้ยกขึ้นหน้า) · combobox 3 ช่อง: Board, System, AI — รายการจาก `serial.tools.list_ports.comports()` (แสดง `COMx — description`) แก้พิมพ์เองได้ และมีตัวเลือกว่าง (= ปิดฝั่งนั้น สำหรับ System/AI)
- ปุ่ม `Refresh ports` · `Save` · `Cancel`
- ค่าที่ใช้คือคำแรกของข้อความ (ก่อนช่องว่างแรก) เช่น `COM5 — USB-SERIAL CH340` → `COM5`
- ตรวจก่อนบันทึก: Board ห้ามว่าง · พอร์ตที่ไม่ว่างห้ามซ้ำกัน (เทียบแบบไม่สนตัวพิมพ์) → แสดงข้อความในหน้าต่าง ไม่บันทึก
- Save → เขียน config · ถ้า bridge ทำงานอยู่ ให้เชื่อมพอร์ตใหม่ทันที (หยุดแล้วเริ่มด้วยค่าใหม่) · ถ้าหยุดอยู่ ให้คงหยุดไว้
- tkinter ต้องรันใน thread ที่ปลอดภัย (pystray มี loop ของตัวเอง — ใช้ thread แยกที่สร้าง `Tk()` ของตัวเองต่อการเปิดหนึ่งครั้ง หรือวิธีอื่นที่ไม่ค้าง)

## 9. เทสต์ (pytest, ไม่ใช้พอร์ตจริง)

- สองฝั่งส่งบรรทัดเป็นชิ้น ๆ สลับกัน (เช่นแบ่งทีละ 1–7 ไบต์) → บอร์ดได้ทุกบรรทัดครบ ไม่ปน และลำดับภายในฝั่งเดียวกันคงเดิม
- บรรทัด 6 KB ผ่านครบ · บรรทัด 20 KB ถูกทิ้งและ `dropped` = 1 แล้วบรรทัดถัดไปยังผ่าน
- `route_reply` ทุกแถวในตาราง §4 (รวม `\t`, บรรทัดว่าง, `#`, byte ที่ไม่ใช่ UTF-8)
- บอร์ด→host บรรทัดเกิน 16384 ถูกทิ้ง · write ลงบอร์ดล้มเหลว → `dropped` +1 และ `board_connected` False
- คำตอบของบอร์ดไปถูกฝั่ง และฝั่งที่ปิดอยู่ไม่ทำให้พัง
- พอร์ตบอร์ดโยน exception ระหว่างอ่าน → `board_connected` เป็น False แล้วกลับเป็น True เมื่อ factory คืนพอร์ตได้อีก (ใช้เวลารอที่ตั้งค่าได้ในเทสต์ ไม่ sleep 2 วินาทีจริง)
- `overall_color` ทุกกรณี · config: ไม่มีไฟล์, ไฟล์เสีย, บันทึกแล้วโหลดกลับ
- เปิดพอร์ตบอร์ดด้วย dtr/rts False ก่อน open (ตรวจผ่าน fake)
- คำสั่ง: `python -m pytest tools/bridge/tests -q -n 12` ถ้ามี pytest-xdist ไม่มีก็ไม่ต้องใส่ `-n`

## 10. ส่งมอบ (Writing Owner)

รายการไฟล์ · ผล pytest · วิธีรันเอง (`pip install -r tools/bridge/requirements.txt` แล้ว `python -m tools.bridge`) · สิ่งที่ยังไม่ได้ตรวจ (ทุกอย่างที่ต้องใช้ com0com/บอร์ดจริง)

## 11. คำตัดสินหลัง Test Author (2026-12-05)

- `Bridge` มี `start()`, `stop()`, `status()` · `status()` คืน dict · `board_dropped` เป็น key ระดับบนสุดของ status
- `overall_color(status, now)` อยู่ใน `core.py`
- `config.load(path=None)` คืน dict ที่มี key `board`, `sys`, `ai`, `autostart`
- ขีด 16384: บรรทัดยาว 16384 ไบต์ (ไม่รวม `\n`) ผ่าน · 16385 ถูกทิ้ง
- BOM หรือ byte อื่นหน้าบรรทัดไม่ตัด → ตัดสินตามตาราง (ไป ai)
