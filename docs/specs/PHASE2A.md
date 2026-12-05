# PHASE 2A — หน้า CenterMonitor (R-CM-002)

Spec นี้เป็นตัวชี้ขาดของเฟส 2A · อ้างอิง `Requirements.md` R-CM-002 · ต่อยอดจากเฟส 1 (`docs/specs/PHASE1.md` รวม §11)

## 1. ขอบเขต

แทน `src/center_stub.*` ด้วยหน้าจริง `src/center_view.*` · เพิ่มตรรกะการแจ้งเตือนแบบ pure ใน `lib/alert/` · LED ทุกหน้าใช้กติกาใหม่ (§6) · ไม่แตะหน้า System/AI นอกจากที่ §2 อนุญาต

## 2. ไฟล์

| ไฟล์ | งาน |
|---|---|
| `lib/alert/alert.h/.cpp` (ใหม่) | ตรรกะ alert + LED — ไม่ include Arduino/TFT · เทสต์ native ได้ |
| `lib/aictl/controls.h/.cpp` | เพิ่ม `int pickWindow(const char* const* titles, uint8_t n, uint8_t cat)` (§5) — ฟังก์ชันเดิมห้ามเปลี่ยน |
| `src/center_view.h/.cpp` (ใหม่) | วาดหน้า Center · ลบ `src/center_stub.*` |
| `src/sys/ui.h/.cpp` | เพิ่มเฉพาะ `TFT_eSprite* uiPetSprite();` คืน sprite pet 160×140 ของหน้า System (nullptr ถ้าจองไม่ได้) |
| `src/ai/ui.h/.cpp` | export `drawLogo` เดิมเป็น `void aiv::drawLogo(TFT_eSprite&, const Provider&, int cx, int cy, int size)` และสีระดับเดิมเป็น `uint16_t aiv::severityColor(uint8_t sev)` — พฤติกรรมเดิมห้ามเปลี่ยน |
| `src/main.cpp` | เรียก center view, ส่ง touch, LED ตาม §6 |
| `test/test_alert/` (Test Author) | เทสต์ §4–§6 |

## 3. เลย์เอาต์ (320×240 ทั้ง rotation 1 และ 3)

- **Header y 0–23:** เหมือน `center_stub` เดิม — Home (x 0–27), ชื่อ `CenterMonitor` ฟอนต์ 2, นาฬิกา, ⟳ ที่ตำแหน่งเดียวกับเมนู
- **ซ้าย x 0–107**
  - **Pet** กล่อง 104×91 ที่ (2,26): ย่อภาพจาก sprite pet 160×140 แบบ nearest-neighbour (src x = dx·160/104, src y = dy·140/91) ทุก 66 ms — เรียก `sysv::petViewDraw(*uiPetSprite(), now)` ก่อน แล้วอ่านพิกเซลจาก sprite ส่งทีละแถวด้วย buffer `static uint16_t row[104]` · ถ้า `uiPetSprite()` เป็น nullptr แสดงคำว่า `MEM` กลางกล่อง
  - **Alert** กรอบมุมมน (2,120)–(105,237): หัว `Alert` ฟอนต์ 1 สีตามระดับสูงสุด (แดง/เหลือง/เทา) · เนื้อความฟอนต์ 2 ตัดคำตามความกว้างกรอบ สูงสุด 5 บรรทัด · มุมขวาล่าง `n/m` เมื่อมีหลายเรื่อง · หมุนเรื่องทุก 4 วินาที · ไม่มีเรื่อง → ข้อความของ pet (`sysv::petHud().message`) ถ้าว่างให้แสดง `All quiet`
- **ขวาบน x 110–317, y 26–119 (SystemMonitor):** แถวหัว `SystemMonitor` ฟอนต์ 1 + สถานะ (`waiting`/`lost` สีเทา, Live ไม่แสดงคำ) · 4 แถว แถวละ 22 px:
  - `CPU` อุณหภูมิ `72C` · `%` และแถบ % · `GPU` แบบเดียวกัน
  - `RAM 16.3/32G` แถบ used/total · `VRAM 7.5/12G` แบบเดียวกัน
  - ค่าที่ไม่มี (`NO_INT`/NAN) แสดง `--` ไม่มีหน่วย และแถบว่าง · ตัวเลขทศนิยม 1 ตำแหน่งสำหรับ GB, total ตัดศูนย์ท้าย (`32` ไม่ใช่ `32.0`)
  - สถานะ Lost: ค่าล่าสุดแสดงเป็นสีเทา
