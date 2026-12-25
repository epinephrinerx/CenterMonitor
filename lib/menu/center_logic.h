// ตรรกะล้วนของหน้า Center: พื้นที่แตะ การนำทาง และธีม (spec เฟส 10 §2.3, §3, §6.1)
// ห้าม include Arduino.h / TFT_eSPI.h: เทสต์ native ได้
#pragma once
#include <stdint.h>

// ---------- พื้นที่แตะหน้า Center (R-CM-014) ----------
enum class CenterHit : uint8_t { None, Theme, Wifi, Rotate, Pet, System, Ai };
CenterHit centerHit(int x, int y, int screenW);

// ---------- การนำทาง (R-CM-014, R-CM-016) ----------
enum class Page : uint8_t { Center, System, Ai, Wifi };
struct Nav {
  Page wifiBack = Page::Center;
};
void navEnter(Nav& n, Page from, Page to);  // บันทึกหน้าที่มา ก่อนเปลี่ยนหน้า
Page navHome(const Nav& n, Page current);   // ปลายทางของปุ่ม Home บน current

// ---------- ธีมหน้า Center (R-CM-017): 0–3, ค่าอื่นถือเป็น 0 ----------
uint8_t centerThemeNext(uint8_t t);
uint8_t centerThemeSanitize(uint8_t stored);
bool centerLeftLight(uint8_t t);
bool centerRightLight(uint8_t t);
