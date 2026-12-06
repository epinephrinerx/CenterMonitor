# เฟส 1 — firmware รวม + เมนูหลัก (R-CM-001)

ผู้เขียน spec: Coding Owner · 2026-12-05 · ครอบ requirement: **R-CM-001** (`Requirements.md`)
ต้นทาง (อ่านอย่างเดียว ห้ามแก้): `D:\Dev\ESP32\SystemMonitor-ESP` (เรียก **SYS**) · `D:\Dev\ESP32\AIMonitor-ESP` (เรียก **AI**)

## 1. หลักการ

- ยกโค้ดสองชุดมา **แก้ให้น้อยที่สุด** พฤติกรรมเดิมของแต่ละหน้าต้องเหมือนเดิมทุกจุด ยกเว้นที่ spec นี้สั่ง
- จอแนวนอน 320×240 เท่านั้น (rotation 1 หรือ 3) · ฟอนต์ในตัวของ TFT_eSPI (ไม่มีอักษรไทยบนจอ)
- ไม่เพิ่ม dependency นอกจากที่สองโปรเจกต์ใช้อยู่ (TFT_eSPI 2.5.43, XPT2046 v1.4, ArduinoJson 7.2.1)

## 2. โครงไฟล์

| ที่อยู่ใหม่ | มาจาก | หมายเหตุ |
|---|---|---|
| `lib/feed/` | SYS `lib/feed/` | ไม่แก้ |
| `lib/pet/` | SYS `lib/pet/` | ไม่แก้ |
| `lib/aictl/controls.{h,cpp}` | AI `src/controls.*` | ย้ายเข้า lib เพื่อให้ env native build ได้ ไม่แก้ตรรกะ |
| `lib/route/route.{h,cpp}` | ใหม่ | §4 — ห้าม include Arduino/TFT |
| `lib/menu/menu_logic.{h,cpp}` | ใหม่ | §6.3 สถานะแหล่งข้อมูล + hit test ของเมนู — ห้าม include Arduino/TFT |
| `src/sys/` | SYS `src/{ui,diag_view,penguin,pet_view}.*` | ครอบด้วย `namespace sysv { … }` |
| `src/ai/` | AI `src/{ui,model,logos}.*` | ครอบด้วย `namespace aiv { … }` |
| `src/menu_view.{h,cpp}` | ใหม่ | วาดหน้าเมนู §6 |
| `src/center_stub.{h,cpp}` | ใหม่ | หน้าชั่วคราว §7 (เฟส 2A จะแทน) |
| `src/main.cpp` | ใหม่ (รวมจาก main ทั้งสอง) | §3–§5 |
| `test/` | SYS `test/*` + AI `test/*` + ใหม่ | §9 |
| `tools/send_mock.py` | รวม SYS/AI `tools/send_mock.py` | §8 |
| `LICENSE` | AI `LICENSE` | GPL-3.0 |
| `platformio.ini` | รวม | §9 |

namespace มีไว้กันชื่อชน (`uiBegin`, `uiTick` ฯลฯ มีทั้งสองชุด) — แก้เฉพาะชื่อที่ชนหรือที่ spec สั่งเท่านั้น
ตัวแปรร่วม `TFT_eSPI tft`, `XPT2046_Touchscreen ts` นิยามครั้งเดียวใน `main.cpp` (โค้ดเดิมใช้ `extern TFT_eSPI tft;` อยู่แล้ว — ให้ extern อยู่นอก namespace)

## 3. สถานะหลักใน main.cpp

