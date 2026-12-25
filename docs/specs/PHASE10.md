# PHASE 10 — หน้า Center: แตะไปหน้าเต็ม · pet ใหญ่ + Alert แบบรายการ · ปุ่ม WiFi ทุกหน้า · ธีม 4 แบบ (R-CM-014, R-CM-015, R-CM-016, R-CM-017)

Firmware อย่างเดียว · จอแนวนอน 320×240 ทิศ 1 และ 3 (พิกัดด้านล่างเป็นพิกัดหลังหมุนแล้ว เหมือนทุกหน้าเดิม)
เผื่อ Phase 11 (R-CM-018 ลบหน้าเมนู) — ตรรกะการนำทาง (§3) ต้องลบหน้าเมนูออกได้โดยแก้ไม่กี่บรรทัด

## 1. ไฟล์

| ไฟล์ | งาน |
|---|---|
| `lib/menu/center_logic.h/.cpp` (ใหม่) | ตรรกะล้วน (ห้าม include Arduino/TFT): การนำทาง §3 · ธีม §6.1 · พื้นที่แตะหน้า Center §2.3 |
| `lib/alert/alert.h/.cpp` | ข้อความสั้น ฝั่ง ความรุนแรง อารมณ์ pet §4 |
| `lib/aictl/controls.h/.cpp` | ช่องปุ่มที่ 4 `wifiBtnX` + `HIT_WIFI` §5.2 |
| `src/center_view.h/.cpp` | เลย์เอาต์ใหม่ §2 · Alert §4.3 · ธีม §6 · ส่วนหัว §5.1 |
| `src/sys/pet_view.h/.cpp`, `src/sys/penguin.h/.cpp` | ตัวเลือกการวาดสำหรับหน้า Center §4.4, §6.3 (หน้า SYS วาดเหมือนเดิมทุก pixel) |
| `src/sys/ui.h/.cpp` | ปุ่ม WiFi + นาฬิกา §5.3 |
| `src/ai/ui.h/.cpp` | ปุ่ม WiFi §5.2 |
| `src/main.cpp` | การนำทาง §3 · แตะ · NVS ธีม §6.1 |
| `src/ui_icons.h/.cpp` | ไอคอนฝั่ง System/AI §4.3 |
| `test/test_center/` (ใหม่) และเทสต์เดิมที่เกี่ยว | §8 |

ห้ามแตะ: `src/menu_view.*`, `src/wifi_view.cpp` (Home ของหน้า WiFi จัดการใน `main.cpp`), `tools/`, `installer/`

## 2. เลย์เอาต์หน้า Center (R-CM-015)

### 2.1 พิกัด (แทน §11 ข้อ 1 ของ PHASE2A)

| ส่วน | x | y | w | h |
|---|---|---|---|---|
| ส่วนหัว | 0 | 0 | 320 | 28 (เส้นคั่นที่ y 28) |
| pet | 2 | 31 | 128 | 112 |
| กล่อง Alert | 2 | 145 | 128 | 94 (ถึง y 238) |
| ช่อง System (หัว + 4 แถว) | 134 | 31 | 184 (ขอบขวา 317 รวม) | ถึง y 122 |
| ช่อง AI (หัว + 3 แถว) | 134 | 125 | 184 | ถึง y 238 |

- pet ย่อจากภาพ 160×140 เป็น 128×112 (อัตรา 0.8 ทั้งสองแกน) ใช้ nearest-neighbour แบบเดิมได้
- ช่องขวาแคบลง 24 px: จัดตำแหน่งภายใน (ป้าย ตัวเลข แถบ % โลโก้ ชื่อ service) ใหม่ให้พอดีความกว้าง 183 · ชื่อ service ตัดด้วย `fitTo` แบบเดิม · ตัวเลขห้ามถูกตัด

### 2.2 ข้อห้าม

- ไม่มีข้อความ/แถบล้นกรอบของช่องตัวเอง หรือทับเส้นกรอบ ทั้งชุด mock `fixed`, `nulls`, 6 service
- วาดแบบเดิม: เฉพาะช่องที่ค่าเปลี่ยน (hash ต่อช่อง) ไม่ล้างทั้งจอยกเว้น full redraw (เข้าหน้า หมุนจอ เปลี่ยนธีม)

