# PHASE 5 — แอป PC ส่งเข้า bridge ทาง TCP ในเครื่อง (R-CM-006)

Spec นี้เป็นตัวชี้ขาดของเฟส 5 · อ้างอิง `Requirements.md` R-CM-006 · แทนส่วน com0com ของ PHASE2B/PHASE3 · ข้อตกลงฝั่งแอปอยู่ที่ `docs/HOST_TCP_PROTOCOL.md`

## 1. ไฟล์

| ไฟล์ | งาน |
|---|---|
| `tools/bridge/config.py` | คีย์ใหม่ `host_mode`, `sys_tcp_port`, `ai_tcp_port` (§2) |
| `tools/bridge/core.py` | ฝั่งรับจากแอปแบบ TCP server (§3) |
| `tools/bridge/settings_ui.py` · `tray.py` | ตัวเลือกโหมดและพอร์ต (§4) |
| `installer/CenterMonitor.iss` · `build.ps1` | เอา com0com ออก, ถอนของรุ่น 0.1.0 (§5) |
| `docs/HOST_TCP_PROTOCOL.md` (ใหม่) | ข้อตกลงสำหรับแอป PC (§6) |
| `tools/bridge/tests/test_host_tcp.py` (Test Author) + ปรับเทสต์เดิมที่อ้าง COM21/COM23 | §2–§5 |

## 2. Config

- `host_mode`: `"tcp"` (ค่าเริ่ม) | `"serial"` (โหมดเดิม ใช้คีย์ `sys`/`ai` เป็นชื่อ COM) · ค่าไม่ถูกต้อง → `"tcp"`
- `sys_tcp_port` 7781 · `ai_tcp_port` 7782 · นอก 1–65535 หรือไม่ใช่ int (bool ไม่นับ) → ค่าเริ่ม · สองค่าเท่ากัน → ใช้ค่าเริ่มทั้งคู่
- config เดิมที่ไม่มี `host_mode` (อัปเกรดจาก 0.1.0) → `"tcp"`
- `DEFAULTS["sys"]`/`["ai"]` คงไว้ (ใช้เฉพาะโหมด serial)

## 3. TCP server ฝั่งแอป

- โหมด `tcp`: แต่ละ side (sys, ai) เปิด listening socket ที่ **127.0.0.1** พอร์ตของตัวเอง (ไม่ใช่ 0.0.0.0) · `SO_EXCLUSIVEADDRUSE` บน Windows
- รับครั้งละ 1 client ต่อ side · client ใหม่ → ปิดตัวเก่า (บรรทัดค้างครึ่งของตัวเก่าทิ้ง) ใช้ตัวใหม่
- ข้อมูลไหลเหมือน serial ทุกประการ: บรรทัดจาก client → route ไปบอร์ด · คำตอบบอร์ดที่ `route_reply` ชี้ side นั้น → เขียนกลับ client · ไม่มี client → นับ dropped แบบเดิม
- `status()` ของ side: `connected` = มี client อยู่ · `error` เมื่อ bind ไม่ได้ (เช่นพอร์ตถูกใช้) พร้อมข้อความ `port <n> in use` · bind ไม่ได้ → ลองใหม่ทุก `reconnect_interval`
- เขียนถึง client: timeout 2 s → ปิด client นั้น (ไม่กระทบ side อื่นหรือบอร์ด)
- `stop()`/`reconfigure()` ปิด listening socket และ client ทั้งหมดภายในเวลาเดียวกับเดิม · `pause_board` ไม่กระทบ TCP server (แอปยังต่อได้ บรรทัดถูกนับ dropped ตาม PHASE3 §11.6)
- ไม่มีการยืนยันตัวตน (ตาม R-CM-006 ไม่รวม)

## 4. Settings / tray

- Settings: เลือก "แอปส่งเข้า bridge ทาง" `TCP (แนะนำ)` | `COM (com0com)` · โหมด TCP แสดงช่องพอร์ต sys/ai · โหมด COM แสดงช่อง COM เดิม
- tray tooltip/สถานะแสดง `SystemMonitor: TCP 7781 (connected|waiting)` ในโหมด tcp

## 5. ตัวติดตั้ง

