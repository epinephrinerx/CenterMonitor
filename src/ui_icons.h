#pragma once

#include <TFT_eSPI.h>
#include <cstdint>

void uiRoundRect(TFT_eSPI& gfx, int32_t x, int32_t y, int32_t w, int32_t h,
                 int32_t r, uint32_t fg, uint32_t bg);

void uiHeaderButton(TFT_eSPI& gfx, int32_t x, int32_t y, int32_t w, int32_t h,
                    uint16_t fill, uint16_t border, uint16_t bg);

void uiRotateIcon(TFT_eSPI& gfx, int32_t cx, int32_t cy, uint16_t color, uint16_t bg);
void uiWifiIcon(TFT_eSPI& gfx, int32_t cx, int32_t cy, uint16_t color, uint16_t bg);
void uiHomeIcon(TFT_eSPI& gfx, int32_t cx, int32_t cy, uint16_t color, uint16_t bg);
void uiThemeIcon(TFT_eSPI& gfx, int32_t cx, int32_t cy, uint16_t color, uint16_t bg);
void uiPauseIcon(TFT_eSPI& gfx, int32_t cx, int32_t cy, uint16_t color, uint16_t bg);
void uiPlayIcon(TFT_eSPI& gfx, int32_t cx, int32_t cy, uint16_t color);
// ไอคอนฝั่ง Alert หน้า Center: กล่อง 10x10 รอบจุดกึ่งกลาง (cx, cy)
void uiSysGlyph(TFT_eSPI& gfx, int32_t cx, int32_t cy, uint16_t color, uint16_t bg);  // จอมอนิเตอร์
void uiAiGlyph(TFT_eSPI& gfx, int32_t cx, int32_t cy, uint16_t color, uint16_t bg);   // ดาวสี่แฉก
// บรรทัดวันที่ล่างจอ (R-CM-021): เติมแถบ FOOT_H เต็มความกว้างแล้ววาด date ชิดซ้าย
void uiFooterDate(TFT_eSPI& gfx, int32_t y, const char* date, uint16_t ink, uint16_t bg);