- **ขวาล่าง x 110–317, y 122–237 (AIMonitor):** แถวหัว `AIMonitor` ฟอนต์ 1 + สถานะ + หน้า `1/2` · แถว service แถวละ 34 px สูงสุด 3 แถว:
  - บรรทัด 1: โลโก้ 14 px (`aiv::drawLogo` ลง sprite ชั่วคราว 14×14 แล้ว push) + ชื่อ ฟอนต์ 2 (ตัดให้พอดี) · stale → ชื่อสีเทาและคำว่า `stale`
  - บรรทัด 2: `S` แถบ 60 px + `%` · `W` แถบ 60 px + `%` — หน้าต่างจาก `pickWindow` หมวด Session/Weekly · สีแถบ `severityColor(effectiveSeverity(w))` · ไม่มีหน้าต่างหรือไม่มี % → แถบว่างสีเทา `--`
  - service ที่มี `err` และไม่มีหน้าต่าง → บรรทัด 2 แสดงข้อความ err (ตัดให้พอดี) สีเทา
  - มากกว่า 3 service → หน้าละ 3 เลื่อนหน้าทุก 10 วินาที
- **การวาด:** ไม่ใช้ sprite ใหญ่ วาดตรงลงจอด้วย `setTextColor(fg, bg)` + เติมพื้นที่เหลือของช่อง ไม่ล้างจอทั้งหน้า · วาดใหม่เฉพาะช่องที่ค่าเปลี่ยน (เก็บค่าที่วาดล่าสุด) · เข้าหน้าหรือหมุนจอ → วาดใหม่ทั้งหมด · ไม่มีข้อความทับหรือล้นกรอบในทั้งสองทิศ

## 4. Alert (`lib/alert`)

```cpp
namespace alert {
enum class Kind : uint8_t { SysLost, AiLost, Meltdown, Hot, HighLoad, QuotaCritical, QuotaHigh };
struct SysIn { bool live; bool lost; int32_t cpu, gpu, cpuTemp, gpuTemp; };  // NO_INT = ไม่ทราบ
struct QuotaIn { const char* name; bool stale; uint8_t sev; bool hasPct; float pct; };
struct AiIn { bool live; bool lost; uint8_t count; QuotaIn q[6]; };
constexpr uint8_t TEXT_LEN = 32;
struct Item { Kind kind; char text[TEXT_LEN]; };
uint8_t collect(const SysIn& s, const AiIn& a, Item* out, uint8_t cap);  // เรียงตามลำดับ
enum class Led : uint8_t { Off, Yellow, Red };
Led ledFor(const Item* items, uint8_t n);
}
```

- **SysLost** เมื่อ `s.lost` → `SystemMonitor lost` · **AiLost** เมื่อ `a.lost` → `AIMonitor lost` (ยังไม่เคยได้รับข้อมูล = ไม่แจ้ง)
- ข้อมูลร้อน/โหลดใช้เฉพาะเมื่อ `s.live && !s.lost` · heat = ค่าสูงกว่าระหว่าง cpuTemp/gpuTemp ที่ทราบ (เกณฑ์เดียวกับ `pet::rawMood`)
  - heat ≥ 88 → **Meltdown** `<CPU|GPU> <t>C very hot` · 75 ≤ heat < 88 → **Hot** `<CPU|GPU> <t>C hot` (ชื่อของตัวที่ร้อนกว่า เท่ากันใช้ CPU)
  - load ≥ 70 → **HighLoad** `<CPU|GPU> <n>% load` (ตัวที่สูงกว่า เท่ากันใช้ CPU) · แจ้งได้พร้อมกับเรื่องร้อน
- โควตาใช้เฉพาะเมื่อ `a.live && !a.lost` และ service ไม่ stale · `q[i].sev` = ระดับแย่สุดระหว่าง Session/Weekly ที่ผู้เรียกคำนวณด้วย `effectiveSeverity` (`pct` ของหน้าต่างที่แย่สุดนั้น)
  - `SEV_CRITICAL` → **QuotaCritical** `<name> <p>% critical` · `SEV_HIGH`/`SEV_VERY_HIGH` → **QuotaHigh** `<name> <p>% high` · ไม่มี % → `--%`
  - `name` ตัดที่ 10 ตัวอักษร · `<p>` ปัดเป็นจำนวนเต็ม
