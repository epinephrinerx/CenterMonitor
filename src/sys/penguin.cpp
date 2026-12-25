#include "penguin.h"

#include <cmath>
#include <cstdio>

#include "../ui_icons.h"
#include "../ui_text.h"

namespace sysv {
namespace {

constexpr uint16_t rgb(uint32_t hex) {
  return ((hex >> 8) & 0xF800) | ((hex >> 5) & 0x07E0) | ((hex >> 3) & 0x001F);
}

constexpr uint32_t dimHalf(uint32_t hex) {
  return ((((hex >> 16) & 0xFF) / 2) << 16) |
         ((((hex >> 8) & 0xFF) / 2) << 8) |
         ((hex & 0xFF) / 2);
}

const uint16_t C_PANEL = rgb(0x151a2e);
const uint16_t C_MUTED = rgb(0x8a8fa8);
const uint16_t C_INK = rgb(0xffffff);
const uint16_t C_YELLOW = rgb(0xffc400);

const uint16_t C_OUTLINE = rgb(0x0d0f1a);
const uint16_t C_NAVY = rgb(0x2b3150);
const uint16_t C_FACE = rgb(0xffffff);
const uint16_t C_BEAK = rgb(0xff8a00);
const uint16_t C_CUPS = rgb(0xff8a00);
const uint16_t C_BAND = rgb(0xffc400);
const uint16_t C_PAD = rgb(0x3a3f55);
const uint16_t C_CHEEK = rgb(0xffb3b3);
const uint16_t C_SWEAT = rgb(0x7fd0ff);
const uint16_t C_PLUS = rgb(0x4ade80);
const uint16_t C_MINUS = rgb(0xff5a5a);

constexpr float PI_F = 3.14159265f;

uint32_t ringHex(pet::Mood m) {
  switch (m) {
    case pet::Mood::Waiting:
    case pet::Mood::Asleep: return 0x8a8fa8;
    case pet::Mood::Chill: return 0x6aa8ff;
    case pet::Mood::Vibing: return 0xffc400;
    case pet::Mood::Grinding: return 0xff6ad5;
    case pet::Mood::Cooking: return 0xff8a00;
    case pet::Mood::Meltdown: return 0xff3030;
  }
  return 0xffc400;
}

void drawThickLine(TFT_eSprite& s, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                   uint16_t color) {
  s.drawLine(x0, y0, x1, y1, color);
  s.drawLine(x0, y0 + 1, x1, y1 + 1, color);
}

void drawOpenEye(TFT_eSprite& s, int32_t ex, int32_t ey) {
  s.fillCircle(ex, ey, 6, C_OUTLINE);
  s.fillCircle(ex + 2, ey - 2, 2, C_FACE);
}

void drawClosedEye(TFT_eSprite& s, int32_t ex, int32_t ey) {
  s.fillRect(ex - 6, ey - 1, 12, 2, C_OUTLINE);
}

void drawWinkEye(TFT_eSprite& s, int32_t ex, int32_t ey) {
  drawThickLine(s, ex - 6, ey + 2, ex, ey - 3, C_OUTLINE);
  drawThickLine(s, ex, ey - 3, ex + 6, ey + 2, C_OUTLINE);
}

void drawMeltdownEye(TFT_eSprite& s, int32_t ex, int32_t ey) {
  drawThickLine(s, ex - 5, ey - 5, ex + 5, ey + 5, C_OUTLINE);
  drawThickLine(s, ex - 5, ey + 5, ex + 5, ey - 5, C_OUTLINE);
}

void drawSweatDrop(TFT_eSprite& s, int32_t x, int32_t y) {
  s.fillCircle(x, y, 3, C_SWEAT);
  s.fillTriangle(x - 3, y, x + 3, y, x, y - 6, C_SWEAT);
}

}  // namespace

void drawPenguin(TFT_eSprite& s, const PenguinFx& fx, uint32_t nowMs) {
  const bool sleeping =
      (fx.mood == pet::Mood::Waiting || fx.mood == pet::Mood::Asleep);
  const float bobPeriod = sleeping ? 4000.0f : 2000.0f;
  const int32_t bob = static_cast<int32_t>(
      std::lround(2.0f * std::sin(2.0f * PI_F * (nowMs % static_cast<uint32_t>(bobPeriod)) / bobPeriod)));
  const int32_t cx = 80;
  const int32_t cy = 74 + bob;

  // พื้นสว่าง (หน้า Center) เปลี่ยนเฉพาะพื้นและป้ายในภาพ; ตัว pet คงเดิม
  const uint16_t cPanel = fx.light ? rgb(0xffffff) : C_PANEL;
  const uint16_t cWord = fx.light ? rgb(0x6b6a65) : C_INK;
  const uint16_t cZ = fx.light ? rgb(0x6b6a65) : C_MUTED;
  const uint16_t cAccent = fx.light ? rgb(0xb36b00) : C_YELLOW;
  const uint16_t cPlus = fx.light ? rgb(0x1f8a3b) : C_PLUS;
  const uint16_t cMinus = fx.light ? rgb(0xc62828) : C_MINUS;

  // 1. Fill sprite with panel
  s.fillSprite(cPanel);

  // 2. Headband
  s.fillCircle(cx, cy - 2, 50, C_OUTLINE);
  s.fillCircle(cx, cy - 2, 47, C_BAND);
  s.fillCircle(cx, cy - 2, 43, C_OUTLINE);
  s.fillRect(cx - 51, cy - 2, 103, 54, cPanel);

  // 3. Aura ring
  uint32_t ringPeriod = 4000;
  if (fx.mood == pet::Mood::Meltdown) {
    ringPeriod = 1500;
  } else if (sleeping) {
    ringPeriod = 8000;
  }
  const float phaseDeg = 360.0f * static_cast<float>(nowMs % ringPeriod) / static_cast<float>(ringPeriod);
  uint32_t hex = ringHex(fx.mood);
  if (fx.light && hex == 0xffc400) hex = 0xb36b00;  // วง Vibing บนพื้นขาว: ทั้งจุดคู่และคี่
  const uint16_t cEven = rgb(hex);
  const uint16_t cOdd = rgb(dimHalf(hex));
  for (int i = 0; i < 12; ++i) {
    const float rad = (static_cast<float>(i) * 30.0f + phaseDeg) * (PI_F / 180.0f);
    const int32_t dx = cx + static_cast<int32_t>(std::lround(60.0f * std::cos(rad)));
    const int32_t dy = cy + static_cast<int32_t>(std::lround(60.0f * std::sin(rad)));
    s.fillCircle(dx, dy, 2, (i % 2 == 0) ? cEven : cOdd);
  }

  // 4. Head
  s.fillCircle(cx, cy, 44, C_OUTLINE);
  s.fillCircle(cx, cy, 41, C_NAVY);

  // 5. Face
  s.fillEllipse(cx - 14, cy + 6, 16, 22, C_FACE);
  s.fillEllipse(cx + 14, cy + 6, 16, 22, C_FACE);
  s.fillEllipse(cx, cy + 22, 26, 16, C_FACE);

  // 6. Ear cups (left and right mirrored about cx)
  s.fillRoundRect(cx - 54, cy - 14, 14, 34, 6, C_OUTLINE);
  s.fillRoundRect(cx - 52, cy - 12, 10, 30, 5, C_CUPS);
  s.fillRoundRect(cx - 44, cy - 17, 8, 40, 4, C_PAD);

  s.fillRoundRect(cx + 41, cy - 14, 14, 34, 6, C_OUTLINE);
  s.fillRoundRect(cx + 43, cy - 12, 10, 30, 5, C_CUPS);
  s.fillRoundRect(cx + 37, cy - 17, 8, 40, 4, C_PAD);

  // 7. Cheeks
  s.fillEllipse(cx - 25, cy + 16, 6, 3, C_CHEEK);
  s.fillEllipse(cx + 25, cy + 16, 6, 3, C_CHEEK);

  // 8. Eyes
  const int32_t lex = cx - 14;
  const int32_t rex = cx + 14;
  const int32_t ey = cy + 2;

  const uint32_t mod12k = nowMs % 12000;
  const uint32_t mod4k = nowMs % 4000;

  if (sleeping) {
    drawClosedEye(s, lex, ey);
    drawClosedEye(s, rex, ey);
  } else if ((fx.mood == pet::Mood::Chill || fx.mood == pet::Mood::Vibing) &&
             mod12k >= 6000 && mod12k < 6600) {
    drawOpenEye(s, lex, ey);
    drawWinkEye(s, rex, ey);
  } else if (fx.mood == pet::Mood::Meltdown) {
    drawMeltdownEye(s, lex, ey);
    drawMeltdownEye(s, rex, ey);
  } else if (mod4k < 150) {
    drawClosedEye(s, lex, ey);
    drawClosedEye(s, rex, ey);
  } else if (fx.mood == pet::Mood::Grinding) {
    drawOpenEye(s, lex, ey);
    drawOpenEye(s, rex, ey);
    s.fillRect(lex - 7, ey - 7, 15, 6, C_FACE);
    s.fillRect(rex - 7, ey - 7, 15, 6, C_FACE);
  } else {
    drawOpenEye(s, lex, ey);
    drawOpenEye(s, rex, ey);
  }

  // Brows
  if (fx.mood == pet::Mood::Cooking || fx.mood == pet::Mood::Meltdown) {
    drawThickLine(s, lex - 10, ey - 12, lex - 3, ey - 9, C_OUTLINE);
    drawThickLine(s, rex + 10, ey - 12, rex + 3, ey - 9, C_OUTLINE);
  }

  // 9. Beak
  s.fillTriangle(cx - 8, cy + 10, cx + 8, cy + 10, cx, cy + 20, C_BEAK);
  s.drawTriangle(cx - 8, cy + 10, cx + 8, cy + 10, cx, cy + 20, C_OUTLINE);

  // 10. Badge
  s.fillSmoothRoundRect(cx + 12, cy + 28, 40, 20, 6, C_OUTLINE, C_FACE);
  uiRoundRect(s, cx + 12, cy + 28, 40, 20, 6, C_FACE, C_OUTLINE);
  s.setTextDatum(MC_DATUM);
  s.setTextColor(C_FACE, C_OUTLINE);
  uiDrawString(s, "</>", cx + 32, cy + 38, Face::Body);

  // 11. Effects
  if (fx.mood == pet::Mood::Cooking || fx.mood == pet::Mood::Meltdown) {
    const int32_t dropY1 = cy - 22 + static_cast<int32_t>((nowMs % 1200) / 100);
    drawSweatDrop(s, cx + 36, dropY1);
    if (fx.mood == pet::Mood::Meltdown) {
      const int32_t dropY2 = cy - 22 + static_cast<int32_t>(((nowMs + 600) % 1200) / 100);
      drawSweatDrop(s, cx - 36, dropY2);
    }
  }

  if (sleeping) {
    const int32_t zy = cy - 36 - static_cast<int32_t>((nowMs % 2000) / 200);
    s.setTextDatum(TL_DATUM);
    s.setTextColor(cZ, cPanel);
    uiDrawString(s, "z", cx + 40, zy, Face::Body);
  }

  if (fx.delta != 0 && fx.deltaAgeMs < 1500) {
    char buf[16];
    if (fx.delta > 0) {
      std::snprintf(buf, sizeof(buf), "+%ld", static_cast<long>(fx.delta));
    } else {
      std::snprintf(buf, sizeof(buf), "%ld", static_cast<long>(fx.delta));
    }
    s.setTextDatum(MC_DATUM);
    s.setTextColor(fx.delta > 0 ? cPlus : cMinus, cPanel);
    uiDrawString(s, buf, cx + 44, cy - 44 - static_cast<int32_t>(fx.deltaAgeMs / 150), Face::Body);
  }

  // 12. Mood label
  s.fillRect(4, 4, 3, 12, cAccent);
  s.setTextDatum(TL_DATUM);
  s.setTextColor(cWord, cPanel);
  uiDrawString(s, pet::moodWord(fx.mood), 12, 5, Face::Body);

  // 13. Rank
  if (fx.rank != nullptr && fx.rank[0] != '\0') {
    const int32_t w = uiTextWidth(s, fx.rank, Face::Body);
    uiRoundRect(s, 150 - w, 3, w + 8, 16, 3, cAccent, cPanel);
    s.setTextDatum(TR_DATUM);
    s.setTextColor(cAccent, cPanel);
    uiDrawString(s, fx.rank, 154, 4, Face::Body);
  }
}
}  // namespace sysv
