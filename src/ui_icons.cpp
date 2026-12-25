#include "ui_icons.h"

#include "controls.h"
#include "ui_text.h"

#include <math.h>

void uiRoundRect(TFT_eSPI& gfx, int32_t x, int32_t y, int32_t w, int32_t h,
                 int32_t r, uint32_t fg, uint32_t bg) {
  gfx.drawSmoothRoundRect(x, y, r, r, w - 1, h - 1, fg, bg);
}

void uiHeaderButton(TFT_eSPI& gfx, int32_t x, int32_t y, int32_t w, int32_t h,
                    uint16_t fill, uint16_t border, uint16_t bg) {
  gfx.fillSmoothRoundRect(x, y, w, h, 4, fill, bg);
  uiRoundRect(gfx, x, y, w, h, 4, border, bg);
}

void uiRotateIcon(TFT_eSPI& gfx, int32_t cx, int32_t cy, uint16_t color, uint16_t bg) {
  constexpr int r = 7;
  constexpr uint32_t END_ANGLE = 320;  // TFT_eSPI: 0 deg = 6 o'clock, clockwise
  gfx.drawSmoothArc(cx, cy, r, r - 2, 40, END_ANGLE, color, bg, false);

  const float a = static_cast<float>(END_ANGLE) * DEG_TO_RAD;
  const int tipX = cx - static_cast<int>(lroundf(r * sinf(a))) + 1;
  const int tipY = cy + static_cast<int>(lroundf(r * cosf(a)));
  const int dx = static_cast<int>(lroundf(-cosf(a) * 4.0f));
  const int dy = static_cast<int>(lroundf(-sinf(a) * 4.0f));
  const int nx = -dy;
  const int ny = dx;
  gfx.fillTriangle(tipX + dx, tipY + dy, tipX + nx, tipY + ny,
                   tipX - nx, tipY - ny, color);
}

void uiWifiIcon(TFT_eSPI& gfx, int32_t cx, int32_t cy, uint16_t color, uint16_t bg) {
  const int32_t y0 = cy + 5;
  gfx.drawSmoothArc(cx, y0, 10, 8, 135, 225, color, bg, true);
  gfx.drawSmoothArc(cx, y0, 5, 3, 135, 225, color, bg, true);
  gfx.drawSpot(static_cast<float>(cx), static_cast<float>(y0), 1.0f, color, bg);
}

// บ้านในกรอบ 16x14 กึ่งกลาง (cx, cy): หลังคา ผนัง พื้น เส้น 2 px และประตูทึบ
void uiHomeIcon(TFT_eSPI& gfx, int32_t cx, int32_t cy, uint16_t color, uint16_t bg) {
  gfx.drawWideLine(cx - 7, cy - 1, cx, cy - 6, 2.0f, color, bg);
  gfx.drawWideLine(cx, cy - 6, cx + 7, cy - 1, 2.0f, color, bg);
  gfx.drawWideLine(cx - 5, cy - 1, cx - 5, cy + 6, 2.0f, color, bg);
  gfx.drawWideLine(cx + 5, cy - 1, cx + 5, cy + 6, 2.0f, color, bg);
  gfx.drawWideLine(cx - 5, cy + 6, cx + 5, cy + 6, 2.0f, color, bg);
  gfx.fillSmoothRoundRect(cx - 2, cy + 1, 4, 6, 1, color, bg);
}

void uiThemeIcon(TFT_eSPI& gfx, int32_t cx, int32_t cy, uint16_t color, uint16_t bg) {
  constexpr int r = 7;
  gfx.fillSmoothCircle(cx, cy, r, color, bg);
  gfx.fillSmoothCircle(cx, cy, r - 2, bg, color);
  gfx.fillRect(cx, cy - r + 2, r - 1, 2 * r - 3, color);
}

void uiPauseIcon(TFT_eSPI& gfx, int32_t cx, int32_t cy, uint16_t color, uint16_t bg) {
  gfx.fillSmoothRoundRect(cx - 5, cy - 5, 3, 10, 1, color, bg);
  gfx.fillSmoothRoundRect(cx + 2, cy - 5, 3, 10, 1, color, bg);
}

void uiPlayIcon(TFT_eSPI& gfx, int32_t cx, int32_t cy, uint16_t color) {
  gfx.fillTriangle(cx - 4, cy - 5, cx - 4, cy + 5, cx + 4, cy, color);
}

void uiSysGlyph(TFT_eSPI& gfx, int32_t cx, int32_t cy, uint16_t color, uint16_t bg) {
  gfx.fillSmoothRoundRect(cx - 5, cy - 5, 10, 8, 2, color, bg);
  gfx.fillRect(cx - 3, cy - 3, 6, 4, bg);
  gfx.fillRect(cx - 1, cy + 3, 2, 1, color);
  gfx.fillRect(cx - 3, cy + 4, 6, 1, color);
}

void uiAiGlyph(TFT_eSPI& gfx, int32_t cx, int32_t cy, uint16_t color, uint16_t bg) {
  const float x = static_cast<float>(cx) - 0.5f, y = static_cast<float>(cy) - 0.5f;
  gfx.drawWedgeLine(x, y, x, y - 4.5f, 1.8f, 0.2f, color, bg);
  gfx.drawWedgeLine(x, y, x, y + 4.5f, 1.8f, 0.2f, color, bg);
  gfx.drawWedgeLine(x, y, x - 4.5f, y, 1.8f, 0.2f, color, bg);
  gfx.drawWedgeLine(x, y, x + 4.5f, y, 1.8f, 0.2f, color, bg);
  gfx.fillRect(cx - 1, cy - 1, 2, 2, color);  // ขอบของแฉกถัดไปไม่กัดกลางดาว
}

void uiFooterDate(TFT_eSPI& gfx, int32_t y, const char* date, uint16_t ink, uint16_t bg) {
  gfx.fillRect(0, y, gfx.width(), FOOT_H, bg);
  gfx.setTextPadding(0);
  gfx.setTextDatum(TL_DATUM);
  gfx.setTextColor(ink, bg);
  uiDrawString(gfx, date, 4, y + 3, Face::Small);
}