### 2.3 พื้นที่แตะ (R-CM-014) — `centerHit(x, y, screenW)` ใน `center_logic`

ค่าคืน `enum class CenterHit { None, Home, Theme, Wifi, Rotate, Pet, System, Ai }` ตรวจตามลำดับ:

1. y ≤ `HEADER_H + BTN_HIT_BELOW` (29): `homeHit` → Home · ช่องปุ่ม §5.1 → Rotate / Theme / Wifi (ขอบเขตเหมือน `headerHit`: rotate ขยายขวา `BTN_HIT_SLACK`, แบ่งครึ่งช่องว่าง `BTN_GAP/2`, ปุ่มซ้ายสุดขยายซ้าย `BTN_HIT_SLACK`) · นอกนั้น None
2. pet: x 2–129, y 31–142 → Pet
3. ช่อง System: x 134–317, y 30–123 → System
4. ช่อง AI: x 134–317, y 124–239 → Ai
5. นอกนั้น (กล่อง Alert, ร่อง x 130–133) → None

## 3. การนำทาง (R-CM-014, R-CM-016) — `center_logic`

```cpp
enum class Page : uint8_t { Menu, Center, System, Ai, Wifi };
struct Nav { Page appBack = Page::Menu; Page wifiBack = Page::Menu; };
void navEnter(Nav& n, Page from, Page to);  // บันทึกหน้าที่มา ก่อนเปลี่ยนหน้า
Page navHome(const Nav& n, Page current);   // ปลายทางของปุ่ม Home บน current
```

- `navEnter`: to = System หรือ Ai และ from ≠ Wifi → `appBack = (from == Center) ? Center : Menu` · from = Wifi (กลับจาก WiFi) → `appBack` คงเดิม · to = Wifi → `wifiBack = from` (from = Wifi → คงเดิม)
- `navHome`: System/Ai → `appBack` · Wifi → `wifiBack` · Center → Menu · Menu → Menu
- เข้าหน้าทุกครั้งผ่าน `navEnter` (รวมแตะเมนู แตะ Center ปุ่ม WiFi และ Home) · Setup (portal) ไม่อยู่ใน `Page`: เข้า/ออก Setup ไม่แตะ `Nav` · ยกเลิก Setup → Wifi เหมือนเดิม
- Home บนหน้า WiFi → `navHome(Wifi)` แล้วเรียก `navEnter(Wifi, ปลายทาง)` · เมื่อปลายทางเป็น System/Ai ที่เปิดมาจาก Center ก่อนไป WiFi กด Home อีกครั้งต้องกลับ Center
- Phase 11 จะลบ `Page::Menu`: ค่าตั้งต้นทุกตัวและ "Center → Menu" ต้องรวมอยู่ใน `center_logic` ที่เดียว

## 4. Alert และอารมณ์ pet (R-CM-015) — `lib/alert`

### 4.1 ข้อความสั้น

เพิ่ม `char brief[BRIEF_LEN]` ใน `Item` (`BRIEF_LEN = 16`) เติมใน `collect` พร้อม `text` (`text` เดิมไม่เปลี่ยน):

| Kind | brief |
|---|---|
| SysLost | `System lost` |
| AiLost | `AI lost` |
| Meltdown, Hot | `CPU 92C` / `GPU 92C` (ตัวที่เลือกตามตรรกะเดิม) |
| HighLoad | `CPU 85%` / `GPU 85%` |
| QuotaCritical, QuotaHigh | ชื่อ service ตัดเหลือ 8 ตัวอักษร + ` ` + % เดิม (`--` ถ้าไม่มี) เช่น `Claude 96%` |

### 4.2 ฝั่งและความรุนแรง

- `bool fromSystem(Kind)`: SysLost, Meltdown, Hot, HighLoad → true · อื่น false
- `bool isRed(Kind)`: Meltdown, QuotaCritical → true (ตรงกับ `ledFor`) · อื่น = เหลือง
- `bool moodFor(const Item* items, uint8_t n, pet::Mood& out)`: n = 0 หรือ nullptr → false · มี Meltdown/QuotaCritical → Meltdown · ไม่มีแต่มี Hot/HighLoad/QuotaHigh → Grinding · ไม่มีแต่มี SysLost/AiLost → Waiting · คืน true เมื่อกำหนด `out`
- `collect`, `ledFor`, ลำดับ และเกณฑ์ ห้ามเปลี่ยน

