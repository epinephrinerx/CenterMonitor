#include "menu_view.h"

#include <TFT_eSPI.h>
#include <math.h>

#include "app_icons.h"
#include "controls.h"
#include "ui_icons.h"
#include "ui_text.h"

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
  if (state == Src::None) {
    tft.drawSmoothRoundRect(x - 4, y - 4, 4, 4, 0, 0, TFT_DARKGREY, TFT_BLACK);
  } else {
    tft.fillSmoothCircle(x, y, 4, statusColor(state), TFT_BLACK);
  }
}

void drawTitle(const char* title, int x, int y, int maxWidth, uint16_t color) {
  const Face f = uiTextWidth(tft, title, Face::Title) <= maxWidth ? Face::Title : Face::Body;
  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(color, TFT_BLACK);
  uiDrawString(tft, title, x, y, f);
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

void drawRotate() {
  const int x = rotateBtnX(tft.width());
  const int cx = x + BTN_W / 2, cy = HEADER_H / 2;
  constexpr uint16_t track = 0x298A;  // rgb(0x2a3050), C_TRACK on the SYS page
  uiHeaderButton(tft, x, BTN_Y, BTN_W, BTN_H, track, TFT_DARKGREY, TFT_BLACK);
  uiRotateIcon(tft, cx, cy, TFT_WHITE, track);
}

void drawWifi() {
  const int x = themeBtnX(tft.width());
  const int cx = x + BTN_W / 2, cy = HEADER_H / 2;
  constexpr uint16_t track = 0x298A;
  uiHeaderButton(tft, x, BTN_Y, BTN_W, BTN_H, track, TFT_DARKGREY, TFT_BLACK);
  uiWifiIcon(tft, cx, cy, TFT_WHITE, track);
}

void drawSourceTile(int x, const char* title, const uint16_t* icon, Src state) {
  const uint16_t frame = state == Src::Live ? TFT_CYAN : TFT_DARKGREY;
  const uint16_t ink = state == Src::Live ? TFT_WHITE : TFT_DARKGREY;
  uiRoundRect(tft, x, 118, 148, 115, 8, frame, TFT_BLACK);
  drawIcon(x + (148 - APP_ICON_W) / 2, 126, icon, state != Src::Live);
  const Face f = uiTextWidth(tft, title, Face::Title) <= 140 ? Face::Title : Face::Body;
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(ink, TFT_BLACK);
  uiDrawString(tft, title, x + 74, 188, f);
  drawDot(x + 20, 208, state);
  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(ink, TFT_BLACK);
  uiDrawString(tft, statusText(state), x + 32, 208, Face::Body);
}

}  // namespace

void menuDraw(Src sys, Src ai, const char* clockText) {
  tft.fillScreen(TFT_BLACK);
  tft.setTextWrap(false);
  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  uiDrawString(tft, "CenterMonitor", 6, HEADER_H / 2, Face::Body);
  tft.setTextDatum(MR_DATUM);
  uiDrawString(tft, clockText, tft.width() - 6, HEADER_H / 2, Face::Body);
  drawRotate();
  drawWifi();

  uiRoundRect(tft, 8, 34, 304, 77, 8, TFT_CYAN, TFT_BLACK);
  for (int row = 0; row < 2; ++row) {
    for (int col = 0; col < 2; ++col) {
      tft.drawRect(28 + col * 22, 52 + row * 22, 18, 18, TFT_CYAN);
    }
  }
  drawTitle("CenterMonitor", 92, 58, 211, TFT_CYAN);
  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  int sx = 80;  // right of the 2x2 grid icon (ends x=68), inside the tile border (x<=311)
  uiDrawString(tft, "SystemMonitor", sx, 91, Face::Body);
  sx += uiTextWidth(tft, "SystemMonitor", Face::Body) + 10;
  drawDot(sx, 91, sys);
  sx += 16;
  uiDrawString(tft, "AIMonitor", sx, 91, Face::Body);
  sx += uiTextWidth(tft, "AIMonitor", Face::Body) + 10;
  drawDot(sx, 91, ai);

  drawSourceTile(8, "SystemMonitor", ICON_SYS, sys);
  drawSourceTile(164, "AIMonitor", ICON_AI, ai);
}