- ลำดับ: SysLost, AiLost, Meltdown/Hot, HighLoad, QuotaCritical (ตามลำดับ service), QuotaHigh · เกิน `cap` ตัดท้าย · ข้อความไม่เกิน `TEXT_LEN-1` ไบต์เสมอ
- `ledFor`: มี Meltdown หรือ QuotaCritical → `Red` · มีเรื่องอื่น → `Yellow` · ไม่มี → `Off`

## 5. `pickWindow`

`cat`: 0 = Session, 1 = Weekly · คืน index ของหน้าต่างที่ชื่อเท่ากับคำของหมวด (`session`/`weekly` ไม่สนตัวพิมพ์) ถ้ามี ไม่มีก็อันแรกที่ชื่อมีคำนั้นอยู่ (ไม่สนตัวพิมพ์) ไม่มีเลยคืน −1 · `titles` nullptr หรือ n = 0 คืน −1 · ตรงกับกติกาเดิมใน `src/ai/ui.cpp` (บรรทัด 92–93, 117)

## 6. LED และการเชื่อมใน `main.cpp`

- ทุกวินาที (ทุกหน้า) สร้าง `SysIn`/`AiIn` จากข้อมูลล่าสุด (`live` = เคยได้รับ, `lost` ตาม `sysState`/`aiState` ของ `menu_logic`) → `collect` → `ledFor` → แดง (R) / เหลือง (R+G) / ดับ · แทน `updateLed` เดิม
- หน้า Center: Home → เมนู · ⟳ และกดค้าง 2 วินาที → หมุน · แตะกล่อง pet → `sysv::petViewTap()` · แตะที่อื่นไม่ทำอะไร
- Center ไม่จอง sprite ของตัวเองนอกจาก 14×14 ชั่วคราว (สร้าง-ลบทุกครั้งที่วาดโลโก้ หรือจองครั้งเดียวตอนเข้า คืนตอนออก)

## 7. Definition of Done ของเฟส

`pio run -e cyd2usb -j 12` ผ่าน ไม่มี warning · `pio test -e native` ผ่านทั้งหมด · บนบอร์ด (ผู้ใช้ตรวจ): เกณฑ์ตรวจรับของ R-CM-002

## 11. คำตัดสิน Coding Owner

หลัง Inspector ขั้น A (14 ข้อ) — ข้อในส่วนนี้ชนะ §1–§7 เมื่อขัดกัน

1. **Header 28 px** ใช้ `HEADER_H`/`BODY_Y`/`homeHit`/`headerHit` เดิม (เหมือน center_stub) ปุ่มหมุนวาดเป็นไอคอนเวกเตอร์แบบเมนู ไม่ใช่ตัวอักษร ⟳ · เนื้อหาเริ่ม y 30 · พิกัดที่ใช้แทน §3:
   - Pet 104×91 ที่ (2,31) · Alert กรอบ (2,124)–(105,237)
   - SystemMonitor x 110–317, y 30–121: แถวหัวฟอนต์ 1 ที่ y 31 · 4 แถว ฟอนต์ 2 เริ่ม y 41 แถวละ 20 px · ป้าย (`CPU`/`GPU`/`RAM`/`VRAM`) ชิดซ้าย x 112 · อุณหภูมิชิดขวาที่ x 175 · `%` หรือ `used/totalG` ชิดขวาที่ x 215 · แถบ x 220–317 สูง 8 px กลางแถว
   - AIMonitor x 110–317, y 124–237: แถวหัวฟอนต์ 1 ที่ y 125 · 3 แถว เริ่ม y 137 แถวละ 33 px · บรรทัด 1 โลโก้ 14 + ชื่อฟอนต์ 2 · บรรทัด 2 ฟอนต์ 1 ที่ y+20: `S` x 112, แถบ x 120–171, % ชิดขวา x 197, `W` x 206, แถบ x 214–265, % ชิดขวา x 291