### 4.3 การวาดกล่อง Alert

- หัวกล่อง: คำ `Alert` สีตาม LED แบบเดิม (ปรับสีตามธีม §6.2) · ไม่มีตัวนับ `1/3` และไม่สลับเรื่องตามเวลา
- เนื้อหา 4 บรรทัด สูงบรรทัดละ 16 px: ≤ 4 เรื่อง → บรรทัดละเรื่องตามลำดับ `collect` · ≥ 5 เรื่อง → 3 เรื่องแรก + บรรทัดที่ 4 `+N more` (N = จำนวนที่เหลือ) สีข้อความรอง
- แต่ละบรรทัด: ไอคอน 10×10 ที่ซ้าย (System = จอมอนิเตอร์เล็ก, AI = ดาวสี่แฉก) สีแดงถ้า `isRed` ไม่งั้นเหลือง (สีตามธีม §6.2) · เว้น 4 px · `brief` ฟอนต์ Body ตัดด้วย `fitTo` ให้ไม่ล้นกรอบ
- ไอคอนเพิ่มใน `src/ui_icons` แบบขอบเรียบเหมือนไอคอนเดิม (R-CM-011): `uiSysGlyph(gfx, x, y, color, bg)`, `uiAiGlyph(gfx, x, y, color, bg)`
- ไม่มีเรื่องเตือน → ข้อความของ pet (`petHud().message`, ว่างใช้ `All quiet`) ตัดคำแบบเดิม สูงสุด 4 บรรทัด

### 4.4 อารมณ์ pet บนหน้า Center

- `sysv::petViewDraw` เพิ่ม overload `petViewDraw(TFT_eSprite& s, uint32_t nowMs, const PetDrawOpts& o)`; `struct PetDrawOpts { bool overrideMood; pet::Mood mood; bool light; };` · overload เดิมเท่ากับ `{false, -, false}`
- หน้า Center ส่ง `overrideMood = moodFor(...)` และ `mood` ที่ได้ · override มีผลเฉพาะหน้าตาที่วาด: `Engine` (AURA, ข้อความ, hysteresis) ไม่รู้เรื่อง override

## 5. ส่วนหัวและปุ่ม WiFi (R-CM-016, R-CM-017)

ไอคอนทุกตัวใช้ `uiHeaderButton` + `uiWifiIcon` / `uiRotateIcon` แบบหน้าเมนู · แตะปุ่ม WiFi → `navEnter(หน้าปัจจุบัน, Wifi)` แล้วเข้าหน้า WiFi

### 5.1 หน้า Center

- จากซ้าย: Home (x 0–27) · `CenterMonitor` ฟอนต์ Body ที่ x 30 · ปุ่ม WiFi ที่ `pauseBtnX(W)` · ปุ่มธีม ที่ `themeBtnX(W)` (ไอคอนแบบปุ่มธีมหน้า AI) · ปุ่มหมุนจอ ที่ `rotateBtnX(W)` · นาฬิกา Body ชิดขวา W − 6 (เหมือนเดิม)
- สีส่วนหัวตามช่องขวา (§6.2)

### 5.2 หน้า AI

- `controls`: `int wifiBtnX(int screenW) = pauseBtnX(screenW) - BTN_GAP - BTN_W` · `HeaderHit` เพิ่ม `HIT_WIFI` (ต่อท้าย enum ไม่เปลี่ยนค่าเดิม) · `headerHit`: ช่อง wifi = `[wifiBtnX - BTN_HIT_SLACK, pauseBtnX - BTN_GAP/2)` และช่อง pause แคบลงเป็น `[pauseBtnX - BTN_GAP/2, themeBtnX - BTN_GAP/2)` · ช่อง rotate/theme เดิมไม่เปลี่ยน
- หน้า AI วาดปุ่ม WiFi ที่ `wifiBtnX(W)` สี `cc.hdrTrack` / `cc.hdrInk2` แบบปุ่มอื่นในส่วนหัว (ตามธีม AI) · ชื่อหมวดตัดให้จบก่อน `wifiBtnX − 4` · `tapAi`: `HIT_WIFI` → WiFi
- หน้า WiFi และหน้า Center ที่ใช้ `headerHit` เดิมต้องทำงานเหมือนเดิม (WiFi page ดูเฉพาะ `HIT_ROTATE`)

