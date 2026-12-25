# Phase 12 — ปุ่มส่วนหัวชุดเดียว · ธีมหน้า SYS · บรรทัดวันที่ด้านล่าง

Requirements: R-CM-019, R-CM-020, R-CM-021 (`Requirements.md`) · ต่อจาก commit `0dbfcbf` (Phase 10–11)
บทบาท: Coding Owner เขียน spec นี้ · Writing Owner 3 แก้ production · Test Author แก้ `test/` · §11 เป็นคำตัดสินที่มีผลเหนือข้อความด้านบนเมื่อขัดกัน

พิกัดทั้งหมดเป็นจอแนวนอน W×H = 320×240 เว้นแต่เขียนว่าใช้ `screenW`

## 1. ไฟล์ที่แตะ

| ไฟล์ | ทำอะไร |
|---|---|
| `lib/aictl/controls.h/.cpp` | ตรรกะปุ่มส่วนหัวชุดใหม่ (§2) และค่าของบรรทัดล่าง (§4.1) · ลบ `HeaderHit`, `headerHit`, `homeHit`, `themeBtnX`, `pauseBtnX`, `wifiBtnX` |
| `lib/menu/center_logic.cpp` | `centerHit` ใช้ §2 กับส่วนหัว และตัดที่ y 225 (§4.3) |
| `lib/wifictl/wifictl.cpp` | `pageHit` / `setupHit` ย้ายแนว y (§4.5) |
| `src/ui_icons.h/.cpp` | `uiHomeIcon` แบบใหม่ (§3) · `uiFooterDate` (§4.1) |
| `src/center_view.*` | ส่วนหัวตาม §2 · เลย์เอาต์หดขึ้น + บรรทัดวันที่ (§4.3) |
| `src/ai/ui.*` | ส่วนหัวตาม §2 · พื้นที่เนื้อหาหด + บรรทัดวันที่ (§4.4) |
| `src/wifi_view.*` | ส่วนหัวตาม §2 · ปุ่มเลื่อนขึ้น + บรรทัดวันที่ (§4.5) |
| `src/sys/ui.*`, `src/sys/diag_view.*` | ส่วนหัว 28 px ตาม §2/§5 · ธีม (§6) · footer (§4.2) |
| `src/sys/pet_view.*`, `src/sys/penguin.*` | ส่ง `light` ให้ pet ตามธีม SYS (§6) — ใช้ `PetDrawOpts` ของ Phase 10 ไม่เพิ่มสีใหม่ใน penguin |
| `src/main.cpp` | การแตะตาม §2 · วันที่ส่งให้ทุกหน้า (§4.1) · อ่าน/บันทึกธีม SYS (§6) |

ไม่แตะ: `tools/`, ไฟล์ bridge, `installer/`, ฟอนต์

## 2. ปุ่มส่วนหัว (R-CM-019)

### 2.1 ตรรกะใน `controls.h` (ทดสอบ native ได้)

```cpp
// ลำดับค่าใน enum = ลำดับซ้าย→ขวาบนจอ (R-CM-019)
enum class HdrBtn : uint8_t { None, Home, Wifi, Pause, Theme, Rotate };
constexpr int BTN_STEP = BTN_W + BTN_GAP;  // 34

// btns เรียงซ้าย→ขวา n ตัว · ปุ่มขวาสุดอยู่ที่ rotateBtnX(screenW) · ตัวถัดไปทางซ้ายห่าง BTN_STEP
int hdrBtnX(int screenW, int n, int i);    // = rotateBtnX(screenW) - (n - 1 - i) * BTN_STEP

// true เมื่อ n ≥ 1, ไม่มี None และค่าเพิ่มขึ้นอย่างเคร่งครัด (Home < Wifi < Pause < Theme < Rotate)
bool hdrOrderValid(const HdrBtn* btns, int n);

HdrBtn hdrHit(int x, int y, int screenW, const HdrBtn* btns, int n);
```