- `enum class Screen { Menu, Center, System, Ai }` — บูตเข้า `Menu` เสมอ ไม่จำข้ามการปิดเปิด
- เปลี่ยนหน้า (`goTo(Screen)`) → หน้าที่จะแสดงวาดใหม่ทั้งจอในรอบวาดถัดไป (ใช้ฟังก์ชัน "วาดใหม่ทั้งจอ" ที่มีอยู่ เช่น `sysv::uiRotationChanged()` / `aiv::uiOrientationChanged()`)
- **ทุกอย่างที่เป็นข้อมูลทำงานตลอดไม่ว่าแสดงหน้าไหน:** การรับ serial, parse, diag ของ feed, `onLive()`, `petViewTick()` (AURA ต้องเดินต่อ), snapshot ของ AI, NVS ของ style, LED
- **การวาดทำเฉพาะหน้าที่แสดงอยู่:** หน้าที่ซ่อนอยู่ห้ามเขียนลง TFT · `uiOnLive`/`petViewTick` ของ SYS ไม่วาดเอง (ตั้ง dirty) เรียกได้ตลอด · แต่ `sysv::uiBegin()` และ `aiv::uiBegin()` เดิมวาดลงจอทันที → ต้องแยกให้ `uiBegin()` แค่จอง sprite/ตั้งสถานะ ไม่เขียน TFT จนกว่าหน้านั้นถูกแสดงครั้งแรก (บูตแล้วต้องเห็นเมนูทันที ไม่มีหน้าอื่นวาบ)
- `goTo(x)` ต้องวาดหน้าใหม่ทั้งจอทันทีในรอบ loop ถัดไป (ไม่รอรอบ 1 วินาทีของ AI)
- การเปลี่ยนหน้าอัตโนมัติทุก 10 วินาทีของ AI นับเฉพาะตอนอยู่หน้า Ai (เข้า Ai ใหม่ → นับเริ่มจาก 0)

## 4. Serial: พอร์ตเดียว สองโปรโตคอล

- `Serial.setRxBufferSize(8192)` · 115200 · ตอนบูตพิมพ์ `hello sysmon-esp feed2\n` แล้ว `hello aimonitor-cyd 1\n`
- ใช้ `feed::LineBuffer` ของ SYS (รับบรรทัดยาว ~6 KB) ตัวเดียว บรรทัดที่ล้น buffer นับใน overflows ของ diag เหมือนเดิม ไม่ตอบอะไร
- คำสั่ง diag เดิมของ SYS (`{"k":"diag"}` ฯลฯ) เช็กก่อนเหมือนเดิม
- จากนั้น `route::classify(line, len)` → `route::Kind`:

| เงื่อนไข (ตัด space/`\r` หัวท้ายก่อน) | Kind | ทำอะไร |
|---|---|---|
| ว่าง | `Empty` | ข้าม |
| ตรงกับ `ping` | `Ping` | พิมพ์ `pong aimonitor-cyd 1` |
| ตัวแรกไม่ใช่ `{` | `Feed` | ส่ง `feed::parseLine` (diag นับ not_json ตามเดิม) ไม่ตอบ |
| JSON ถูกต้อง มีคีย์ระดับบนสุด `"k"` | `Feed` | ทางเดิมของ SYS |
| JSON ถูกต้อง ไม่มี `"k"` แต่มี `"v"` | `Ai` | `handleLine` เดิมของ AI (`ok`/`err …`/`style N`) |
| JSON ถูกต้อง ไม่มีทั้ง `"k"` และ `"v"` | `Feed` | diag นับ no_kind ตามเดิม |
| JSON ไม่ถูกต้อง และมีข้อความ `"p":` อยู่ในบรรทัด | `Ai` | ทางของ AI → ตอบ `err json …` ตามเดิม |
| JSON ไม่ถูกต้อง กรณีอื่น | `Feed` | diag นับ bad_json ตามเดิม |

- ขีดจำกัดเดิมของ AI: ถ้า `classify` ได้ `Ai` และความยาวดิบของบรรทัด (ไม่รวม `\n` แต่**นับ** `\r`) ≥ 4096 ไบต์ → `main.cpp` ตอบ `err too_long` ไม่ parse (≤ 4095 parse ปกติ — ตรงกับ AI เดิม)
- `classify` ต้องไม่แก้ไข buffer และไม่จองหน่วยความจำ heap ต่อบรรทัดเกิน 1 KB (ใช้ ArduinoJson พร้อม filter `{"k":true,"v":true}` หรือสแกนคีย์ระดับบนสุดเองก็ได้)
- บรรทัดที่ AI เดิมตอบ `err unknown` (ไม่ขึ้นต้นด้วย `{`) ตอนนี้ไปทาง Feed และไม่ตอบ — ตั้งใจ

## 5. NVS, ทิศจอ, LED, ทัช, log

- **log ที่ไม่ใช่โปรโตคอล** ของ SYS (`nvs aura=…`, `err nvs open`, `err nvs aura`, ข้อมูล heap จาก `uiBegin`) และ log อื่นที่ firmware พิมพ์เองต้องขึ้นต้นด้วย `# ` (เช่น `# nvs aura=1051`, `# err nvs open`) เพื่อไม่ให้ถูกนับเป็น `err` ของ AI · คำตอบตามโปรโตคอลของทั้งสองฝั่งคงรูปเดิมทุกตัวอักษร