### 5.3 หน้า SYS

- นาฬิกา: `HH:MM` ฟอนต์ Body ชิดขวาที่ x 314 กึ่งกลางส่วนหัว (y 12) สี `C_INK` · ไม่มีวินาที · ไม่มีนาฬิกา → `--:--`
- ปุ่ม WiFi: x 238, y 2, 28×20 (ขนาดเดียวกับปุ่มหมุนจอของหน้า SYS) สี `C_TRACK` / `C_YELLOW` แบบปุ่มหมุนจอ
- พื้นที่แตะ: rotate x 184–232 (เดิม 184–231) · WiFi x 233–271 · y 0–23 · `sysv::uiHitWifiButton(x, y)`
- AURA และส่วนอื่นของส่วนหัวไม่เปลี่ยน

## 6. ธีมหน้า Center (R-CM-017)

### 6.1 สถานะ

- `center_logic`: `uint8_t centerThemeNext(uint8_t t)` 0→1→2→3→0 · `uint8_t centerThemeSanitize(uint8_t stored)` ค่า > 3 → 0 · `bool centerLeftLight(uint8_t t)` = t ∈ {0, 2} · `bool centerRightLight(uint8_t t)` = t ∈ {1, 2}
- NVS: namespace `centermon` (prefs เดิม) key `ctheme` (uchar) · ไม่มีค่า → 0 · อ่านตอนบูต บันทึกทุกครั้งที่กดปุ่ม · แยกจากธีม AI (`aimonitor`/`light`)
- กดปุ่มธีม → full redraw หน้า Center

### 6.2 สี

| บทบาท | มืด (ค่าเดิม) | สว่าง |
|---|---|---|
| พื้น | `TFT_BLACK` | `0xFFFF` ขาว |
| ตัวหนังสือหลัก | `TFT_WHITE` | rgb `0x0d0d0d` |
| ตัวหนังสือรอง / กรอบ | `TFT_LIGHTGREY` / `TFT_DARKGREY` | rgb `0x6b6a65` / rgb `0xb5b3ab` |
| ราง (track) แถบ/ปุ่ม | `0x2104` / `0x298A` | rgb `0xd6d5cf` |
| เขียว / เหลือง / แดง | `TFT_GREEN` / `TFT_YELLOW` / `TFT_RED` | rgb `0x1f8a3b` / rgb `0xb36b00` / rgb `0xc62828` |

- ช่องซ้าย (pet + Alert) ใช้ชุดตาม `centerLeftLight` · ช่อง System, ช่อง AI และส่วนหัว ใช้ชุดตาม `centerRightLight`
- สีระดับโควตา/โหลดเดิมแมปเข้าชุดตามตาราง (ความหมายเดิม) · โลโก้ service บนพื้นสว่างต้องมองเห็นได้ (ถ้าโลโก้มีพื้นมืดให้วางบนพื้นของช่อง)

### 6.3 pet บนพื้นขาว

- `PetDrawOpts.light = true` → `drawPenguin` ใช้พื้น `0xFFFF` แทน `C_PANEL` และตัวหนังสือ/ป้ายในภาพ pet (rank, คำอารมณ์ ฯลฯ) ใช้สีเข้มตาม §6.2 · ตัว pet (navy, หน้าขาว, เส้นขอบ `C_OUTLINE`) คงเดิม เส้นขอบเข้มทำให้หน้าขาวไม่กลืนพื้น
- `light = false` → ผลลัพธ์ทุก pixel เท่าเดิม (หน้า SYS)

## 7. หน่วยความจำและความเร็ว

- ไม่จอง sprite ใหม่ขนาดใหญ่ · แถวพิกเซลชั่วคราวของ pet ≤ 128 px · heap ตอนเปิดหน้า Center ขณะต่อ WiFi ต้องไม่ต่ำกว่าเดิมเกิน 2 KB (`printHeap`)
- รอบวาด pet ยังเป็น 66 ms และไม่กระพริบ

