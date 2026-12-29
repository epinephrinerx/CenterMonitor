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

// Radius of the smallest dots (eye highlight, aura): never below 1.
int32_t dotR(int32_t r, pet::Scale k) {
  const int32_t v = pet::scaled(r, k);
  return v < 1 ? 1 : v;
}

void drawOpenEye(TFT_eSprite& s, int32_t ex, int32_t ey, pet::Scale k) {
  const int32_t o = pet::scaled(2, k);
  s.fillCircle(ex, ey, pet::scaled(6, k), C_OUTLINE);
  s.fillCircle(ex + o, ey - o, dotR(2, k), C_FACE);
}

void drawClosedEye(TFT_eSprite& s, int32_t ex, int32_t ey, pet::Scale k) {
  const int32_t half = pet::scaled(6, k);
  s.fillRect(ex - half, ey - pet::scaled(1, k), 2 * half, pet::scaled(2, k), C_OUTLINE);
}

void drawWinkEye(TFT_eSprite& s, int32_t ex, int32_t ey, pet::Scale k) {
  const int32_t dx = pet::scaled(6, k);
  const int32_t lo = ey + pet::scaled(2, k);
  const int32_t hi = ey - pet::scaled(3, k);
  drawThickLine(s, ex - dx, lo, ex, hi, C_OUTLINE);
  drawThickLine(s, ex, hi, ex + dx, lo, C_OUTLINE);
}

void drawMeltdownEye(TFT_eSprite& s, int32_t ex, int32_t ey, pet::Scale k) {
  const int32_t d = pet::scaled(5, k);
  drawThickLine(s, ex - d, ey - d, ex + d, ey + d, C_OUTLINE);
  drawThickLine(s, ex - d, ey + d, ex + d, ey - d, C_OUTLINE);
}

void drawSweatDrop(TFT_eSprite& s, int32_t x, int32_t y, pet::Scale k) {
  const int32_t r = pet::scaled(3, k);
  s.fillCircle(x, y, r, C_SWEAT);
  s.fillTriangle(x - r, y, x + r, y, x, y - pet::scaled(6, k), C_SWEAT);
}

// One ear cup: orange cup with a border, and the pad beside it. The right side mirrors the left.
void drawEarCup(TFT_eSprite& s, int32_t cx, int32_t cy, bool right, pet::Scale k) {
  const auto at = [&](int32_t d, int32_t w) {
    return right ? cx + pet::scaled(d, k) - w + 1 : cx - pet::scaled(d, k);
  };
  const int32_t w = pet::scaled(14, k);
  const int32_t h = pet::scaled(34, k);
  const int32_t x = at(54, w);
  const int32_t y = cy - pet::scaled(14, k);
  int32_t b = pet::scaled(2, k);
  if (b < 1) b = 1;
  const int32_t iw = w - 2 * b;
  int32_t ir = pet::scaled(5, k);
  if (ir > iw / 2) ir = iw / 2;
  s.fillRoundRect(x, y, w, h, pet::scaled(6, k), C_OUTLINE);
  s.fillRoundRect(x + b, y + b, iw, h - 2 * b, ir, C_CUPS);
  const int32_t pw = pet::scaled(8, k);
  int32_t pr = pet::scaled(4, k);
  if (pr > pw / 2) pr = pw / 2;
  s.fillRoundRect(at(44, pw), cy - pet::scaled(17, k), pw, pet::scaled(40, k), pr, C_PAD);
}

}  // namespace