`hdrHit` (g = `BTN_GAP / 2` = 3, s = `BTN_HIT_SLACK` = 10, xi = `hdrBtnX(screenW, n, i)`):
- y < 0 หรือ y > `HEADER_H + BTN_HIT_BELOW` (29) หรือ `!hdrOrderValid` → `None`
- ปุ่มขวาสุด i = n−1: ขอบขวา `x_{n-1} + BTN_W + s`
- ปุ่มซ้ายสุด i = 0: ขอบซ้าย `x_0 − s`
- ขอบซ้ายของปุ่มอื่น = `xi − g` · ขอบขวาของปุ่ม i < n−1 = `x_{i+1} − g − 1` (ช่วงไม่ทับกัน ไม่มีช่องว่าง)
- n = 1: ช่วงเดียว `[x_0 − s, x_0 + BTN_W + s]`
- นอกทุกช่วง → `None`

(กฎนี้ให้ค่าเดียวกับ `headerHit` เดิมของหน้า AI และ `centerHit` เดิมของหน้า Center ที่ W 320: Center Wifi 166–206 · Theme 207–240 · Rotate 241–282)

### 2.2 รายการปุ่มของแต่ละหน้า (ค่าคงที่ใน `src/` ต้องผ่าน `hdrOrderValid`)

| หน้า | btns | x ที่ W 320 |
|---|---|---|
| Center | Wifi, Theme, Rotate | 176, 210, 244 |
| SYS | Home, Wifi, Theme, Rotate | 142, 176, 210, 244 |
| Diag | Home, Theme, Rotate | 176, 210, 244 |
| AI | Home, Wifi, Pause, Theme, Rotate | 108, 142, 176, 210, 244 |
| WiFi | Home, Rotate | 210, 244 |
| Setup | (ไม่มีปุ่ม — คงเดิม) | — |

- ทุกปุ่มวาดที่ y `BTN_Y` (3) ขนาด `BTN_W × BTN_H` (28×22) ด้วยฟังก์ชันกรอบปุ่มและสีเดียวกับปุ่มอื่นในหน้านั้น ไอคอนกึ่งกลางปุ่ม `(x + BTN_W/2, HEADER_H/2)`
- การแตะ: `main.cpp` เรียก `hdrHit` ด้วยรายการของหน้าปัจจุบัน แล้วสั่งตามปุ่ม (Home → `goHome`, Wifi → `goTo(Wifi)`, Pause/Theme/Rotate เหมือนเดิม) · ลบการเช็ก `homeHit` และ `y <= 24` เดิม
- ชื่อหน้าฝั่งซ้ายเริ่มที่ x 6 (Center "CenterMonitor" อยู่แล้ว · AI title · WiFi "WiFi") และต้องจบก่อน `xปุ่มซ้ายสุด − 4`
- หน้า AI: กฎ title Title→Body→ตัดท้าย (Phase 10 decision 23) ใช้ right = `hdrBtnX(W,5,0) − 4` (104) และจุดเริ่ม 6

## 3. ไอคอน Home (R-CM-019)

`void uiHomeIcon(TFT_eSPI& gfx, int32_t cx, int32_t cy, uint16_t color, uint16_t bg);` — ลายเซ็นเดียวกับ `uiWifiIcon`
- รูปบ้าน: หลังคาสามเหลี่ยม + ตัวบ้าน + ประตู อยู่ในกรอบ 16 กว้าง × 14 สูง กึ่งกลางที่ (cx, cy)
- เส้นหนา 2 px ใช้เฉพาะ primitive ลบรอยหยัก (`drawWideLine`, `drawSmoothArc`, `fillSmoothRoundRect`, `drawSpot`) แบบเดียวกับไอคอน R-CM-011 · ไม่ใช้ `drawRect`/`drawLine`
- น้ำหนักเส้นใกล้กับไอคอน WiFi/Rotate ในปุ่มเดียวกัน

## 4. บรรทัดวันที่ด้านล่าง (R-CM-021)

### 4.1 ส่วนกลาง