## 8. เทสต์ (native, `pio test -e native`)

- `test_center` (ใหม่): `centerHit` ทุกขอบเขต §2.3 (ขอบ ร่อง ส่วนหัว) · `navEnter`/`navHome` ทุกเส้นทาง §3 รวม Center→System→Wifi→Home→Home · `centerThemeNext/Sanitize/LeftLight/RightLight` §6.1
- `test_alert`: `brief` ทุก Kind และการตัดชื่อ 8 ตัว · `fromSystem`, `isRed` · `moodFor` ทุกลำดับความสำคัญ · `collect`/`ledFor` เดิมผ่านเหมือนเดิม
- `test_controls`: `wifiBtnX`, `HIT_WIFI` และขอบใหม่ของ pause · ค่า rotate/theme เดิม
- เทสต์เดิมทั้งหมดต้องผ่าน · `pio run -e cyd2usb` ผ่าน

## 9. ไม่รวม

- ลบหน้าเมนู (Phase 11) · เปลี่ยนเกณฑ์/ลำดับ/LED ของ alert · ธีมหน้าอื่น · วาด pet ใหม่ · แสดงสถานะสัญญาณ WiFi · แตะแถว service รายตัว · swipe

## 11. การตัดสินของ Coding Owner

1. ปุ่มหน้า Center วางช่องเดียวกับหน้า AI (ธีมที่ `themeBtnX`) เพื่อให้ปุ่มธีมอยู่ตำแหน่งเดียวกันสองหน้า · WiFi ที่ช่องถัดไป
2. หน้า AI มีปุ่มครบ 3 ช่องแล้ว จึงเพิ่มช่องที่ 4 แทนการย้ายปุ่มเดิม (ผู้ใช้คุ้นตำแหน่งเดิม)
3. หน้า SYS ไม่ย้ายปุ่มหมุนจอ · นาฬิกาเล็กลงทำให้มีที่ให้ปุ่ม WiFi
4. อารมณ์ pet override เฉพาะที่วาด เพื่อไม่ให้ AURA เปลี่ยนจากเรื่องฝั่ง AI

### รอบ Inspector ขั้น A (ข้อ 1–12) — คำตัดสินเหล่านี้มีผลเหนือข้อความด้านบนเมื่อขัดกัน

