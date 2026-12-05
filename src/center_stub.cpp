#include "center_stub.h"

#include <TFT_eSPI.h>

#include "controls.h"

extern TFT_eSPI tft;

void centerDraw(const char* clock) {
  tft.fillScreen(TFT_BLACK);
  tft.setTextWrap(false);
  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.drawString("CenterMonitor", 30, HEADER_H / 2, 2);
  tft.drawLine(5, 13, 12, 6, TFT_WHITE);
  tft.drawLine(12, 6, 19, 13, TFT_WHITE);
  tft.drawRect(7, 12, 11, 10, TFT_WHITE);
  tft.fillRect(11, 16, 3, 6, TFT_BLACK);

  const int x = rotateBtnX(tft.width());
  tft.drawRoundRect(x, BTN_Y, BTN_W, BTN_H, 4, TFT_DARKGREY);
  tft.setTextDatum(MC_DATUM);
  tft.drawString("R", x + BTN_W / 2, HEADER_H / 2, 2);
  tft.setTextDatum(MR_DATUM);
  tft.drawString(clock, tft.width() - 6, HEADER_H / 2, 2);
  tft.drawFastHLine(0, HEADER_H, tft.width(), TFT_DARKGREY);

  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.drawString("Coming soon", tft.width() / 2, tft.height() / 2, 4);
}