- namespace `sysmonesp` (AURA ฯลฯ) และ `aimonitor` (light, pause, pcat, style) ใช้ key เดิมทุกตัว
- ทิศจอเป็นค่าเดียวของทั้งเครื่อง: namespace ใหม่ `centermon` key `rot` · ถ้ายังไม่มี: ใช้ `aimonitor/rot` ถ้ามีและเป็น 1 หรือ 3 → ไม่เช่นนั้นใช้ `sysmonesp/rot` ถ้ามีและเป็น 1 หรือ 3 → ไม่เช่นนั้น 3 · แล้วเขียนลง `centermon/rot` ครั้งเดียว · ถ้ามีแต่ไม่ใช่ 1/3 → 3
- หมุนจอ (ปุ่ม ⟳ ทุกหน้า หรือกดค้าง 2 วินาทีที่ไหนก็ได้) → สลับ 1↔3, บันทึก `centermon/rot`, พิมพ์ `rotation N`, ทุกหน้า (รวมหน้าที่ซ่อนอยู่) ถูกสั่งวาดใหม่ทั้งจอเมื่อแสดงครั้งถัดไป
- LED หลังบอร์ด: ใช้ `updateLed()` ของ AI ทุก 1 วินาที ทุกหน้า (เฟส 2A จะแทน)
- ทัช: ใช้ตรรกะเดิม (dropout 80 ms, ตัดสินตอนปล่อย, พิกัดตอนเริ่มแตะ) ชุดเดียว แล้วส่งแตะสั้นไปให้หน้าที่แสดงอยู่ · ปุ่ม Home ถูกเช็กก่อนปุ่มอื่นของหน้านั้น

## 6. หน้าเมนูหลัก

### 6.1 เลย์เอาต์ (พิกัดในทิศจอปัจจุบัน 320×240)

```
y 0–27   header: "CenterMonitor" (font 2) ซ้าย · ปุ่ม ⟳ ตำแหน่ง/ขนาด/hit rect เดียวกับ ⟳ ของ AI (`rotateBtnX`, `headerHit` ใน controls.h) · นาฬิกา HH:MM ขวาสุดในช่องนาฬิกาเดียวกับ AI
y 34–110 ปุ่ม Center: x 8–311 (กว้างเต็ม)
y 118–232 ปุ่ม System: x 8–155 · ปุ่ม AI: x 164–311
```

- ปุ่ม: กรอบมุมมน (รัศมี 8) · ไอคอนซ้าย (≈40 px) · ชื่อ font 4 ถ้าวางพอดีในปุ่ม ไม่พอให้ใช้ font 2 (ห้ามล้นกรอบ) · บรรทัดสถานะ font 2 · พิกัดทุกช่วงใน §6 รวมปลายทั้งสองข้าง (inclusive)
  - Center: ไอคอนตาราง 2×2 · บรรทัดสถานะ `System <จุด> AI <จุด>`
  - System: เพนกวินย่อ (วาดด้วยรูปทรงพื้นฐาน ไม่ต้องเคลื่อนไหว) · สถานะ `Live` / `Lost` / `No data`
  - AI: โลโก้ Claude จาก `logos.h` · สถานะ `Live` / `Lost` / `No data`
- จุดสถานะ: Live = เขียว ● · Lost = เหลือง ● · None = เทา ○
- ปุ่ม System/AI ที่สถานะไม่ใช่ Live วาดสีจาง (ข้อความและกรอบเทา) แต่ยังแตะได้
- นาฬิกา: ถ้าเคยได้เวลาจาก feed (`haveClock`) ใช้ `feed::clockNow` เสมอ (แม้ feed จะ Lost) · ไม่เช่นนั้นถ้ามี snapshot และ `snap.now > 0` ใช้ `snap.now + วินาทีที่ผ่าน + tzMin*60` · ไม่มีทั้งคู่ → `--:--`
- วาดใหม่เมื่อสถานะหรือนาทีเปลี่ยน ห้ามล้างทั้งจอทุกวินาที (ไม่กระพริบ)

### 6.2 การแตะ

- แตะในพื้นที่ปุ่ม (ขยายออก 3 px ทุกด้าน — ไม่ทับกัน: Center ถึง y 113, System/AI เริ่ม y 115, ช่อง y 114 = ไม่โดนปุ่มใด) → `goTo` หน้านั้น · แตะ ⟳ (เช็กก่อน) → หมุน · ที่อื่น → ไม่ทำอะไร