5. **API ของ `center_logic.h` (IA-12.1):** global namespace เหมือน `menu_logic.h` · `enum class CenterHit : uint8_t` · `enum class Page : uint8_t` · `CenterHit centerHit(int x, int y, int screenW)` · `void navEnter(Nav&, Page from, Page to)` · `Page navHome(const Nav&, Page current)` · ฟังก์ชันธีมรับ/คืน `uint8_t`
6. **ธีมนอกช่วง (IA-12.2):** ทุกฟังก์ชันธีม sanitize ก่อน: `centerThemeNext(t) = (centerThemeSanitize(t) + 1) % 4` (ดังนั้น `next(4) = 1`) · `centerLeftLight(t)`/`centerRightLight(t)` ใช้ค่า sanitize (ดังนั้น `LeftLight(4) = true`, `RightLight(4) = false`)
7. **alert (IA-12.3, IA-6a):** `namespace alert { constexpr uint8_t BRIEF_LEN = 16; }` · `moodFor` คืน false → ไม่แตะ `out` · ชื่อ service ใน `brief` ตัด 8 ตัวอักษร (byte) · ตอนวาด ถ้า `brief` กว้างเกินช่อง ให้ตัดชื่อ (ส่วนก่อนช่องว่างตัวสุดท้าย) ทีละตัวอักษร โดยคง ` <ตัวเลข>%`/`C` ท้ายไว้เสมอ · `System lost`/`AI lost` ใช้ `fitTo` ธรรมดา
8. **พื้นที่แตะส่วนหัวหน้า Center (IA-1, IA-5a):** `centerHit` คำนวณ 3 ปุ่มของตัวเอง ไม่เรียก `headerHit`: ต้องมี `0 ≤ y ≤ 29` ก่อน · Rotate `[rotateBtnX − BTN_GAP/2, rotateBtnX + BTN_W + BTN_HIT_SLACK]` · Theme `[themeBtnX − BTN_GAP/2, rotateBtnX − BTN_GAP/2)` · Wifi `[pauseBtnX − BTN_HIT_SLACK, themeBtnX − BTN_GAP/2)` · ที่ W = 320: Wifi 166–206, Theme 207–240, Rotate 241–282 · Home x 0–27 · y < 0 หรือ x นอกจอ → None
9. **ขอบขวาช่องขวา (IA-3):** x 134–317 รวมขอบ = กว้าง 184 px (แก้ §2.1 "183" เป็น 184) · พื้นที่แตะ §2.3 ตามนี้
10. **เลย์เอาต์ภายในช่องขวา (IA-4):** ช่อง System: ป้าย (CPU/GPU/RAM/VRAM) ที่ x 136 · ค่าต่าง ๆ ชิดขวาก่อนแถบ · แถบกว้าง 74 px ชิดขวาที่ x 315 · ช่อง AI: โลโก้ + ชื่อที่ x 136 · แถบ S และ W กว้างอันละ 44 px · ข้อความ % ชิดขวาท้ายแถบแต่ละอัน · `100%` ต้องไม่ชนแถบถัดไปหรือขอบขวา · ตัวเลขห้ามตัด ชื่อ service ตัดได้
11. **แตะ pet (IA-5b):** `CenterHit::Pet` → `sysv::petViewTap()` เหมือนเดิม
12. **กล่อง Alert (IA-6b, IA-6c, IA-7):** ไอคอนวางที่ x 6 (มุมซ้ายบน) · ข้อความที่ x 20 · `+N more` เริ่มที่ x 20 เช่นกัน · `uiSysGlyph`/`uiAiGlyph(gfx, cx, cy, color, bg)` ใช้ **จุดกึ่งกลาง** ของกล่อง 10×10 เหมือนไอคอนเดิม · คำ `Alert` เมื่อ `Led::Off` = ตัวหนังสือรองของชุดสีช่องซ้าย (มืด `TFT_DARKGREY` เดิม, สว่าง `0x6b6a65`)
13. **สีที่ขาด (IA-8):**
    - ระดับโควตา 4 ระดับ: มืดใช้ `aiv::severityColor` เดิม · สว่าง: Normal `0x1f8a3b`, High `0xb36b00`, Very high `0xc2571f`, Critical `0xc62828` (rgb)
    - หัวช่อง `SystemMonitor`/`AIMonitor`: มืด `TFT_CYAN` เดิม · สว่าง rgb `0x00708a`
    - ปุ่มส่วนหัวสว่าง: ราง `0xd6d5cf`, ไอคอน + Home `0x0d0d0d`, กรอบ `0xb5b3ab` · เส้นคั่นใต้ส่วนหัว = สีกรอบของชุด
    - โลโก้ที่ dim: ผสม 50 % กับสีพื้นของช่อง (ไม่ใช่ไปทางดำ)
    - เส้นแบ่งพื้น: ช่องซ้ายเติม x 0–131, ขวาเติม x 132–319 ตั้งแต่ y 29 ถึง 239 · ส่วนหัว y 0–28 สีชุดขวา
