# PHASE 11 — ลบหน้าเมนู ใช้หน้า Center เป็นหน้า Home (R-CM-018)

Firmware อย่างเดียว · ต่อจาก Phase 10 (`docs/specs/PHASE10.md`) ซึ่งยังไม่ commit — ทำบน working tree ปัจจุบัน

## 1. ไฟล์

| ไฟล์ | งาน |
|---|---|
| `src/menu_view.h/.cpp` | **ลบทั้งไฟล์** |
| `lib/menu/menu_logic.h/.cpp` | ลบ `MenuHit` และ `menuHit` · คง `Src`, `sysState`, `aiState` ไว้เหมือนเดิม (หน้า Center ใช้) |
| `lib/menu/center_logic.h/.cpp` | ลบ `Page::Menu`, `CenterHit::Home`, `Nav::appBack` §3 |
| `src/main.cpp` | ลบ `Screen::Menu`, `tapMenu`, การวาดเมนู · บูตเข้า Center §2 · Home §3 |
| `src/center_view.cpp` | เอาไอคอน Home ออก §4 |
| `README.md` | ประโยค "Boot opens the home menu…" (บรรทัด 3) เปลี่ยนเป็นบอกว่าบูตเข้าหน้า Center และแตะช่องเพื่อเข้าหน้า SystemMonitor/AIMonitor |
| `test/test_menu/`, `test/test_center/` | §6 |

ห้ามแตะ: เนื้อหาหน้า SYS, AI, WiFi, Diag, Setup (นอกจากปลายทางของปุ่ม Home ใน `main.cpp`) · tools/, installer/ · `docs/` อื่น

## 2. บูต

- เปิดเครื่อง → หน้า Center ทันที (ไม่มีหน้าเมนูให้เห็นแม้แวบเดียว)
- ต้องทำขั้นเข้าหน้า Center ครบเหมือนเข้าผ่าน `goTo(Screen::Center)`: `centerEnter()` (sprite โลโก้) และ `sysv::uiEnterPet()` (sprite pet) และ full redraw · ห้ามพึ่ง `goTo` ที่ return ทันทีเมื่อ `screen == s`
- ลำดับใน `setup()`: ทำหลัง `restoreRotation()`, `restoreViews()`, `sysv::uiBegin()`, `aiv::uiBegin()` และหลังอ่าน `ctheme` (ค่าที่ใช้วาดเฟรมแรกต้องเป็นธีมที่บันทึกไว้)

## 3. การนำทาง

```cpp
enum class Page : uint8_t { Center, System, Ai, Wifi };
struct Nav { Page wifiBack = Page::Center; };
void navEnter(Nav& n, Page from, Page to);
Page navHome(const Nav& n, Page current);
```

- `navEnter`: from == to → ไม่ทำอะไร · to == Wifi → `wifiBack = from` · กรณีอื่นไม่เปลี่ยน `Nav`
- `navHome`: System, Ai, Center → Center · Wifi → `wifiBack`
- `Screen` ใน `main.cpp` = `{ Center, System, Ai, Wifi, Setup }` · `static_assert` ทุกค่า `Center/System/Ai/Wifi` ตรงกับ `Page` (PHASE10 §11.26)
- เข้า/ออก Setup ไม่แตะ `Nav` เหมือนเดิม · ยกเลิก Setup หรือหมดเวลา → Wifi
- ปุ่ม Home บน SYS (y ≤ 24 เหมือนเดิม), AI, WiFi → `navHome(หน้าปัจจุบัน)` · ตัวอย่าง: Center → SYS → ปุ่ม WiFi → Home → SYS → Home → Center

## 4. หน้า Center

- ไม่วาดไอคอน Home · ชื่อ `CenterMonitor` ย้ายไป x 6 (ฟอนต์ Body เดิม)
- `centerHit`: ไม่มี `CenterHit::Home` · ส่วนหัว x 0–27 → None (ช่องปุ่ม Wifi/Theme/Rotate คงเดิมตาม PHASE10 §11.8)
- ปุ่มหมุนจอ ปุ่มธีม ปุ่ม WiFi และการแตะช่อง/pet คงเดิม

## 5. อื่น ๆ

- การกดค้างเพื่อหมุนจอ (long press) คงเดิมทุกหน้า
- ข้อความ log ใน Serial ที่อ้างถึงเมนู (ถ้ามี) ลบหรือแก้ให้ตรง
- flash ที่ลดลงจากการลบเมนูไม่ต้องรายงานเป็นเกณฑ์ แต่ให้รายงานตัวเลข

## 6. เทสต์ (native)