- `controls.h`: `constexpr int FOOT_H = 14;` และ `int footY(int screenH);` (= screenH − FOOT_H → 226)
- `ui_icons`: `void uiFooterDate(TFT_eSPI& gfx, int32_t y, const char* date, uint16_t ink, uint16_t bg);` เติมพื้น `bg` แถบ 0..width−1 × y..y+FOOT_H−1 แล้ววาด `date` TL ที่ (4, y+3) ฟอนต์ `Face::Small` สี `ink` (ตรงกับ footer SYS เดิม)
- วันที่: `feed::fmtDate` ของเวลาท้องถิ่น · แหล่งเวลาเหมือน `clockText()` ใน `main.cpp` (นาฬิกา SYS ก่อน ถ้าไม่มีใช้ snapshot AI + `tzMin`) · ไม่มีทั้งคู่ → `"--- -- --- ----"`
- `main.cpp` สร้างสตริงวันที่หนึ่งครั้งต่อ render แล้วส่งให้หน้า Center / AI / WiFi / Setup · แต่ละหน้าเก็บสตริงที่วาดล่าสุด วาดใหม่เมื่อสตริงเปลี่ยนหรือเมื่อวาดเต็มหน้า (ข้ามเที่ยงคืนแล้วเปลี่ยนเอง)
- สี ink = สีจาง (muted) ของธีมหน้านั้น · bg = พื้นของหน้านั้น

### 4.2 หน้า SYS / Diag

- footer เดิม `A_FOOT {0,226,320,14}` คงที่ · วันที่ TL ที่ (4, 3) ใน sprite · `"FAN … UP …"` TR ที่ (316, 3)
- ถ้าวันที่ + ช่องว่าง 8 px + ข้อความขวา กว้างเกิน 312: ตัดส่วน `UP …` ออกก่อน ถ้ายังเกิน ตัดส่วน `FAN …` (วันที่ไม่ถูกตัด)
- แตะ footer ยังสลับ Diag เหมือนเดิม

### 4.3 หน้า Center

- ทุกอย่างอยู่ใน y ≤ 225 · บรรทัดวันที่ y 226–239 เต็มความกว้าง สีจากชุดสีฝั่งขวา (`rp`) แบบเดียวกับส่วนหัว
- กล่อง Alert: `AL_H` 94 → 80 (y 145–224) · ยังแสดงได้ 4 รายการ: `AL_LINE_H` 16 → 13, `AL_BODY_Y` 170 → 168 (บรรทัดสุดท้ายจบ ≤ 221) · กฎ `+N more` เดิม
- ช่อง AI: `AI_ROW_H` 33 → 29 (แถว 137–223) · ปรับตำแหน่ง y ภายในแถวให้อยู่ในแถวได้ ไม่ตัดตัวหนังสือ
- เส้นแบ่ง/พื้นช่องซ้ายขวาจบที่ y 225
- `centerHit`: ส่วนหัวใช้ `hdrHit` กับรายการ Center แล้วแปลงเป็น `CenterHit` · ช่อง AI y 124–225 · y ≥ 226 → `None` ทุก x

### 4.4 หน้า AI

- `BODY_H = H − BODY_Y − FOOT_H` (196) ทั้งที่ประกาศและที่คำนวณใหม่ตอนหมุนจอ
- การวาดเนื้อหา/ล้างพื้นห้ามเลย y 225 · บรรทัดวันที่วาดด้วย `cc` (พื้น `cc.frame` หรือพื้นเนื้อหา — เลือกให้เข้ากับส่วนหัว ink = สีจางของธีม) และวาดใหม่หลังการล้างเต็มหน้าเสมอ

### 4.5 หน้า WiFi และ Setup

- ปุ่มล่าง (Setup mode / Forget / Cancel) จาก y 190 สูง 43 → y 178 สูง 44 (178–221) ป้ายกึ่งกลาง y 200
- `pageHit` / `setupHit`: แนว y 187–235 → 175–224 (แนว x เดิม)
- บรรทัดวันที่ y 226–239 พื้นดำ ink `TFT_DARKGREY`

## 5. ส่วนหัวหน้า SYS / Diag (R-CM-019)

- `A_HEAD` {0,0,320,24} → {0,0,320,28} · `A_HAZARD` {0,24,320,6} → {0,28,320,2} (ลายเฉียงเดิม เหลือ 2 แถว) · เนื้อหาเริ่ม y 30 เท่าเดิม — `A_PET`, `A_STATUS`, `A_MSG`, `A_FOOT`, หน้า Diag ไม่เลื่อน
- ลบ: ป้าย `sys//pet`, ตัวเลข AURA, ป้าย "AURA" และ "Lv", `AURA_X`, `AURA_MAX_RIGHT` · ส่วนหัวไม่ต้องวาดใหม่เมื่อ AURA/Level เปลี่ยนอีกต่อไป
- ปุ่มตาม §2.2 (SYS 4 ปุ่ม / Diag 3 ปุ่ม) · ลบ `A_BTN`, `A_WIFI`, `BTN_HIT_*`, `WIFI_HIT_*` และ `uiHitRotateButton` / `uiHitWifiButton` (แทนด้วย `hdrHit`)
- นาฬิกา HH:MM MR ที่ (314, 14) ฟอนต์ Body (R-CM-016 เดิม เปลี่ยนแค่ y กลางแถบใหม่)