### 6.3 `lib/menu/menu_logic` (pure, เทสต์ native ได้)

- `enum class Src : uint8_t { None, Live, Lost }`
- `Src sysState(bool everLive, uint32_t lastLiveMs, uint32_t nowMs)` — ใช้เกณฑ์เดียวกับ `feed::linkStatus` (เรียกใช้ได้เลย): ไม่เคย → None · ขาดตามเกณฑ์ของ feed → Lost · อื่น ๆ → Live
- `Src aiState(bool hasSnap, uint32_t secsSinceFrame)` — ไม่มี → None · `secsSinceFrame >= 180` → Lost · อื่น ๆ → Live
- `enum class MenuHit : uint8_t { None, Center, System, Ai, Rotate }` และ `MenuHit menuHit(int x, int y, int screenW)` ตามพิกัด §6.1/§6.2 — `screenW` ใช้หาตำแหน่ง ⟳ เท่านั้น (เรียก `headerHit` ของ AI แล้วนับเฉพาะ `HIT_ROTATE`) ปุ่มใหญ่ใช้พิกัดคงที่

## 7. ปุ่ม Home บนหน้าอื่น และหน้า Center ชั่วคราว

- ไอคอนบ้านวาดด้วยรูปทรงพื้นฐาน ที่ซ้ายสุดของ header
- **System:** header ของ SYS สูง 24 px (`A_HEAD` y 0–23) ปุ่ม ⟳ อยู่ที่ `A_BTN = {194,2,28,20}` · ไอคอนบ้าน 20×20 ที่ x 2–21, y 2–21 · hit rect x 0–27, y 0–24 · ของเดิมที่อยู่ซ้ายของ AURA เลื่อนขวา 24 px และ `AURA_X` เลื่อนตาม โดยทุกอย่างต้องจบก่อน x 190 (`AURA_MAX_RIGHT`) — ถ้าไม่พอให้ย่อข้อความ/ตัวเลข AURA ไม่ใช่ย้ายปุ่ม ⟳ · ปุ่ม ⟳ และนาฬิกาอยู่ที่เดิม
- **AI:** ไอคอนบ้าน 20×20 ที่ x 2–21 กลางแนวตั้งของแถบบน · hit rect x 0–27 สูงเท่า hit ของปุ่มอื่นใน `headerHit` · ข้อความ/จุดบอกหน้าที่อยู่ซ้ายเลื่อนขวา 24 px · ปุ่ม ⏸ ◐ ⟳ นาฬิกา อยู่ที่เดิม · เพิ่ม `HIT_HOME` ใน `HeaderHit` ได้ (เทสต์ controls เดิมต้องยังผ่าน)
- **Center ชั่วคราว:** ใช้ geometry ของ AI
- ห้ามมีอะไรทับกันใน header ทั้งสองทิศจอ (เกณฑ์ตรวจรับ)
- **หน้า Center ชั่วคราว:** header ("CenterMonitor", Home, นาฬิกา, ⟳) + ข้อความ `Coming soon` กลางจอ font 4

## 8. tools/send_mock.py

- รวมสอง mock เดิมเป็นไฟล์เดียว: `--port COM5` · `--source sys|ai|both` (ค่าเริ่ม both) · `--sys-scenario` (ชื่อ scenario เดิมของ SYS) · `--ai-scenario` (ของ AI) · `--style gauge|bar` · `--once` · `--no-minute`
- `both`: live ทุก 1 วินาที, minute ทุก 60 วินาที, AI snapshot ทุก 10 วินาที บนพอร์ตเดียว เขียนทีละบรรทัดเต็ม
- อ่านบรรทัดที่บอร์ดตอบตลอด นับ `ok` / `err …` แล้วพิมพ์สรุปทุก 30 วินาที และตอนจบ (Ctrl+C)
- เปิดพอร์ตแบบ DTR/RTS ปิด (ตาม AI PROTOCOL.md)

## 9. Build และเทสต์

- `platformio.ini`
  - `[env:cyd2usb]` — flags รวมของสองโปรเจกต์ (ชุด TFT เหมือนกัน) + `-DUNITY_SUPPORT_64` · `test_port = COM5`
  - `[env:native]` — `platform = native`, `-std=gnu++17`, `lib_deps = bblanchon/ArduinoJson@7.2.1`, `build_src_filter = -<*>` (เทสต์ใช้เฉพาะ lib/) · `test_ignore` เทสต์ที่ต้องใช้บอร์ด (ถ้ามี)