14. **pet สว่าง (IA-9):** `light = true` ใน `drawPenguin`: ทุกจุดที่ใช้ `C_PANEL` เป็นพื้น → `0xFFFF` · คำอารมณ์ + "z" → `0x6b6a65` · แถบอารมณ์, กรอบ/ตัวอักษร rank, วงออร่า Vibing ที่ใช้ `C_YELLOW` → `0xb36b00` · delta `+`/`-` → `0x1f8a3b`/`0xc62828` · สีอื่น (ตัว pet, หน้า, ปาก, เส้นขอบ, สีอารมณ์อื่น) คงเดิม · ใช้ได้ทั้ง sprite 16-bit และ 8-bit (ใช้ API วาดปกติ ไม่เขียน buffer ตรง) · `pet_view.h` include `pet.h`
15. **self-transition (IA-10):** `navEnter(n, a, a)` ไม่ทำอะไร · ออกจาก Setup (Cancel และ timeout) ไม่เรียก `navEnter` (Setup ไม่อยู่ใน `Nav`; `wifiBack` คงเดิม)
16. **หน้า Diag (IA-11):** Diag ใช้ส่วนหัวเดียวกับ SYS แต่ R-CM-016 ระบุ "ไม่ใส่ในหน้า Diag" → ขณะ `uiIsDiag()` ไม่วาดปุ่ม WiFi (ช่องนั้นเป็นพื้นส่วนหัว) และแตะไม่มีผล · ออกจาก Diag → ปุ่มกลับมา (header redraw)
17. **ส่วนหัวหน้า AI (IA-2):** สถานะ (`waiting`, `no update…`, `stale…`) และจุดหน้า ใช้ขอบขวา `wifiBtnX(W) − 4` แทน `pauseBtnX` · `room < 12` → ไม่วาดสถานะ/จุด (ห้ามเรียก `fitText` เมื่อ `room ≤ 0`) · ชื่อหมวด: Title ถ้าจบก่อน `wifiBtnX − 4` ไม่งั้น Body ไม่งั้นตัดด้วย `fitText`
18. **เทสต์ (IA-12.4):** `test_controls` ที่ assert ขอบ pause เดิม (166 / 86) ต้องอัปเดตเป็นขอบใหม่ §5.2 (pause เริ่มที่ `pauseBtnX − BTN_GAP/2` = 173 ที่ W 320) · `sysv::uiHitWifiButton`/`uiHitRotateButton` อยู่ใน `src/` ทดสอบ native ไม่ได้ — ค่าคงที่ §5.3 ตรวจด้วยการรีวิว

### รอบ Inspector ขั้น A รอบ 2

19. **จุดหน้า AI (IA2-1):** `right = wifiBtnX(W) − 4; room = right − titleRight; mid = (titleRight + right) / 2` (ลบ 4 ครั้งเดียว) · จุดหน้าวาดเมื่อ `room ≥ 8 × pageCount` เท่านั้น · ข้อความสถานะวาดเมื่อ `room ≥ 12` · ทั้งสองต้องอยู่ใน `[titleRight, right]`
20. **ชนิดค่าคืน (IA2-2):** `centerThemeNext`, `centerThemeSanitize` คืน `uint8_t` · `centerLeftLight`, `centerRightLight` คืน `bool` · ทุกตัวรับ `uint8_t`

### รอบรีวิว (Reviewer1, Reviewer2, Inspector ขั้น B)

21. **โลโก้ที่ dim (R2-1):** pixel ที่เท่ากับสีพื้นของช่องอยู่แล้วต้องคงเดิม (ไม่ให้ `0xFFFF` กลายเป็น `0xF7DE`) · pixel อื่นผสม 50 % กับสีพื้นตามข้อ 13
22. **วงออร่า Vibing บนพื้นขาว (R2-2):** จุดคี่ใช้ `dimHalf(0xb36b00)` (คู่กับจุดคู่ `0xb36b00`) แทนการคงสีเหลืองเดิม · `light = false` คงเดิม
23. **ส่วนหัวหน้า AI (R1-F1):** แก้ข้อ 17: ชื่อหมวดใช้ Title ก็ต่อเมื่อหลังวาดด้วย Title แล้ว ข้อความสถานะที่ต้องแสดง (เต็มคำ ฟอนต์ Small ขึ้นไป) และจุดหน้า (`8 × pageCount`) ยังพอดีใน `room` · ไม่พอ → ชื่อหมวดใช้ Body · ยังไม่พอ → `fitText` ข้อความสถานะ/ซ่อนจุดตามข้อ 19
24. **ค่า RAM/VRAM (R1-F2):** ขอบขวาของคอลัมน์ค่าในช่อง System ขยับจาก 237 เป็น 239 (ช่องว่างถึงแถบที่ 242 = 3 px) เพื่อไม่ให้ทศนิยมหายเป็นพัก ๆ
25. **เทสต์ (IB-1):** เพิ่มกรณี `centerHit(240, 60, 240)` และ `centerHit(240, 200, 240)` → None (x นอกจอในแถบเนื้อหา ตามข้อ 8)
26. **Phase 11 (R1-N1, บันทึกไว้ล่วงหน้า):** ตอนบูตเข้าหน้า Center ต้องเรียก `centerEnter()` และ `sysv::uiEnterPet()` · `static_assert` ให้ครอบลำดับ `Screen`↔`Page` ทุกค่า
