#include "wifi_view.h"

#include <TFT_eSPI.h>
#include <cstring>
#include "controls.h"
#include "ui_icons.h"
#include "ui_text.h"

extern TFT_eSPI tft;

namespace {
char drawn[8][96]{};

void row(unsigned slot, int y, const char* text, bool full) {
  if (!full && !strcmp(drawn[slot], text)) return;
  strlcpy(drawn[slot], text, sizeof drawn[slot]);
  char fitted[96]; strlcpy(fitted, text, sizeof fitted);
  size_t n = strlen(fitted);
  while (n && uiTextWidth(tft, fitted, Face::Body) > 304) fitted[--n] = 0;
  tft.fillRect(8, y, 304, uiFontHeight(tft, Face::Body), TFT_BLACK);
  tft.setTextDatum(TL_DATUM); tft.setTextColor(TFT_WHITE, TFT_BLACK);
  uiDrawString(tft, fitted, 8, y, Face::Body);
}

void button(int x, int w, const char* label) {
  tft.fillSmoothRoundRect(x, 178, w, 44, 6, TFT_BLACK, TFT_BLACK);
  uiRoundRect(tft, x, 178, w, 44, 6, TFT_DARKGREY, TFT_BLACK);
  tft.setTextDatum(MC_DATUM); tft.setTextColor(TFT_WHITE, TFT_BLACK);
  uiDrawString(tft, label, x + w / 2, 200, Face::Body);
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
void footer(const char* date, bool full) {
  if (!full && !strcmp(drawn[5], date)) return;
  strlcpy(drawn[5], date, sizeof drawn[5]);
  uiFooterDate(tft, footY(tft.height()), date, TFT_DARKGREY, TFT_BLACK);
}
}  // namespace

void wifiDraw(wifictl::State state, const char* ssid, const char* ip, int rssi,
              const char* data, const char* clock, bool tapAgain, bool full,
              const char* date) {
  start(full);
  if (full) {
    tft.setTextDatum(ML_DATUM); tft.setTextColor(TFT_WHITE, TFT_BLACK);
    uiDrawString(tft, "WiFi", 6, HEADER_H / 2, Face::Body);
    for (int i = 0; i < HDR_WIFI_N; i++) {
      const int x = hdrBtnX(tft.width(), HDR_WIFI_N, i), cx = x + BTN_W / 2, cy = HEADER_H / 2;
      constexpr uint16_t track = 0x298A;
      uiHeaderButton(tft, x, BTN_Y, BTN_W, BTN_H, track, TFT_DARKGREY, TFT_BLACK);
      if (HDR_WIFI[i] == HdrBtn::Home) uiHomeIcon(tft, cx, cy, TFT_WHITE, track);
      else uiRotateIcon(tft, cx, cy, TFT_WHITE, track);
    }
    tft.drawFastHLine(0, HEADER_H, tft.width(), TFT_DARKGREY);
    button(8, 148, "Setup mode");
  }
  if (full || strcmp(drawn[6], clock)) {
    strlcpy(drawn[6], clock, sizeof drawn[6]);
    tft.fillRect(tft.width() - CLOCK_W - 10, 0, CLOCK_W + 10, HEADER_H, TFT_BLACK);
    tft.setTextDatum(MR_DATUM); tft.setTextColor(TFT_WHITE, TFT_BLACK);
    uiDrawString(tft, clock, tft.width() - 6, HEADER_H / 2, Face::Body);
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
  footer(date, full);
}

void wifiSetupDraw(const char* apPass, const char* result, uint32_t remaining, bool full,
                   const char* date) {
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
  footer(date, full);
}