- `[env:native]` ใส่ `-DUNITY_SUPPORT_64` ด้วย
- เทสต์ที่ยกมา (`test_feed`, `test_fmt`, `test_linebuf`, `test_pet`, `test_diag`, `test_controls`, `test_controls_p2`) ต้องรันและผ่านบน `env:native` · อนุญาตให้ Test Author แก้เฉพาะส่วนโครงของไฟล์เทสต์ที่ยกมา (ครอบ `#include <Arduino.h>`/`setup()`/`loop()` ด้วย `#ifdef ARDUINO` และเพิ่ม `int main()` สำหรับ native, ลบ include `<TFT_eSPI.h>` ที่ไม่ได้ใช้) ห้ามแก้ assertion หรือค่าที่คาด · เทสต์ที่ยังต้องใช้บอร์ดจริงให้รายงานพร้อมเหตุผล ห้ามลบ
- เทสต์ใหม่: `test_route` (ทุกแถวในตาราง §4 + บรรทัด minute ~6 KB จัดเป็น Feed + บรรทัด `  ping\r` เป็น Ping), `test_menu` (`sysState`: ไม่เคยได้รับ, ขอบเกณฑ์ Lost ของ `feed::linkStatus` ทั้งสองข้าง, กรณี `millis()` วนรอบ · `aiState` ขอบ 179/180 วินาที · `menuHit` ทุกปุ่มทั้งขอบใน/นอก slack, จุด y 114 = None, ⟳ ทั้ง screenW 320)
- คำสั่ง (จำกัด CPU: N = 12 บนเครื่องนี้):
  - `pio run -e cyd2usb -j 12` — ต้องผ่าน ไม่มี warning ใหม่ · รายงาน RAM/Flash %
  - `pio test -e native -j 12`
  - **ห้าม** `pio run -t upload` และ `pio test -e cyd2usb` (flash ลงบอร์ด) จนกว่าผู้ใช้สั่ง

## 10. ส่งมอบ (Writing Owner)

รายการไฟล์ · ผล build (RAM/Flash) · ผลเทสต์ · จุดที่ต้องแก้โค้ดเดิมนอกเหนือการย้าย/namespace พร้อมเหตุผล · สิ่งที่ยังไม่ได้ตรวจ

## 11. คำตัดสินหลัง Test Author (2026-12-05)