- ไม่แจกและไม่ติดตั้ง com0com · ลบหน้า wizard เลือกพอร์ต com0com · `build.ps1` ไม่ดาวน์โหลด com0com
- `defaults.json` ที่เขียน: `{"board": <ที่ผู้ใช้เลือก, ค่าเริ่ม COM5>, "host_mode": "tcp", "sys_tcp_port": 7781, "ai_tcp_port": 7782, "autostart": ...}`
- หน้าสุดท้ายบอกผู้ใช้: `SystemMonitor → TCP 127.0.0.1:7781` · `AIMonitor → TCP 127.0.0.1:7782` · `Board: <COM>`
- อัปเกรดทับ 0.1.0: ถ้ามี `com0com_pairs.txt` → ลบคู่ตามไฟล์ (ตรวจ index+ชื่อก่อนลบ ตามกติกาเดิม) · ถ้าตัวติดตั้งรุ่นก่อนเป็นผู้ลง com0com และไม่มีคู่เหลือ → ถอน com0com แบบเงียบ · ลบ `com0com_pairs.txt` · ล้มเหลว → แจ้งบนหน้าสุดท้าย ไม่หยุดการติดตั้ง
- ตัวถอนการติดตั้ง: ทำความสะอาด com0com ตามกติกาเดียวกัน (กรณียังค้างจาก 0.1.0)
- `installer/VERSION` → `0.2.0`

## 6. ข้อตกลงฝั่งแอป (`docs/HOST_TCP_PROTOCOL.md`)

เอกสารสั้นสำหรับทีมแอป: พอร์ต · ต่อแบบ TCP ธรรมดาไป 127.0.0.1 · บรรทัดเดียวกับ serial (UTF-8, จบ `\n`) · คำตอบเหมือน serial · bridge ไม่ทำงาน → ต่อไม่ได้ ให้ลองใหม่ทุก 2–5 s · client ใหม่แทนตัวเก่า · ควรมีตัวเลือกในแอป: COM ตรง | TCP bridge (พอร์ตแก้ได้)

## 7. Definition of Done

pytest ผ่าน (รวมเทสต์ bind เฉพาะ 127.0.0.1) · build ตัวติดตั้งผ่าน ไม่มี com0com ใน output · ผู้ใช้ตรวจตาม R-CM-006

## 11. คำตัดสิน Coding Owner

หลัง Inspector ขั้น A (11 ข้อ) — ข้อในส่วนนี้ชนะ §1–§7

