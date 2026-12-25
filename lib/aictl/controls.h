// ตรรกะล้วนของปุ่มในแถบบน บรรทัดล่าง ทิศจอแนวนอน การเปลี่ยนหน้าอัตโนมัติ และรูปแบบแถบ (spec เฟส 1–2 §1)
// ห้าม include Arduino.h / TFT_eSPI.h / header ของ ESP32: ใช้ <stdint.h> และ <stddef.h> เท่านั้น
// เพื่อให้ pio test -e native คอมไพล์บน PC ได้
#pragma once
#include <stddef.h>
#include <stdint.h>

// ---------- §1.1 ทิศจอ (R-001): ใช้เฉพาะแนวนอน ทิศ 1 หรือ 3 ----------
constexpr uint8_t ROTATION_LANDSCAPE_DEFAULT = 3;  // MADCTL 0xE8 แบบเดิม

// ค่าจาก NVS → ทิศที่ใช้จริง: 1 หรือ 3 คงเดิม ค่าอื่นทุกค่า (รวมแนวตั้ง 0/2) → ทิศตั้งต้น
uint8_t landscapeRotation(uint8_t saved);

// ทิศถัดไปเมื่อผู้ใช้สั่งหมุน: 1 ↔ 3 ค่าอื่น → flipRotation(landscapeRotation(x)) = 1
uint8_t flipRotation(uint8_t current);

// ---------- §1.2 ปุ่มในแถบบน เรียงจากขวา: นาฬิกา, ⟳ หมุนจอ, ◐ ธีม, ⏸/▶ pause ----------
constexpr int HEADER_H = 28;
constexpr int CLOCK_W = 36, BTN_W = 28, BTN_H = 22, BTN_GAP = 6, BTN_HIT_SLACK = 10;
constexpr int BODY_Y = HEADER_H + 2;            // เนื้อหาเริ่มที่ y 30
constexpr int BTN_Y = (HEADER_H - BTN_H) / 2;   // = 3
constexpr int BTN_HIT_BELOW = 1;                // กดเลยขอบล่างแถบบนได้ถึง y 29 ไม่ล้ำเนื้อหา

int rotateBtnX(int screenW);  // = screenW - 6 - CLOCK_W - 6 - BTN_W

// ---------- ปุ่มส่วนหัว (R-CM-019, spec เฟส 12 §2) ----------
// ลำดับค่าใน enum = ลำดับซ้าย→ขวาบนจอ
enum class HdrBtn : uint8_t { None, Home, Wifi, Pause, Theme, Rotate };
constexpr int BTN_STEP = BTN_W + BTN_GAP;

constexpr HdrBtn HDR_CENTER[] = {HdrBtn::Wifi, HdrBtn::Theme, HdrBtn::Rotate};
constexpr HdrBtn HDR_SYS[] = {HdrBtn::Home, HdrBtn::Wifi, HdrBtn::Theme, HdrBtn::Rotate};
constexpr HdrBtn HDR_DIAG[] = {HdrBtn::Home, HdrBtn::Theme, HdrBtn::Rotate};
constexpr HdrBtn HDR_AI[] = {HdrBtn::Home, HdrBtn::Wifi, HdrBtn::Pause, HdrBtn::Theme, HdrBtn::Rotate};
constexpr HdrBtn HDR_WIFI[] = {HdrBtn::Home, HdrBtn::Rotate};
constexpr int HDR_CENTER_N = sizeof HDR_CENTER / sizeof HDR_CENTER[0];
constexpr int HDR_SYS_N = sizeof HDR_SYS / sizeof HDR_SYS[0];
constexpr int HDR_DIAG_N = sizeof HDR_DIAG / sizeof HDR_DIAG[0];
constexpr int HDR_AI_N = sizeof HDR_AI / sizeof HDR_AI[0];
constexpr int HDR_WIFI_N = sizeof HDR_WIFI / sizeof HDR_WIFI[0];

// ปุ่มขวาสุดอยู่ที่ rotateBtnX ตัวถัดไปทางซ้ายห่าง BTN_STEP
int hdrBtnX(int screenW, int n, int i);
bool hdrOrderValid(const HdrBtn* btns, int n);  // ค่า Home..Rotate เพิ่มขึ้นเคร่งครัด
HdrBtn hdrHit(int x, int y, int screenW, const HdrBtn* btns, int n);

// ---------- บรรทัดวันที่ด้านล่าง (R-CM-021) ----------
constexpr int FOOT_H = 14;
int footY(int screenH);  // = screenH - FOOT_H

// ---------- §1.3 การเปลี่ยนหน้า (R-002) ----------
constexpr uint32_t PAGE_ROTATE_MS = 10000;

// เปลี่ยนหน้าเองเมื่อไม่ pause มีหลายหน้า และนานเท่ากับ PAGE_ROTATE_MS แล้ว
bool shouldAutoTurn(bool paused, int pageCount, uint32_t msSinceLastTurn);

// index แรกที่ pageCats[i] == cat; ไม่พบ ว่าง หรือ nullptr → 0
int pageIndexFor(const uint8_t* pageCats, int pageCount, uint8_t cat);

// ---------- หน้า AI แบบ gauge ไม่เกิน 3 ต่อหน้า (R-CM-022, spec เฟส 12 §12) ----------
constexpr int GAUGES_PER_PAGE = 3;
int gaugePageCount(int n);  // n <= 0 → 1 ไม่งั้น ceil(n / 3)
// ช่วงของส่วนที่ part (แบ่งเท่า ๆ กัน ส่วนที่ยาวกว่าอยู่ก่อน); n หรือ part นอกช่วง → 0, 0
void gaugePageSlice(int n, int part, int& start, int& len);
// หลังสร้างหน้าใหม่: คงหน้า (prevCat, prevPart) เมื่อหมวดตรงกับ selCat และยังมี ไม่งั้นส่วนแรกของ selCat
int pageKeep(const uint8_t* cats, const uint8_t* parts, int count, uint8_t prevCat, uint8_t prevPart, uint8_t selCat);

// ---------- เฟส 2 §1.1 รูปแบบการแสดงผล (R-003) ----------
enum DisplayStyle : uint8_t { STYLE_GAUGE = 0, STYLE_BAR = 1 };
constexpr uint8_t STYLE_KEEP = 255;  // snapshot ไม่ได้ระบุรูปแบบ → คงค่าเดิม
uint8_t styleFromField(bool present, const char* value);
uint8_t sanitizeStyle(uint8_t stored);

// ---------- เฟส 2 §1.2 เลย์เอาต์แถวของแบบแถบ ----------
constexpr int BAR_ROWS_MAX = 7;
struct BarRows {
  int rows;
  int rowH;
  bool showCountdown;
  bool showTimeBar;
  bool singleLine;
};
BarRows barRows(int n, int bodyH);
int barFillWidth(int trackW, bool hasPct, float pct, int minW);

// ---------- เฟส 2 §1.3 ข้อความนับถอยหลัง ----------
// คืน false = ไม่แสดง (reset หรือ now เป็น 0, หรือ buffer ไม่พร้อม)
bool countdownText(uint32_t reset, uint32_t now, bool session, char* unit, char* compact, size_t n);

// ---------- เฟส 2A §5 เลือกหน้าต่างของหมวด ----------
// cat: 0 = Session, 1 = Weekly; คืน index ที่ชื่อเท่ากับคำของหมวด (ไม่สนตัวพิมพ์) ไม่มีก็อันแรกที่ชื่อมีคำนั้น; ไม่พบ → -1
int pickWindow(const char* const* titles, uint8_t n, uint8_t cat);
