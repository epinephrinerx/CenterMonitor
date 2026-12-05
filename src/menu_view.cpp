#include "menu_view.h"

#include <TFT_eSPI.h>

#include "ai/logos.h"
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

void drawPenguin(int x, int y) {
  tft.fillEllipse(x, y, 17, 21, TFT_DARKGREY);
  tft.fillEllipse(x, y + 4, 11, 15, TFT_WHITE);
  tft.fillCircle(x - 5, y - 8, 4, TFT_WHITE);
  tft.fillCircle(x + 5, y - 8, 4, TFT_WHITE);
  tft.fillCircle(x - 5, y - 8, 1, TFT_BLACK);
  tft.fillCircle(x + 5, y - 8, 1, TFT_BLACK);
  tft.fillTriangle(x - 4, y - 4, x + 4, y - 4, x, y + 1, TFT_ORANGE);
  tft.fillEllipse(x - 8, y + 21, 7, 3, TFT_ORANGE);
  tft.fillEllipse(x + 8, y + 21, 7, 3, TFT_ORANGE);
}

void drawClaude(int x, int y) {
  // Scale the original 20 px alpha logo to the menu's 40 px icon.
  for (int i = 0; i < 400; ++i) {
    uint8_t alpha = pgm_read_byte(&LOGO_CLAUDE_20_A[i]);
    if (!alpha) continue;
    uint16_t color = pgm_read_word(&LOGO_CLAUDE_20_C[i]);
    if (alpha != 255) color = tft.alphaBlend(alpha, color, TFT_BLACK);
    tft.fillRect(x + (i % 20) * 2, y + (i / 20) * 2, 2, 2, color);
  }
}

void drawRotate() {
  const int x = rotateBtnX(tft.width());
  const int cx = x + BTN_W / 2, cy = HEADER_H / 2;
  tft.drawRoundRect(x, BTN_Y, BTN_W, BTN_H, 4, TFT_DARKGREY);
  tft.setTextDatum(MC_DATUM);
  tft.drawCircle(cx, cy, 6, TFT_WHITE);
  tft.fillRect(cx + 1, cy - 7, 7, 7, TFT_BLACK);
  tft.fillTriangle(cx + 1, cy - 7, cx + 7, cy - 7, cx + 5, cy - 1, TFT_WHITE);
}

void drawSourceTile(int x, const char* title, Src state) {
  const uint16_t frame = state == Src::Live ? TFT_CYAN : TFT_DARKGREY;
  const uint16_t ink = state == Src::Live ? TFT_WHITE : TFT_DARKGREY;
  tft.drawRoundRect(x, 118, 148, 115, 8, frame);
  drawTitle(title, x + 52, 156, 88, ink);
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

  tft.drawRoundRect(8, 34, 304, 77, 8, TFT_CYAN);
  for (int row = 0; row < 2; ++row) {
    for (int col = 0; col < 2; ++col) {
      tft.drawRect(28 + col * 22, 52 + row * 22, 18, 18, TFT_CYAN);
    }
  }
  drawTitle("CenterMonitor", 92, 58, 211, TFT_CYAN);
  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.drawString("System", 94, 91, 2);
  drawDot(151, 91, sys);
  tft.drawString("AI", 176, 91, 2);
  drawDot(203, 91, ai);

  drawSourceTile(8, "System", sys);
  drawPenguin(32, 156);
  drawSourceTile(164, "AI", ai);
  drawClaude(174, 136);
}