## 6. ธีมหน้า SYS (R-CM-020)

- `sysv::uiSetLightTheme(bool)` / `sysv::uiLightTheme()` แบบเดียวกับ `aiv::` · สีทั้งหมดใน `sys/ui.cpp` และ `sys/diag_view.cpp` อ่านจากชุดสีปัจจุบัน (struct แบบ `Theme` ของหน้า AI) แทนค่าคงที่
- ชุดสีสว่าง (RGB888):

| ชื่อ | มืด (เดิม) | สว่าง |
|---|---|---|
| BG | 0b0b14 | ffffff |
| PANEL | 151a2e | eef0f5 |
| YELLOW (สีเน้น/กรอบ/ลาย hazard) | ffc400 | b36b00 |
| ORANGE | ff8a00 | c25e00 |
| INK | ffffff | 0d0d0d |
| MUTED | 8a8fa8 | 5f6475 |
| BLUE | 6aa8ff | 1f5fbf |
| MAGENTA | ff3d7f | c2185b |
| TRACK | 2a3050 | d6d9e3 |
| FILL | 7fd0ff | 1f8ac0 |
| FILL_HOT | ff5a5a | d32f2f |

  ตัวหนังสือบนพื้นสีเน้น (เดิม `TFT_BLACK` บน YELLOW) ในธีมสว่างใช้ `ffffff` · ลาย hazard ใช้ YELLOW สลับกับ INK
- pet บนหน้า SYS วาดด้วย `PetDrawOpts.light = uiLightTheme()` (ชุดแทนสีของ Phase 10 decision 14) · pet บนหน้า Center ยังใช้ธีมของ Center เหมือนเดิม
- กดปุ่ม Theme (SYS หรือ Diag) → สลับ → `sysPrefs.putBool("light", …)` (namespace `sysmonesp`) → วาดใหม่ทั้งหน้า SYS/Diag ทุกส่วน (header, hazard, pet, status, msg, footer, diag)
- บูต: อ่าน `sysPrefs.getBool("light", false)` ก่อนวาดหน้า SYS ครั้งแรก · ค่าตั้งต้นมืด
- ธีม SYS ไม่กระทบ `aimonitor/light` และ `centermon/ctheme`

## 7. ไม่รวม

ไม่ทำเลย์เอาต์ตามขนาดจอ · ไม่เปลี่ยนไอคอน WiFi/Theme/Rotate/Pause · ไม่เพิ่ม Home บน Center · ไม่แสดงเวลาซ้ำในบรรทัดล่าง · ไม่เปลี่ยนรูปแบบวันที่ · ไม่ผูกธีมข้ามหน้า

## 8. เทสต์ (Test Author)

- `test_controls`: `hdrBtnX` ทุกรายการใน §2.2 ที่ W 320 และ 240 · `hdrOrderValid` (ถูก, ซ้ำ, สลับ, มี None, n = 0) · `hdrHit` ขอบทุกปุ่ม ±1 ทุกรายการใน §2.2 ทั้งสอง W, แนว y −1/0/29/30, n = 1, รายการผิดลำดับ → None · `footY(240) == 226` · ลบเทสต์ `headerHit` / `homeHit` / `themeBtnX` / `pauseBtnX` / `wifiBtnX`
- `test_center`: ส่วนหัว Center ยังเป็น 166–206 / 207–240 / 241–282 ที่ W 320 และค่าที่ W 240 · ช่อง AI ถึง y 225 · y 226–239 → None ทุก x · ปรับ full sweep oracle
- `test_wifictl`: `pageHit` / `setupHit` ที่ y 174/175/224/225 และ x เดิม
- ส่วน `src/` (การวาด, ธีม, NVS, การต่อสายใน `main.cpp`) ทดสอบ native ไม่ได้ — ตรวจด้วย `pio run -e cyd2usb`, รีวิว และบนบอร์ด
- คำสั่ง: `pio test -e native` และ `pio run -e cyd2usb`

