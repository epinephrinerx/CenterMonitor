#include "menu_view.h"

#include <TFT_eSPI.h>
#include <math.h>

#include "app_icons.h"
#include "controls.h"

extern TFT_eSPI tft;

namespace {

uint16_t statusColor(Src state) {
  if (state == Src::Live) return TFT_GREEN;
  if (state == Src::Lost) return TFT_YELLOW;
  return TFT_DARKGREY;
}

const char* statusText(Src state) {
  if (state == Src::Live) return "Live";
  if (state == Src::Lost) return "Lost";
  return "No data";
}

void drawDot(int x, int y, Src state) {
  if (state == Src::None) tft.drawCircle(x, y, 4, TFT_DARKGREY);
  else tft.fillCircle(x, y, 4, statusColor(state));
}

void drawTitle(const char* title, int x, int y, int maxWidth, uint16_t color) {
  uint8_t font = tft.textWidth(title, 4) <= maxWidth ? 4 : 2;
  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(color, TFT_BLACK);
  tft.drawString(title, x, y, font);
}

void drawIcon(int x, int y, const uint16_t* icon, bool dim) {
  uint16_t row[APP_ICON_W];
  const bool swap = tft.getSwapBytes();
  tft.setSwapBytes(true);
  for (int r = 0; r < APP_ICON_H; ++r) {
    for (int c = 0; c < APP_ICON_W; ++c) {
      uint16_t px = pgm_read_word(&icon[r * APP_ICON_W + c]);
      row[c] = dim ? (px >> 1) & 0x7BEF : px;  // 50% blend with the black tile background
    }
    tft.pushImage(x, y + r, APP_ICON_W, 1, row);
  }
  tft.setSwapBytes(swap);
}

// Rotate arrow: an almost-full arc with a clockwise arrowhead (same geometry as
// drawRotateIcon on the SYS/AI pages, drawn straight to the screen).
void drawRotateIcon(int cx, int cy, uint16_t color, uint16_t bg) {
  constexpr int r = 7;
  constexpr uint32_t END_ANGLE = 320;  // TFT_eSPI: 0° = 6 o'clock, clockwise
  tft.drawSmoothArc(cx, cy, r, r - 2, 40, END_ANGLE, color, bg, false);

  const float a = static_cast<float>(END_ANGLE) * DEG_TO_RAD;
  const int tipX = cx - static_cast<int>(lroundf(r * sinf(a))) + 1;
  const int tipY = cy + static_cast<int>(lroundf(r * cosf(a)));
  const int dx = static_cast<int>(lroundf(-cosf(a) * 4.0f));
  const int dy = static_cast<int>(lroundf(-sinf(a) * 4.0f));
  const int nx = -dy;
  const int ny = dx;
  tft.fillTriangle(tipX + dx, tipY + dy, tipX + nx, tipY + ny, tipX - nx,
                   tipY - ny, color);
}

void drawRotate() {
  const int x = rotateBtnX(tft.width());
  const int cx = x + BTN_W / 2, cy = HEADER_H / 2;
  constexpr uint16_t track = 0x298A;  // rgb(0x2a3050), C_TRACK on the SYS page
  tft.fillRoundRect(x, BTN_Y, BTN_W, BTN_H, 4, track);
  tft.drawRoundRect(x, BTN_Y, BTN_W, BTN_H, 4, TFT_DARKGREY);
  drawRotateIcon(cx, cy, TFT_WHITE, track);
}

void drawWifi() {
  const int x = themeBtnX(tft.width());
  const int cx = x + BTN_W / 2, cy = HEADER_H / 2;
  tft.drawRoundRect(x, BTN_Y, BTN_W, BTN_H, 4, TFT_DARKGREY);
  tft.drawArc(cx, cy + 3, 9, 9, 130, 230, TFT_WHITE, TFT_BLACK, true);
  tft.drawArc(cx, cy + 3, 6, 6, 130, 230, TFT_WHITE, TFT_BLACK, true);
  tft.fillCircle(cx, cy + 3, 1, TFT_WHITE);
}

void drawSourceTile(int x, const char* title, const uint16_t* icon, Src state) {
  const uint16_t frame = state == Src::Live ? TFT_CYAN : TFT_DARKGREY;
  const uint16_t ink = state == Src::Live ? TFT_WHITE : TFT_DARKGREY;
  tft.drawRoundRect(x, 118, 148, 115, 8, frame);
  drawIcon(x + (148 - APP_ICON_W) / 2, 126, icon, state != Src::Live);
  const uint8_t font = tft.textWidth(title, 4) <= 140 ? 4 : 2;
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(ink, TFT_BLACK);
  tft.drawString(title, x + 74, 188, font);
  drawDot(x + 20, 208, state);
  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(ink, TFT_BLACK);
  tft.drawString(statusText(state), x + 32, 208, 2);
}

}  // namespace

void menuDraw(Src sys, Src ai, const char* clockText) {
  tft.fillScreen(TFT_BLACK);
  tft.setTextWrap(false);
  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.drawString("CenterMonitor", 6, HEADER_H / 2, 2);
  tft.setTextDatum(MR_DATUM);
  tft.drawString(clockText, tft.width() - 6, HEADER_H / 2, 2);
  drawRotate();
  drawWifi();

  tft.drawRoundRect(8, 34, 304, 77, 8, TFT_CYAN);
  for (int row = 0; row < 2; ++row) {
    for (int col = 0; col < 2; ++col) {
      tft.drawRect(28 + col * 22, 52 + row * 22, 18, 18, TFT_CYAN);
    }
  }
  drawTitle("CenterMonitor", 92, 58, 211, TFT_CYAN);
  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  int sx = 80;  // right of the 2x2 grid icon (ends x=68), inside the tile border (x<=311)
  tft.drawString("SystemMonitor", sx, 91, 2);
  sx += tft.textWidth("SystemMonitor", 2) + 10;
  drawDot(sx, 91, sys);
  sx += 16;
  tft.drawString("AIMonitor", sx, 91, 2);
  sx += tft.textWidth("AIMonitor", 2) + 10;
  drawDot(sx, 91, ai);

  drawSourceTile(8, "SystemMonitor", ICON_SYS, sys);
  drawSourceTile(164, "AIMonitor", ICON_AI, ai);
}