void drawPenguin(TFT_eSprite& s, const PenguinFx& fx, uint32_t nowMs) {
  const bool sleeping =
      (fx.mood == pet::Mood::Waiting || fx.mood == pet::Mood::Asleep);
  const float bobPeriod = sleeping ? 4000.0f : 2000.0f;
  const int32_t bob = static_cast<int32_t>(
      std::lround(2.0f * std::sin(2.0f * PI_F * (nowMs % static_cast<uint32_t>(bobPeriod)) / bobPeriod)));
  // Everything is drawn in the top left W x H of the sprite. Offsets and radii are scaled;
  // the bob, the line width, the font and the animation travel are not.
  const pet::Scale k = fx.scale;
  const auto S = [k](int32_t v) { return pet::scaled(v, k); };
  const auto border = [&S](int32_t t) { return S(t) < 1 ? 1 : S(t); };
  const bool fullSize = S(160) == 160;
  const Face face = fullSize ? Face::Body : Face::Small;    // all text (PHASE14 §11.9)
  const int32_t w0 = S(160);
  const int32_t h0 = S(140);
  const int32_t cx = S(80);
  const int32_t cy = S(74) + bob;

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
  const int32_t bandOut = S(50);
  const int32_t bandIn = bandOut - border(3);
  const int32_t bandY = cy - S(2);
  s.fillCircle(cx, bandY, bandOut, C_OUTLINE);
  s.fillCircle(cx, bandY, bandIn, C_BAND);
  s.fillCircle(cx, bandY, bandIn - border(4), C_OUTLINE);
  s.fillRect(cx - S(51), bandY, 2 * S(51) + 1, S(54), cPanel);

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
  const float ringR = static_cast<float>(S(60));
  for (int i = 0; i < 12; ++i) {
    const float rad = (static_cast<float>(i) * 30.0f + phaseDeg) * (PI_F / 180.0f);
    const int32_t dx = cx + static_cast<int32_t>(std::lround(ringR * std::cos(rad)));
    const int32_t dy = cy + static_cast<int32_t>(std::lround(ringR * std::sin(rad)));
    s.fillCircle(dx, dy, dotR(2, k), (i % 2 == 0) ? cEven : cOdd);
  }

  // 4. Head
  const int32_t headOut = S(44);
  s.fillCircle(cx, cy, headOut, C_OUTLINE);
  s.fillCircle(cx, cy, headOut - border(3), C_NAVY);

  // 5. Face
  s.fillEllipse(cx - S(14), cy + S(6), S(16), S(22), C_FACE);
  s.fillEllipse(cx + S(14), cy + S(6), S(16), S(22), C_FACE);
  s.fillEllipse(cx, cy + S(22), S(26), S(16), C_FACE);

  // 6. Ear cups (left and right mirrored about cx)
  drawEarCup(s, cx, cy, false, k);
  drawEarCup(s, cx, cy, true, k);

  // 7. Cheeks
  s.fillEllipse(cx - S(25), cy + S(16), S(6), S(3), C_CHEEK);
  s.fillEllipse(cx + S(25), cy + S(16), S(6), S(3), C_CHEEK);

  // 8. Eyes
  const int32_t lex = cx - S(14);
  const int32_t rex = cx + S(14);
  const int32_t ey = cy + S(2);

  const uint32_t mod12k = nowMs % 12000;
  const uint32_t mod4k = nowMs % 4000;

  if (sleeping) {
    drawClosedEye(s, lex, ey, k);
    drawClosedEye(s, rex, ey, k);
  } else if ((fx.mood == pet::Mood::Chill || fx.mood == pet::Mood::Vibing) &&
             mod12k >= 6000 && mod12k < 6600) {
    drawOpenEye(s, lex, ey, k);
    drawWinkEye(s, rex, ey, k);
  } else if (fx.mood == pet::Mood::Meltdown) {
    drawMeltdownEye(s, lex, ey, k);
    drawMeltdownEye(s, rex, ey, k);
  } else if (mod4k < 150) {
    drawClosedEye(s, lex, ey, k);
    drawClosedEye(s, rex, ey, k);
  } else if (fx.mood == pet::Mood::Grinding) {
    drawOpenEye(s, lex, ey, k);
    drawOpenEye(s, rex, ey, k);
    const int32_t lid = S(7);
    s.fillRect(lex - lid, ey - lid, 2 * lid + 1, S(6), C_FACE);
    s.fillRect(rex - lid, ey - lid, 2 * lid + 1, S(6), C_FACE);
  } else {
    drawOpenEye(s, lex, ey, k);
    drawOpenEye(s, rex, ey, k);
  }

  // Brows
  if (fx.mood == pet::Mood::Cooking || fx.mood == pet::Mood::Meltdown) {
    drawThickLine(s, lex - S(10), ey - S(12), lex - S(3), ey - S(9), C_OUTLINE);
    drawThickLine(s, rex + S(10), ey - S(12), rex + S(3), ey - S(9), C_OUTLINE);
  }

  // 9. Beak
  s.fillTriangle(cx - S(8), cy + S(10), cx + S(8), cy + S(10), cx, cy + S(20), C_BEAK);
  s.drawTriangle(cx - S(8), cy + S(10), cx + S(8), cy + S(10), cx, cy + S(20), C_OUTLINE);

  // 10. Badge
  int32_t bw = S(40);
  int32_t bh = S(20);
  if (!fullSize) {    // the font is not scaled, so the box must still hold the text
    const int32_t need = uiTextWidth(s, "</>", face) + 8;
    const int32_t minH = uiFontHeight(s, face) + 4;
    if (bw < need) bw = need;
    if (bh < minH) bh = minH;
  }
  const int32_t bx = cx + S(12) + bw > w0 ? w0 - bw : cx + S(12);
  const int32_t by = cy + S(28) + bh > h0 ? h0 - bh : cy + S(28);
  s.fillSmoothRoundRect(bx, by, bw, bh, S(6), C_OUTLINE, C_FACE);
  uiRoundRect(s, bx, by, bw, bh, S(6), C_FACE, C_OUTLINE);
  s.setTextDatum(MC_DATUM);
  s.setTextColor(C_FACE, C_OUTLINE);
  uiDrawString(s, "</>", bx + bw / 2, by + bh / 2, face);

  // 11. Effects
  if (fx.mood == pet::Mood::Cooking || fx.mood == pet::Mood::Meltdown) {
    const int32_t dropY1 = cy - S(22) + static_cast<int32_t>((nowMs % 1200) / 100);
    drawSweatDrop(s, cx + S(36), dropY1, k);
    if (fx.mood == pet::Mood::Meltdown) {
      const int32_t dropY2 = cy - S(22) + static_cast<int32_t>(((nowMs + 600) % 1200) / 100);
      drawSweatDrop(s, cx - S(36), dropY2, k);
    }
  }

  if (sleeping) {
    int32_t zy = cy - S(36) - static_cast<int32_t>((nowMs % 2000) / 200);
    if (!fullSize && zy < 17) zy = 17;    // stay below the rank box
    s.setTextDatum(TL_DATUM);
    s.setTextColor(cZ, cPanel);
    uiDrawString(s, "z", cx + S(40), zy, face);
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
    int32_t py = cy - S(44) - static_cast<int32_t>(fx.deltaAgeMs / 150);
    if (!fullSize && py < 20) py = 20;    // stay below the rank box
    uiDrawString(s, buf, cx + S(44), py, face);
  }

  // 12. Mood label
  s.fillRect(4, 4, 3, S(12), cAccent);
  s.setTextDatum(TL_DATUM);
  s.setTextColor(cWord, cPanel);
  uiDrawString(s, pet::moodWord(fx.mood), fullSize ? 12 : 10, fullSize ? 5 : 4, face);

  // 13. Rank
  if (fx.rank != nullptr && fx.rank[0] != '\0') {
    const int32_t w = uiTextWidth(s, fx.rank, face);
    uiRoundRect(s, w0 - 10 - w, 3, w + 8, fullSize ? 16 : 13, 3, cAccent, cPanel);
    s.setTextDatum(TR_DATUM);
    s.setTextColor(cAccent, cPanel);
    uiDrawString(s, fx.rank, w0 - 6, 4, face);
  }
}
}  // namespace sysv