- `menu_logic.h` ใช้ชื่อใน global namespace (`Src`, `MenuHit`, `sysState`, `aiState`, `menuHit`)
- `route::Kind route::classify(const char* line, size_t len)` (namespace `route`, `Kind { Empty, Ping, Feed, Ai }`)
- `ping` ตรงตัวพิมพ์เล็กเท่านั้น
- เทสต์ T-MEM ของ `test_feed` ส่วน sprite/heap รันเฉพาะบนบอร์ด (อยู่ใน `#ifdef ARDUINO`) ส่วน parse 6 KB รันบน native
- (หลังรันเทสต์ครั้งแรก) `headerHit()` ของ `lib/aictl` คงพฤติกรรมเดิมทุกจุด (x 0 → `HIT_NONE`) · hit ของปุ่ม Home เป็นฟังก์ชันใหม่ `bool homeHit(int x, int y)` ใน `controls.h` (x 0–27, y ช่วงเดียวกับ hit ของปุ่มอื่น) แล้ว `main.cpp` เช็ก `homeHit` ก่อน `headerHit`
- "JSON ถูกต้อง" ใน §4 = `deserializeJson` ของ ArduinoJson 7 คืน `Ok` (parser เดียวกับที่ใช้ต่อ) — ข้อความต่อท้ายหลัง object และ trailing comma ที่ ArduinoJson ยอมรับ จึงนับว่าถูกต้อง
- (หลังรีวิวโค้ด) `route::classify` หาคีย์ `"k"`/`"v"` ระดับบนสุดด้วยการสแกนเอง (นับความลึก ข้ามข้อความในสตริง) ไม่เก็บค่า · ความถูกต้องของ JSON ตรวจด้วย `deserializeJson` พร้อม filter ว่าง (ไม่เก็บค่าใด heap คงที่) · ข้อจำกัดที่ยอมรับ: ArduinoJson ยอมรับค่าว่างบางแบบใน filter mode (เช่น `{"p":}`) บรรทัดแบบนี้ไปทาง Feed — แอป AIMonitor ส่งเฉพาะ JSON ที่ถูกต้อง
- `sysv::uiBegin()` และ `aiv::uiBegin()` เรียกครั้งเดียวใน `setup()` (ไม่วาด) — ห้ามเรียกซ้ำตอน `goTo` · หน้า AI จอง sprite เฉพาะตอนแสดง และคืนเมื่อออกจากหน้า AI
- (หลังรีวิวรอบแก้) ข้อจำกัดของ filter mode ที่ยอมรับเพิ่ม: บรรทัดที่มีค่าว่าง เช่น `{"v":}` ไปทาง AI แล้วได้ `err json …` (ไม่ใช่ Feed เงียบ) · คีย์ยาวมากทำให้ ArduinoJson จองหน่วยความจำชั่วคราวเท่าความยาวคีย์ (สูงสุดเท่าบรรทัด) แล้วคืนทันที — ยอมรับ เพราะสองแอปต้นทางไม่ส่งรูปแบบนี้
- (ผู้ใช้สั่ง 2026-12-05: "ดึง icon ของแอปทั้งสองตัวมาใช้ครับ ไม่เอารูปเพนกวิ้นกับ claude มาเป็น icon") ปุ่ม System และ AI ในเมนูใช้ icon ของแอป PC: `assets/sysmonitor.ico` (จาก SystemMonitor `SysMonitor.ico`) และ `assets/aimonitor.ico` (จาก AIMonitor `assets/icon.ico`) ขนาด 48×48 RGB565 · สร้าง header ด้วย `tools/gen_icons.py` (Pillow) เป็น `src/app_icons.h` ที่ commit ไว้ — ห้ามแก้ header ด้วยมือ · พิกเซลโปร่งใสผสมกับสีพื้นปุ่มตอนสร้าง · ปุ่มที่ไม่ Live วาด icon จางลง (ผสม 50% กับสีพื้นตอนวาด) · ลบภาพเพนกวินและโลโก้ Claude ออกจากเมนู (โลโก้ Claude ในหน้า AI ไม่เกี่ยว คงไว้)
- (ผู้ใช้สั่ง 2026-12-05: "ชื่อที่ใช้ในหน้า Home ควรใช้ชื่อเต็ม คือ SystemMonitor กับ AIMonitor") ปุ่มในเมนูและบรรทัดสถานะของปุ่ม Center ใช้ชื่อเต็ม `SystemMonitor` / `AIMonitor` · ปุ่ม System/AI วาง icon กลางด้านบนและชื่อกลางใต้ icon (พื้นที่กดเท่าเดิม)
16. (2026-12-06 แทนข้อ 11 ส่วน sprite ของ SYS) ผู้ใช้พบ "Out of memory" ในหน้า SystemMonitor/AIMonitor เมื่อต่อ WiFi (heap free 64684 · max block 51188) เพราะ sprite ของ SYS (~103 KB) จองถาวรตั้งแต่บูต → **SYS จอง sprite เมื่อแสดงหน้า SYS และคืนทั้งหมดเมื่อออกจากหน้า** แบบเดียวกับ AI · `uiBegin()` ไม่จอง sprite แล้ว (ตั้งสถานะเท่านั้น) · ลำดับตอนเปลี่ยนหน้า: คืน sprite ของหน้าเดิมก่อน แล้วจึงจองของหน้าใหม่ · จองไม่ได้ที่ 16-bit → ลด 8-bit (มีอยู่แล้ว) · หน้า Center เช่นกัน: sprite โลโก้จองเมื่อแสดงหน้า Center และคืนเมื่อออก · พิมพ์ `# heap` อีกครั้ง**หลัง**จอง sprite ของหน้าใหม่ · ข้อมูลยังรับตลอดทุกหน้า (state ของ SYS ไม่หายเมื่อคืน sprite) · ตรวจรับบนบอร์ดขณะต่อ WiFi: เข้าออก SYS/AI/Center สลับกัน 10 รอบ ไม่มี MEM/Out of memory และ `# heap free` หลังกลับเมนูไม่ลดลงสะสม
17. (ต่อจากข้อ 16) หน้า Center ใช้ sprite pet ของ SYS (`sysv::uiPetSprite()`) จึงจองเฉพาะ sprite pet (~44 KB) ขณะแสดง Center และคืนเมื่อออก · บรรทัด `# heap` ตอนเข้าหน้า AI ยังไม่รวม sprite ของ AI (AI จองตอน render ครั้งแรก) — ยอมรับ