1. ล้าง com0com ตอนอัปเกรด/ถอน (ไม่พึ่งว่า driver โหลดได้): ถ้ามี `com0com_pairs.txt` → พยายาม `setupc remove` คู่ของเรา (ตรวจ index+ชื่อ) ล้มก็ไปต่อ · ถ้ามี `com0com_installed_by_us.txt` → รัน uninstaller ของ com0com แบบเงียบ (`uninstall.exe /S` ใน path จาก `com0com_path.txt`) **ไม่ว่าจะเหลือคู่หรือไม่** · ไม่ได้ลงเอง → ไม่ถอน com0com · ลบ `com0com_pairs.txt`, `com0com_path.txt`, `com0com_installed_by_us.txt` เสมอ · ทั้งหมด best-effort ไม่หยุดการติดตั้ง ผลแสดงบนหน้าสุดท้าย
2. ห้ามบล็อก loop: socket ของ client และ listener เป็น non-blocking · คำตอบถึง client ใส่ buffer ต่อ client (สูงสุด 64 KB) แล้วเขียนเท่าที่ได้ในแต่ละรอบ · buffer เต็ม หรือค้างเขียนไม่ออกเกิน 2 s → ปิด client นั้น
3. โหมด tcp: `port_factory` ใช้เฉพาะบอร์ด · sys/ai เปิด listener จริงบน 127.0.0.1 ตามพอร์ตใน config (เทสต์ใช้พอร์ตว่างที่สุ่มได้) · ค่าเริ่ม `host_mode` = `"tcp"` ทั้งใน `config.load` และเมื่อ dict ที่ส่งให้ `Bridge` ไม่มีคีย์นี้ — เทสต์เดิมที่พึ่ง sys/ai แบบ serial ต้องตั้ง `host_mode: "serial"`
4. bind: ใช้ `SO_EXCLUSIVEADDRUSE` · error 10048 หรือ 10013 → `error = "port <n> in use"` แล้วลองใหม่ทุก `reconnect_interval` · `reconfigure()` เปิด listener ใหม่เฉพาะเมื่อ `host_mode` หรือพอร์ตของ side นั้นเปลี่ยน (ไม่ปิดเปิด listener ถ้าเปลี่ยนแค่ค่าบอร์ด)
5. client หลุด (`recv()==b""`, reset, เขียนไม่ออก) → ปิดเฉพาะ client ทิ้งบรรทัดค้างครึ่ง listener ยังรับต่อทันที (ไม่ผ่าน `_failed_side`) · รับ client ที่ค้างใน backlog ทั้งหมดในรอบเดียว เก็บตัวล่าสุด · `TCP_NODELAY` บน client
6. `status()` ของ side โหมด tcp: `mode: "tcp"`, `port: <int>`, `connected`: listener เปิดอยู่, `client`: มี client, `error` · `overall_color`: side ที่นับเป็น "ตั้งค่าแล้ว" ในโหมด tcp คือ side ที่มี client · side ที่ไม่มี client และไม่มี error ไม่ทำให้เหลือง · side ที่มี error → เหลือง · tray แสดง `TCP 7781 connected|waiting|port in use`
7. `config.save()` ตรวจและแก้ค่าแบบเดียวกับ `load()` (host_mode, พอร์ต, พอร์ตซ้ำ → ค่าเริ่มทั้งคู่)
8. Settings ตรวจพอร์ตก่อนบันทึก: จำนวนเต็ม 1–65535 และไม่ซ้ำกัน · ผิด → แจ้งข้อความและไม่บันทึก
9. เพิ่มใน `docs/HOST_TCP_PROTOCOL.md`: ใช้ `127.0.0.1` ห้ามใช้ `localhost` (อาจไป `::1`) · ต้องอ่านคำตอบออกต่อเนื่อง ไม่งั้นถูกตัดหลัง 2 s · TCP เป็น stream ต้องตัดบรรทัดที่ `\n` เอง (คำตอบจบ `\r\n`) · bridge รับบรรทัดยาวสุดเท่ากับ serial (4095 ไบต์สำหรับ AI)
10. เทสต์ใช้พอร์ตว่างแบบสุ่ม ห้ามใช้ 7781/7782 · ตรวจ loopback ด้วย `getsockname()[0] == "127.0.0.1"`
11. (หลังรันเทสต์) คำตอบบอร์ดที่ `route_reply` ชี้ไป side โหมด tcp ที่ไม่มี client → ทิ้งและนับ `dropped` ของ side นั้น +1 (ไม่เก็บไว้ส่งทีหลัง)
12. `is_active` ของ side โหมด tcp ใช้ `client` แทน `open` (มี client และ `last_rx` ไม่เกิน 120 s) · `status()` ไม่ต้องมีคีย์ `open` สำหรับ tcp
13. (หลังรีวิวโค้ด) ยอมรับเป็นข้อจำกัดที่รู้: โหมดบอร์ด WiFi ที่ต่อไม่ได้ ทำให้ loop รอ connect ได้ถึง `CONNECT_TIMEOUT` (3 s) ต่อรอบ และเขียนบอร์ดที่ค้างรอได้ถึง 2 s — ระหว่างนั้นฝั่ง TCP ตอบช้า แต่ไม่มีข้อมูลผิดทาง (บรรทัดถูกนับ dropped อยู่แล้วเพราะบอร์ดไม่พร้อม)
14. CLI: `_validate` ตรวจ sys/ai เฉพาะ `host_mode == "serial"` · README ระบุว่า `--sys/--ai` ใช้กับโหมด serial เท่านั้น · หน้าสุดท้ายของตัวติดตั้งต่อท้าย "(ค่าเริ่มต้น — ถ้าเคยแก้ใน Settings จะใช้ค่านั้น)" (ภาษาอังกฤษตามหน้าเดิม)
