#include "center_logic.h"

#include "controls.h"

CenterHit centerHit(int x, int y, int screenW) {
  if (x < 0 || x >= screenW || y < 0) return CenterHit::None;
  if (y <= HEADER_H + BTN_HIT_BELOW) {
    // 3 ปุ่มของหน้า Center เอง: WiFi อยู่ช่อง pause (ไม่เรียก headerHit)
    const int r = rotateBtnX(screenW), t = themeBtnX(screenW), w = pauseBtnX(screenW);
    const int g = BTN_GAP / 2;
    if (x >= r - g && x <= r + BTN_W + BTN_HIT_SLACK) return CenterHit::Rotate;
    if (x >= t - g && x < r - g) return CenterHit::Theme;
    if (x >= w - BTN_HIT_SLACK && x < t - g) return CenterHit::Wifi;
    return CenterHit::None;
  }
  if (x >= 2 && x <= 129 && y >= 31 && y <= 142) return CenterHit::Pet;
  if (x >= 134 && x <= 317) {
    if (y >= 30 && y <= 123) return CenterHit::System;
    if (y >= 124 && y <= 239) return CenterHit::Ai;
  }
  return CenterHit::None;
}

void navEnter(Nav& n, Page from, Page to) {
  if (from == to) return;
  if (to == Page::Wifi) n.wifiBack = from;
}

Page navHome(const Nav& n, Page current) {
  return current == Page::Wifi ? n.wifiBack : Page::Center;
}

uint8_t centerThemeSanitize(uint8_t stored) { return stored > 3 ? 0 : stored; }

uint8_t centerThemeNext(uint8_t t) { return (centerThemeSanitize(t) + 1) % 4; }

bool centerLeftLight(uint8_t t) {
  const uint8_t s = centerThemeSanitize(t);
  return s == 0 || s == 2;
}

bool centerRightLight(uint8_t t) {
  const uint8_t s = centerThemeSanitize(t);
  return s == 1 || s == 2;
}
