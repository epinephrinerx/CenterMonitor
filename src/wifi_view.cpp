#include "wifi_view.h"

#include <TFT_eSPI.h>
#include <cstring>
#include "controls.h"

extern TFT_eSPI tft;

namespace {
char drawn[8][96]{};

void row(unsigned slot, int y, const char* text, bool full) {
  if (!full && !strcmp(drawn[slot], text)) return;
  strlcpy(drawn[slot], text, sizeof drawn[slot]);
  char fitted[96]; strlcpy(fitted, text, sizeof fitted);
  size_t n = strlen(fitted);
  while (n && tft.textWidth(fitted, 2) > 304) fitted[--n] = 0;
  tft.fillRect(8, y, 304, 18, TFT_BLACK);
  tft.setTextDatum(TL_DATUM); tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.drawString(fitted, 8, y, 2);
}

void button(int x, int w, const char* label) {
  tft.fillRoundRect(x, 190, w, 43, 6, TFT_BLACK);
  tft.drawRoundRect(x, 190, w, 43, 6, TFT_DARKGREY);
  tft.setTextDatum(MC_DATUM); tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.drawString(label, x + w / 2, 211, 2);
}

void start(bool full) {
  tft.setTextPadding(0); tft.setTextWrap(false);
  if (full) { tft.fillScreen(TFT_BLACK); memset(drawn, 0, sizeof drawn); }
}

const char* stateText(wifictl::State state) {
  switch (state) {
    case wifictl::State::Connecting: return "Connecting";
    case wifictl::State::Connected: return "Connected";
    case wifictl::State::Failed: return "Failed";
    case wifictl::State::Portal: return "Setup mode";
    default: return "Not set";
  }
}
}  // namespace

void wifiDraw(wifictl::State state, const char* ssid, const char* ip, int rssi,
              const char* data, const char* clock, bool tapAgain, bool full) {
  start(full);
  if (full) {
    tft.setTextDatum(ML_DATUM); tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawString("WiFi", 30, HEADER_H / 2, 2);
    tft.drawLine(5, 13, 12, 6, TFT_WHITE); tft.drawLine(12, 6, 19, 13, TFT_WHITE);
    tft.drawRect(7, 12, 11, 10, TFT_WHITE); tft.fillRect(11, 16, 3, 6, TFT_BLACK);
    const int x = rotateBtnX(tft.width()), cx = x + BTN_W / 2, cy = HEADER_H / 2;
    tft.drawRoundRect(x, BTN_Y, BTN_W, BTN_H, 4, TFT_DARKGREY);
    tft.drawCircle(cx, cy, 6, TFT_WHITE);
    tft.fillRect(cx + 1, cy - 7, 7, 7, TFT_BLACK);
    tft.fillTriangle(cx + 1, cy - 7, cx + 7, cy - 7, cx + 5, cy - 1, TFT_WHITE);
    tft.drawFastHLine(0, HEADER_H, tft.width(), TFT_DARKGREY);
    button(8, 148, "Setup mode");
  }
  if (full || strcmp(drawn[6], clock)) {
    strlcpy(drawn[6], clock, sizeof drawn[6]);
    tft.fillRect(tft.width() - CLOCK_W - 10, 0, CLOCK_W + 10, HEADER_H, TFT_BLACK);
    tft.setTextDatum(MR_DATUM); tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawString(clock, tft.width() - 6, HEADER_H / 2, 2);
  }
  char value[96];
  snprintf(value, sizeof value, "Status  %s", stateText(state)); row(0, 36, value, full);
  snprintf(value, sizeof value, "SSID  %s", ssid[0] ? ssid : "-"); row(1, 58, value, full);
  snprintf(value, sizeof value, "IP  %s", ip); row(2, 80, value, full);
  if (state == wifictl::State::Connected) snprintf(value, sizeof value, "Signal  %d dBm", rssi);
  else strlcpy(value, "Signal  -", sizeof value);
  row(3, 102, value, full);
  snprintf(value, sizeof value, "Data  %s", data); row(4, 124, value, full);
  const char* label = tapAgain ? "Tap again" : "Forget WiFi";
  if (full || strcmp(drawn[7], label)) {
    strlcpy(drawn[7], label, sizeof drawn[7]); button(164, 148, label);
  }
}

void wifiSetupDraw(const char* apPass, const char* result, uint32_t remaining, bool full) {
  start(full);
  char value[96];
  row(0, 36, "Join WiFi: CenterMonitor-Setup", full);
  snprintf(value, sizeof value, "Password: %s", apPass); row(1, 58, value, full);
  row(2, 80, "Open http://192.168.4.1", full);
  row(3, 112, result, full);
  snprintf(value, sizeof value, "%lu:%02lu", static_cast<unsigned long>(remaining / 60),
           static_cast<unsigned long>(remaining % 60));
  row(4, 146, value, full);
  if (full) button(8, 304, "Cancel");
}