2. ข้อ 1 แก้เรื่องความสูงไม่พอของ SystemMonitor แล้ว
3. `alert.h` include `feed.h` (ใช้ `feed::NO_INT`) และนิยามระดับของตัวเอง `constexpr uint8_t SEV_NORMAL=0, SEV_HIGH=1, SEV_VERY_HIGH=2, SEV_CRITICAL=3` (ค่าตรงกับ `aiv::Severity`)
4. sprite pet จองตอนบูต (คำตัดสินเฟส 1) อยู่ตลอด · อ่านด้วย `readPixel(sx, sy)` (ได้ RGB565 ไม่ว่าจะ 8/16 บิต) แล้ว `pushImage` แถวละ 104 พิกเซลโดยตั้ง `setSwapBytes(true)` ระหว่าง push แล้วคืนค่าเดิม
5. Alert: เนื้อความฟอนต์ 2 ตัดตามคำ คำที่ยาวกว่าความกว้างภายใน (96 px) ตัดกลางคำ · สูงสุด 6 บรรทัด (y 136–232) เกินตัดทิ้งไม่ใส่ … · `n/m` อยู่ในแถวหัวชิดขวา ไม่อยู่มุมล่าง
6. ฟอนต์ตามข้อ 1
7. ไม่มี % ในข้อความ alert → `--` ไม่มีหน่วย: `<name> -- critical` / `<name> -- high`
8. `main.cpp` เรียก `sysv::petViewTick` ทุกวินาทีและทุก live line ทุกหน้า (เป็นอยู่แล้วตั้งแต่เฟส 1 — ห้ามถอด)
9. QuotaIn: (a) Session/Weekly ระดับเท่ากัน ใช้ pct ที่สูงกว่า เท่ากันใช้ Session (b) ชื่อ = `Provider::name` (c) `a.count` เกิน 6 ใช้ 6 · name nullptr/ว่าง → ข้าม service นั้น · pct NaN ถือว่าไม่มี % · pct นอก 0–100 clamp ก่อนปัด (`lroundf`) · HighLoad ใช้เฉพาะค่าที่ไม่ใช่ `NO_INT` (ไม่มีทั้งคู่ → ไม่แจ้ง) (d) QuotaHigh รวม High และ Very high เรียงตามลำดับ service เท่านั้น
10. center_view เก็บสถานะที่วาดล่าสุดแบบย่อ (< 1 KB static) ไม่เก็บ Snapshot ซ้ำ ไม่มี buffer ใหญ่บน stack · sprite โลโก้ 14×14 จองครั้งเดียวตอนเข้าหน้า คืนตอนออก จองไม่ได้ข้ามการวาดโลโก้
11. เทสต์ native ครอบ §4 และ §5 เท่านั้น · §6 ตรวจบนบอร์ด
12. (a) AIMonitor Lost → แถวทั้งหมดสีเทา · ยังไม่ได้รับ (`waiting`) หรือ count 0 → ข้อความ `waiting` / `no services` กลางช่อง (b) `p.err[0]` ไม่ว่างแสดง err แทนแถบเสมอ (ตรงกับ ui.cpp) (c) RAM/VRAM ค่าใดค่าหนึ่งไม่มีหรือ total ≤ 0 → `--` และแถบว่าง (d) มีหน้าเดียวไม่แสดง `1/1` · รายการ alert เปลี่ยน → ถ้า index เกินจำนวนให้กลับ 0 · สีหัว Alert = `ledFor` (Red แดง, Yellow เหลือง, Off เทา)
13. `pickWindow`: ข้าม titles[i] nullptr · `cat` > 1 คืน −1 · ใช้การเทียบดิบ (เท่ากันแบบไม่สนตัวพิมพ์ แล้วค่อยมีคำอยู่ข้างใน) ไม่ทำ trim แบบ `subLabel` · ชื่อที่มีทั้งสองคำ นับเข้าได้ทั้งสองหมวด
14. แตะ pet ทำงานเฉพาะแตะสั้น — ถ้ากดค้างจนหมุนจอแล้ว ปล่อยมือไม่เรียก `petViewTap()` (ตามกลไก longDone เดิม)
15. (หลังรีวิวโค้ด) ระดับโควตาสำหรับ alert/LED ใช้ค่าแย่สุดของ **ทุกหน้าต่าง** ของ service (คงพฤติกรรม LED ของ R-CM-001) · `pct` ของหน้าต่างที่แย่สุด (เท่ากันใช้ % สูงกว่า, NaN ถือว่าไม่มี %) · แถบ S/W บนจอยังใช้ `pickWindow` ตามเดิม · โลโก้บน Center วาดด้วยสีธีมมืดเสมอ ไม่ขึ้นกับธีมของหน้า AI
