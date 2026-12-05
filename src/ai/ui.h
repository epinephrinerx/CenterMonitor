#pragma once
#include <stdint.h>
#include <TFT_eSPI.h>
#include "model.h"
#include "controls.h"

namespace aiv {
struct UiState {
  const Snapshot* snap;     // nullptr = ยังไม่เคยได้รับข้อมูล
  uint32_t epochNow;        // เวลาปัจจุบัน (คำนวณจาก now ที่ PC ส่ง + millis)
  uint32_t secsSinceFrame;  // วินาทีนับจาก snapshot ล่าสุด
  bool linkStale;           // ไม่ได้รับข้อมูลนานเกินกำหนด
};

void uiBegin();
void uiReleaseSprites();  // Release AI display memory when leaving this screen.
void uiRender(const UiState& st);  // วาดหน้าปัจจุบัน (เรียกทุกวินาทีได้ ไม่กระพริบ)
void uiNextPage();
int uiPageCount();

// ต้องเรียกหลัง tft.setRotation(): ปรับขนาดจอ/เลย์เอาต์ แล้ววาดใหม่ทั้งจอในรอบถัดไป
void uiOrientationChanged();

// แตะในแถบบน (พิกัดหลังแปลงตามทิศจอแล้ว): ปุ่ม pause/ธีม/หมุนจอ หรือไม่โดนปุ่มใด
HeaderHit uiHeaderHit(int x, int y);

void uiSetLightTheme(bool light);  // วาดใหม่ทั้งจอในรอบถัดไป
bool uiLightTheme();

// หน้าที่ผู้ใช้เลือก กับหน้าที่แสดง (spec เฟส 1 §2)
uint8_t uiShownCategory();         // หน้าที่แสดงอยู่ตอนนี้
uint8_t uiSelectedCategory();      // หน้าที่ผู้ใช้เลือก (ยังจำไว้แม้หน้านั้นยังไม่มีข้อมูล)
bool uiShowingData();              // รอบวาดล่าสุดมี snapshot — false ตั้งแต่บูตจนได้ snapshot แรก
void uiSelectCategory(uint8_t c);  // เปลี่ยนหน้าที่เลือก มีผลในรอบวาดถัดไป

// pause (R-002): ไอคอนในแถบบน; วาดแถบบนใหม่ในรอบถัดไป
void uiSetPaused(bool paused);
bool uiPaused();

// รูปแบบการแสดงผล (R-003): gauge หรือ bar; ค่าเปลี่ยนจริง → ล้างและวาดพื้นที่เนื้อหาใหม่ในรอบถัดไป
void uiSetStyle(uint8_t style);
uint8_t uiStyle();

// ใช้ร่วมกับหน้า Center: โลโก้ service (size 20 หรือ 14) และสีระดับ
void drawLogo(TFT_eSprite& s, const Provider& p, int cx, int cy, int size);
void drawLogo(TFT_eSprite& s, const Provider& p, int cx, int cy, int size, uint16_t bg, uint16_t ink);
uint16_t severityColor(uint8_t sev);
}  // namespace aiv