## 9. ความเสี่ยง (ดูบนบอร์ด)

- อ่านง่ายของธีมสว่าง SYS · Alert 4 บรรทัดที่ระยะ 13 px · แถว AI สูง 29 px บนหน้า Center · title หน้า AI ที่เหลือที่ 98 px · ปุ่มติดกันห่าง 6 px แตะพลาด

## 11. คำตัดสิน

### รอบ Inspector ขั้น A (IA-1 ถึง IA-21)

1. **hazard (IA-1):** เพิ่มสี `HAZARD_ALT` มืด `000000` (ลายเดิม) · สว่าง `0d0d0d` · ลาย = YELLOW สลับ HAZARD_ALT
2. **Alert (IA-2, IA-7):** ข้อความในกล่อง Alert (แถว, `+N more`, `wrapText`, `fitBrief`, การวัดความกว้าง) ใช้ `Face::Small` · `AL_BODY_Y = 166`, `AL_LINE_H = 13`, `AL_LINES = 4` · จุดกลางไอคอน `y + 5` · ทุกพิกเซลของข้อความอยู่ใน y ≤ 222
3. **ฟุตเตอร์ AI (IA-3):** bg = `cc.bg`, ink = `cc.muted`
4. **`test_home` (IA-4):** Test Author ลบ `test/test_home/` ทั้งโฟลเดอร์ (เทสต์ของ `homeHit` ย้ายเป็นเทสต์ `hdrHit`)
5. **`aiv::uiHeaderHit` (IA-5):** ลบออกจาก `src/ai/ui.*` · `tapAi` และหน้า WiFi ใน `main.cpp` ใช้ `hdrHit` กับรายการของหน้านั้น
6. **ที่อยู่รายการปุ่ม (IA-6):** ใน `controls.h` มี `constexpr HdrBtn HDR_CENTER[] , HDR_SYS[], HDR_DIAG[], HDR_AI[], HDR_WIFI[]` ตาม §2.2 และจำนวน `HDR_*_N` (ใช้ `sizeof`) · ทุกที่ (lib, src, test) ใช้ชุดนี้ชุดเดียว · `x` ของปุ่มใด ๆ = `hdrBtnX(W, N, i)` ของรายการนั้น
7. **แถว AI บน Center (IA-8):** ชื่อ (Body) วาดที่ `y` ก่อน · แถวที่ 2 (Small) ที่ `y2 = y + 18` · แถบ 8 px ที่ `y + 19 .. y + 26` · ล้างตอนเปลี่ยนโหมด `clearY = y + 16`, `clearH = 13` · ทุกอย่างอยู่ใน `y .. y + 28`
8. **การล้างพื้นหน้า AI (IA-9):** ทุก `fillRect(0, HEADER_H, W, H − HEADER_H, …)` (drawMessage, drawWaiting, uiRender) ใช้ความสูง `footY(H) − HEADER_H` · ข้อความกลางจอใช้กึ่งกลาง `BODY_Y + BODY_H / 2`
9. **Center (IA-10, IA-20):** `bodyH = footY(H) − bodyY` · ฟุตเตอร์วาดเมื่อ `full || strcmp(dr.date, date) != 0` ตรวจข้างการตรวจ `dr.clock` (นอกรอบ `UPDATE_MS`)
10. **title หน้า AI (IA-11):** ทั้ง 4 จุดที่ใช้ `30` เป็น `6` · ถ้าข้อความสถานะ (`waiting` / `stale Xm`) วาดเต็มคำไม่พอที่หลัง title แล้ว ไม่ต้องวาดสถานะ (ไม่ตัดคำ) · จุดหน้าใช้กฎเดิม
11. **WiFi/Setup (IA-12):** `wifiDraw(..., const char* date)` และ `wifiSetupDraw(..., const char* date)` เพิ่มพารามิเตอร์สุดท้าย · ใช้ `drawn[5]` เก็บวันที่ · "WiFi" ที่ x 6 · หน้า Setup ไม่มีส่วนหัว (คงเดิม) มีแต่ฟุตเตอร์
12. **SYS/Diag (IA-13):** `main.cpp` ใช้ `HDR_DIAG` เมื่อ `sysv::uiIsDiag()` ไม่งั้น `HDR_SYS` · แตะส่วนหัว (y ≤ 29) ที่ไม่โดนปุ่ม → ไม่ทำอะไร (ไม่ส่งต่อ `petViewTap`)
13. **สีที่ตกหล่น (IA-14):** เพิ่มในตาราง §6: `OK` มืด `4ade80` / สว่าง `1f8a3b` · `FAIL` = `FILL_HOT` · `ON_ACCENT` (ตัวหนังสือบนพื้น YELLOW หรือ ORANGE เช่นป้าย `[SYSTEM]`) มืด `000000` / สว่าง `ffffff` · `drawMemMarker` คง `TFT_RED` · `diag_view.cpp` อ่านชุดสีจาก getter ภายใน `sysv::` ตัวเดียวกับ `ui.cpp`
14. **pet (IA-15):** ทั้งสองจุดที่เรียก `petViewDraw` ใน `sys/ui.cpp` (`redrawAll`, `uiTick`) ส่ง `PetDrawOpts{false, <ค่าเดิม>, uiLightTheme()}`
15. **ลำดับบูต/วาดใหม่ (IA-16):** `restoreViews()` เรียก `sysv::uiSetLightTheme(sysPrefs.getBool("light", false))` · `sysv::uiBegin()` ไม่รีเซ็ตธีม · `uiSetLightTheme` ตั้ง `g_rotDirty = true` (วาดใหม่ทั้งหน้าใน `uiTick` ถัดไป ไม่วาดลงจอตรงจากที่เรียก)
16. **ฟุตเตอร์ AI (IA-17):** ล้างสตริงวันที่ที่จำไว้ใน `uiOrientationChanged()`, `uiSetLightTheme()`, `uiReleaseSprites()` · วาดฟุตเตอร์ก่อนทุกทาง early return ของ `uiRender` (หลัง `drawHeader`)
17. **แหล่งวันที่หน้า SYS (IA-18):** ใช้สตริงวันที่จาก `main.cpp` ชุดเดียวกับหน้าอื่น ผ่าน `sysv::uiSetDate(const char*)` (footer วาดใหม่เมื่อเปลี่ยน) · นาฬิกา HH:MM บนส่วนหัว SYS และ AI คงแหล่งเดิม
18. **ชนิดตัวเลข (IA-19):** epoch สำรองจาก snapshot AI คำนวณเป็น `int64_t` ทั้งนิพจน์
19. **สัญญาของ `hdr*` (IA-21):** `hdrOrderValid` → false เมื่อ `btns == nullptr`, `n <= 0`, ค่านอกช่วง `Home..Rotate` หรือไม่เพิ่มขึ้นเคร่งครัด · `hdrHit` → `None` เมื่อ `x < 0` หรือ `x >= screenW` ด้วย · เทสต์เพิ่ม: `sizeof(HdrBtn) == 1`, `BTN_STEP == 34`, `FOOT_H == 14`, `footY(320) == 306`, `nullptr`, `n = -1`, ค่า enum นอกช่วง

