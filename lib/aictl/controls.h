// ตรรกะล้วนของปุ่มในแถบบน ทิศจอแนวนอน การเปลี่ยนหน้าอัตโนมัติ และรูปแบบแถบ (spec เฟส 1–2 §1)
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
int themeBtnX(int screenW);   // = rotateBtnX(screenW) - BTN_GAP - BTN_W
int pauseBtnX(int screenW);   // = themeBtnX(screenW)  - BTN_GAP - BTN_W
int wifiBtnX(int screenW);   // = pauseBtnX(screenW)  - BTN_GAP - BTN_W (หน้า AI)

enum HeaderHit : uint8_t { HIT_NONE, HIT_PAUSE, HIT_THEME, HIT_ROTATE, HIT_WIFI };
HeaderHit headerHit(int x, int y, int screenW);
bool homeHit(int x, int y);  // x 0–27; same y range as headerHit

// ---------- §1.3 การเปลี่ยนหน้า (R-002) ----------
constexpr uint32_t PAGE_ROTATE_MS = 10000;

// เปลี่ยนหน้าเองเมื่อไม่ pause มีหลายหน้า และนานเท่ากับ PAGE_ROTATE_MS แล้ว
bool shouldAutoTurn(bool paused, int pageCount, uint32_t msSinceLastTurn);

// index แรกที่ pageCats[i] == cat; ไม่พบ ว่าง หรือ nullptr → 0
int pageIndexFor(const uint8_t* pageCats, int pageCount, uint8_t cat);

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