- `test_menu`: ลบเทสต์ของ `menuHit`/`MenuHit` · เทสต์ `sysState`/`aiState` คงเดิม
- `test_center`: ปรับตาม §3, §4 — `Page` ไม่มี Menu · `Nav` มีแค่ `wifiBack` ค่าตั้งต้น Center · `navHome` ทุกหน้า · `navEnter` ทุกคู่ (from, to) รวม self-transition · เส้นทาง Center→System→Wifi→Home→Home = Center, Ai→Wifi→Home = Ai, Center→Wifi→Home = Center · `centerHit` x 0–27 ในส่วนหัว → None ทั้ง W 320 และ 240
- `pio run -e cyd2usb` และ `pio test -e native` ผ่านทั้งหมด

## 7. ไม่รวม

- ไม่เปลี่ยนเนื้อหาหน้า SYS, AI, WiFi, Diag · ไม่มีทางลัดกลับเมนูเดิม · ไม่เปลี่ยนสี/ธีม · ไม่ย้ายปุ่มบนส่วนหัวหน้าอื่น

## 11. การตัดสินของ Coding Owner

1. **Home หน้า WiFi (ผู้ใช้ตัดสิน 2026-12-25):** กลับหน้าที่มา ตาม R-CM-016 (ข้อความเดิมของ R-CM-018 "→ Center เสมอ" ใช้กับ SYS/AI เท่านั้น)
2. `Nav::appBack` ไม่จำเป็นอีก เพราะ SYS/AI กลับ Center เสมอ → ลบ เพื่อไม่ให้มีสถานะที่ไม่มีผล
3. ชื่อหน้า Center ย้ายไปชิดซ้าย (x 6) เพราะไม่มีไอคอน Home แล้ว — ไม่เพิ่มอะไรแทนที่ช่อง Home

### รอบ Inspector ขั้น A (ข้อ 1–11) — มีผลเหนือข้อความด้านบนเมื่อขัดกัน

4. **ไฟล์ที่เหลือใช้ (IA-1, IA-4):** ลบ `src/app_icons.h` ด้วย (ใช้แค่ในหน้าเมนู) · ลบ `#include "controls.h"` ใน `lib/menu/menu_logic.cpp` ถ้าไม่ใช้แล้ว (Test Author ทำแบบเดียวกันใน `test_menu`)
5. **`main.cpp` ที่ต้องแก้ทั้งหมด (IA-2, IA-3):** ลบ `#include "menu_view.h"` · `case CenterHit::Home` ใน `tapCenter` · `tapMenu` และกิ่ง `Screen::Menu` ใน `shortTap` · `renderMenuOrCenter` เหลือแค่ทางของ Center (ลบ static `drawnSys`, `drawnAi`, `drawnClock`; เปลี่ยนชื่อได้) · `goHome` ไม่ทำอะไรเมื่อ `screen == Screen::Setup` (กันไว้ก่อนแม้ปัจจุบันไปไม่ถึง)
6. **ลำดับบูต (IA-5, IA-6, IA-7):** `static Screen screen = Screen::Center;` · ใน `setup()` หลัง `sysv::uiBegin()`, `aiv::uiBegin()` และอ่าน `ctheme` แล้ว เรียก `centerEnter(); sysv::uiEnterPet();` ตรง ๆ (ไม่ผ่าน `goTo`, ไม่ใช้ค่า screen อื่นชั่วคราว) · `redraw = true` · แล้วจึง `printHeap()` · เฟรมแรกวาดใน `loop()` เหมือนเดิม ไม่ต้องเรียก `render()` ใน `setup()`
7. **Requirements (IA-8):** ไฟล์ใน §1 ของ spec นี้คือขอบเขตจริง (`sys/ui.cpp`, `ai/ui.cpp`, `wifi_view.cpp` ไม่ต้องแก้ เพราะ Home ทุกหน้าจัดการใน `main.cpp`) · เกณฑ์ข้อ 4 ของ R-CM-014 ส่วน "Home บนหน้า Center" ถูกแทนที่ด้วย R-CM-018 — Coding Owner บันทึกใน Requirements.md
8. **ขอบเขตเทสต์ (IA-10):** §2, §3 (`static_assert`, การต่อสายใน `main.cpp`) และ §4 อยู่ใน `src/` ทดสอบ native ไม่ได้ — ตรวจด้วย `pio run -e cyd2usb`, รีวิว และบนบอร์ด
9. **`test_center` (IA-11):** `hitName`, oracle ของ `test_hit_full_sweep_w320` (x 0–27, y 0–29 → None), `ALL_PAGES`, `pageName`, `Sim` (เริ่มที่ `Page::Center`) และเทสต์ที่อ้าง `Page::Menu`/`appBack` ต้องปรับหรือลบ · เส้นทางที่ต้องมี: Center→System→Wifi→Home→Home = Center และ Center→Ai→Wifi→Home→Home = Center และ Center→Wifi→Home = Center