### รอบแก้หลังรีวิว (Reviewer1 F1/F2, Reviewer2 #1, Writing Owner) — มีผลเหนือข้อด้านบน

20. **gauge หน้า AI (Reviewer2 #1 · คุณเลือก "แถวเดียวเมื่อวงใหญ่กว่า"):** `computeLayout` ลองจำนวนคอลัมน์ 1..`min(n, 6)` (เดิม 4) แล้วเลือกที่วงใหญ่สุดตามกฎเดิม · ข้อความใต้วงทุกบรรทัดต้องตัดให้พอดีความกว้างช่อง (`cellW − 2·FRAME_INSET`) ด้วย `fitText` ถ้ายังไม่ได้ตัด · ถ้าได้ `cols == 0` หรือ `ring <= 0` → เฟรมนั้นวาดแบบแถบ (bar) แทน ห้ามหารด้วย `L.cols`
21. **สถานะบนส่วนหัว AI (Reviewer1 F1):** แทนส่วน "ไม่วาดสถานะ" ของข้อ 10 · สถานะ (`waiting` / `stale Xm`) มีสิทธิ์ก่อน title: ถ้าหลัง fallback เป็น Body แล้วสถานะยังไม่พอ ให้ `fitText` title ให้เหลือที่พอสำหรับสถานะเต็มคำ + 4 px แล้ววาดสถานะ · จุดหน้าใช้กฎเดิม
22. **แถว AI บน Center (Reviewer1 F2):** วาดบรรทัดที่ 2 (Small) ก่อน แล้วจึงวาดชื่อ (Body) ทับ เพื่อไม่ให้หางตัวอักษรของชื่อถูกตัด · พิกัดตามข้อ 7 เดิม
23. **ตัวเลข % ใน gauge (Reviewer2 รอบ 2 #1 · คุณเลือก "% ตัวเล็กเมื่อวงแคบ"):** ถ้าความกว้างของข้อความ % ใน `Face::Body` เกินเส้นผ่านศูนย์กลางด้านในของวง − 2 px ให้ใช้ `Face::Small` แทน (ตำแหน่งกึ่งกลางเดิม) · ถ้า Small ก็ยังเกิน ยังใช้ Small (ไม่ตัดตัวเลข) · คำสถานะใต้ตัวเลข ชื่อ และเวลานับถอยหลังคงกฎเดิม (ข้อ 20)

## 12. หน้า AI แบบ gauge ไม่เกิน 3 ต่อหน้า (R-CM-022) — แทนที่ผลของข้อ 20 ที่ทำให้ 5–6 gauge อยู่แถวเดียว

### 12.1 ตรรกะใน `controls.h` (ทดสอบ native ได้)

```cpp
constexpr int GAUGES_PER_PAGE = 3;
int gaugePageCount(int n);                                  // n <= 0 → 1 · ไม่งั้น ceil(n / 3)
void gaugePageSlice(int n, int part, int& start, int& len); // แบ่งเท่า ๆ กัน: parts = gaugePageCount(n), base = n / parts, extra = n % parts
                                                            // part ตัวที่ < extra ได้ base + 1 · start = ผลรวมของ len ก่อนหน้า
                                                            // n <= 0 หรือ part < 0 หรือ part >= parts → start = 0, len = 0
```
ผล: n 1–3 → [0,n] · 4 → [0,2] [2,2] · 5 → [0,3] [3,2] · 6 → [0,3] [3,3] · 7 → [0,3] [3,2] [5,2]

### 12.2 หน้าใน `src/ai/ui.cpp`

- หน้าแต่ละหน้า = (หมวด, ส่วน) · เพิ่ม `pagePart[]` คู่กับ `pageCat[]` (ขนาดพอสำหรับ `CAT_COUNT × gaugePageCount(MAX_ITEMS)`)
- `buildPages`: แบบ gauge → หมวดที่มีอยู่แต่ละหมวดได้ `gaugePageCount(collectItems(...))` หน้าเรียงต่อกัน · แบบแถบ → หมวดละ 1 หน้า (เหมือนเดิม) · ไม่มีหมวดเลย → หน้าเดียว (Session, ส่วน 0) เหมือนเดิม
- หลังสร้างหน้าใหม่: ถ้าหน้า (หมวด, ส่วน) ที่แสดงอยู่ยังมี และหมวดนั้นเท่ากับ `selCat` → คงหน้านั้น · ไม่งั้น `page = pageIndexFor(pageCat, pageCount, selCat)` (ส่วนแรกของหมวด) — snapshot ใหม่ต้องไม่ดีดกลับไปส่วนแรก
- เปลี่ยนรูปแบบ (gauge ↔ แถบ) → สร้างหน้าใหม่ตามกฎด้านบน
- `uiNextPage` / หมุนเอง / แตะ: ไปหน้าถัดไปทีละ (หมวด, ส่วน) และตั้ง `selCat = pageCat[page]` เหมือนเดิม · pause และค่า `pcat` ใน NVS ยังเป็นหมวด
- `uiRender` แบบ gauge: `collectItems` แล้วใช้เฉพาะช่วง `gaugePageSlice(n, pagePart[page], …)` (layout, `hasSub`, `pageNameFont` คิดจากช่วงนั้น) · แบบแถบใช้ทุกรายการเหมือนเดิม · draw key ต้องเปลี่ยนเมื่อส่วนเปลี่ยน
- จุดบอกหน้าและ `uiPageCount()` นับทุก (หมวด, ส่วน) · ชื่อหน้ายังเป็นชื่อหมวด
- ข้อ 20 (ลองถึง `min(n, 6)` คอลัมน์, fallback แถบ) และข้อ 23 คงไว้ ไม่ต้องย้อน

### 12.3 เทสต์

- `test_controls`: `GAUGES_PER_PAGE == 3` · `gaugePageCount` n = −1, 0, 1, 3, 4, 6, 7, 12 · `gaugePageSlice` ทุก part ของ n 1–12 (ช่วงต่อกันครบ ไม่ซ้อน ไม่มีช่วงใดเกิน 3 ความยาวต่างกันไม่เกิน 1) และ part −1 / part = parts / n = 0
- ส่วน `src/ai/ui.cpp` ทดสอบบนบอร์ดและรีวิว

### 12.4 คำตัดสินรอบ Inspector ขั้น A ของ §12 (IA12-1 ถึง IA12-7) — มีผลเหนือ §12.1–12.3

24. **ทุกบริการ error (IA12-1):** ไม่มีหมวดใดเลยแต่ snapshot มีบริการ และเป็นแบบ gauge → หมวด Session ได้ `gaugePageCount(collectItems(*s, CAT_SESSION, …))` หน้า · กรณีอื่นยังหน้าเดียว
25. **จุดบอกหน้า (IA12-2):** จุดบอกหน้ามีสิทธิ์ก่อน title (แบบเดียวกับสถานะในข้อ 21) ต้องการที่ `6 × pageCount` px · ไม่พอ → `fitText` title ให้พอ · ระยะจุด = `min(12, room / pageCount)` · ระยะ < 8 ใช้จุดรัศมี 2 · ถ้ามีข้อความสถานะ สถานะยังแทนจุดเหมือนเดิม
26. **ยกเลิก pause (IA12-3):** อยู่หน้าเดิม (หมวด, ส่วน) แล้วหมุนต่อ · รีบูต/เปิดใหม่เริ่มที่ส่วนแรกของหมวดที่เก็บไว้ · Coding Owner แก้ข้อความใน R-CM-022 ให้ตรง
27. **draw key (IA12-4):** ประกอบจาก หมวด, ส่วน, จำนวนที่วาดจริง (ช่วงใน gauge / ทั้งหมดในแถบ), `hasSub`, `bars`
28. **ขนาดอาร์เรย์ (IA12-5):** `constexpr int MAX_PAGES = CAT_COUNT * ((MAX_ITEMS + GAUGES_PER_PAGE - 1) / GAUGES_PER_PAGE);` ใน `ui.cpp` · `gaugePageCount` คิดแบบ `1 + (n - 1) / GAUGES_PER_PAGE` เมื่อ n > 0
29. **รูปแบบ (IA12-6):** แบ่งช่วงเมื่อ `displayStyle == STYLE_GAUGE` เสมอ รวมกรณี fallback เป็นแถบของข้อ 20 · ยอมรับการหมุนหน้าเกิน 1 ครั้งในจังหวะที่สลับรูปแบบ
30. **เทสต์และตัวช่วย (IA12-7):** เพิ่มใน `controls.h`:
    `int pageKeep(const uint8_t* cats, const uint8_t* parts, int count, uint8_t prevCat, uint8_t prevPart, uint8_t selCat);`
    → ถ้า `prevCat == selCat` และมี (prevCat, prevPart) ในรายการ คืน index นั้น · ไม่งั้นคืน `pageIndexFor(cats, count, selCat)` · `buildPages` ใช้ตัวนี้
    เทสต์: ช่วงแบบเจาะจงของ n 1–7 (ส่วนที่ยาวกว่าอยู่ก่อน) · `gaugePageCount` 2 และ 5 · `gaugePageSlice` n = −1, part = parts + 1 และค่า start/len ที่ใส่ค่าเลอะไว้ก่อนถูกตั้งเป็น 0 · `pageKeep` ครบทุกกรณี (คงหน้า, หมวดไม่ตรง, ส่วนหายไป, รายการว่าง, nullptr)
31. **`pageKeep` กับ nullptr ข้างเดียว (Inspector B §12 M11/M12):** `parts == nullptr` แต่ `cats` ใช้ได้ → ถือว่าไม่พบส่วนเดิม คืน `pageIndexFor(cats, count, selCat)` · `cats == nullptr` (ไม่ว่า `parts` เป็นอะไร) → 0 · Test Author เพิ่มเทสต์ทั้งสองกรณี
