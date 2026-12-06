// Phase 1 screen: header, hazard stripe, status panel, pet area (drawn by
// petView), message box and footer. Colours are RGB888 from §6 converted with
// AIMonitor's rgb() helper.

#include "ui.h"

#include <Arduino.h>
#include <TFT_eSPI.h>

#include <cmath>
#include <cstdio>
#include <cstring>

#include "diag_view.h"
#include "feed.h"
#include "fmt.h"
#include "pet_view.h"

extern TFT_eSPI tft;

namespace sysv {
namespace {

constexpr uint16_t rgb(uint32_t hex) {
  return ((hex >> 8) & 0xF800) | ((hex >> 5) & 0x07E0) | ((hex >> 3) & 0x001F);
}
const uint16_t C_BG = rgb(0x0b0b14);
const uint16_t C_PANEL = rgb(0x151a2e);
const uint16_t C_YELLOW = rgb(0xffc400);
const uint16_t C_ORANGE = rgb(0xff8a00);
const uint16_t C_INK = rgb(0xffffff);
const uint16_t C_MUTED = rgb(0x8a8fa8);
const uint16_t C_BLUE = rgb(0x6aa8ff);
const uint16_t C_MAGENTA = rgb(0xff3d7f);
const uint16_t C_TRACK = rgb(0x2a3050);
const uint16_t C_FILL = rgb(0x7fd0ff);
const uint16_t C_FILL_HOT = rgb(0xff5a5a);

struct Area { int x, y, w, h; };
constexpr Area A_PET = {0, 30, 160, 140};
constexpr Area A_STATUS = {162, 30, 158, 140};
constexpr Area A_MSG = {0, 172, 320, 52};
constexpr Area A_HEAD = {0, 0, 320, 24};
constexpr Area A_FOOT = {0, 226, 320, 14};
constexpr Area A_HAZARD = {0, 24, 320, 6};

constexpr int MSG_MAX = 200;          // bytes kept of hud.message
constexpr int MSG_INNER_W = A_MSG.w - 8;

// Rotate button (§6.1a). The hit rect is in screen coordinates of the current
// rotation: the header sprite starts at (0, 0) in both landscape rotations, so
// the button stays next to the clock after a flip.
constexpr Area A_BTN = {194, 2, 28, 20};
constexpr int BTN_HIT_X0 = 184, BTN_HIT_X1 = 231, BTN_HIT_Y1 = 23;
constexpr int AURA_X = 78;            // AURA number starts after the label
constexpr int AURA_MAX_RIGHT = 190;   // AURA + labels stay left of this

TFT_eSprite sPet(&tft);
TFT_eSprite sStatus(&tft);
TFT_eSprite sMsg(&tft);
TFT_eSprite sHead(&tft);
TFT_eSprite sFoot(&tft);

bool okPet = false;
bool okStatus = false;
bool okMsg = false;
bool okHead = false;
bool okFoot = false;

feed::Live g_live;
feed::Link g_link = feed::Link::Waiting;
int64_t g_epoch = 0;
bool g_clock = false;
PetHud g_hud;

bool g_headDirty = true;
bool g_statusDirty = true;
bool g_rotDirty = false;  // rotation happened: redraw every area on the next tick (§6.1a)

bool g_diagMode = false;
uint8_t g_diagSubPage = 0;
const feed::Diag* g_diag = nullptr;

char g_msgText[MSG_MAX];
char g_msgLine1[MSG_MAX];
char g_msgLine2[MSG_MAX];
bool g_msgMore = false;
uint32_t g_msgStart = 0;
bool g_cursorDrawn = false;
int g_msgMinute = -1;

// --- sprites -------------------------------------------------------------

void drawMemMarker(const Area& a) {
  tft.fillRect(a.x, a.y, a.w, a.h, C_BG);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(TFT_RED, C_BG);
  tft.drawString("MEM", a.x + a.w / 2, a.y + a.h / 2, 2);
}

bool allocArea(TFT_eSprite& s, const Area& a, uint8_t depth, const char* name) {
  s.setColorDepth(depth);
  if (s.createSprite(a.w, a.h) != nullptr) return true;
  s.deleteSprite();
  s.setColorDepth(8);
  if (s.createSprite(a.w, a.h) != nullptr) return true;

  Serial.printf("# err sprite %s\n", name);
  // The visible screen draws MEM markers from redrawAll().
  return false;
}

// --- pieces --------------------------------------------------------------

void drawHazard() {
  for (int y = 0; y < A_HAZARD.h; ++y) {
    for (int x = 0; x < A_HAZARD.w; ++x) {
      const bool yellow = ((x + y) % 12) < 6;
      tft.drawPixel(A_HAZARD.x + x, A_HAZARD.y + y, yellow ? C_YELLOW : TFT_BLACK);
    }
  }
}

// Rotate arrow: an almost-full arc with a clockwise arrowhead (AIMonitor's
// drawRotateIcon, recoloured for the header button).
void drawRotateIcon(TFT_eSprite& s, int cx, int cy, uint16_t color,
                    uint16_t bg) {
  constexpr int r = 7;
  constexpr uint32_t END_ANGLE = 320;  // TFT_eSPI: 0° = 6 o'clock, clockwise
  s.drawSmoothArc(cx, cy, r, r - 2, 40, END_ANGLE, color, bg, false);

  const float a = static_cast<float>(END_ANGLE) * DEG_TO_RAD;
  const int tipX = cx - static_cast<int>(lroundf(r * sinf(a))) + 1;
  const int tipY = cy + static_cast<int>(lroundf(r * cosf(a)));
  const int dx = static_cast<int>(lroundf(-cosf(a) * 4.0f));
  const int dy = static_cast<int>(lroundf(-sinf(a) * 4.0f));
  const int nx = -dy;
  const int ny = dx;
  s.fillTriangle(tipX + dx, tipY + dy, tipX + nx, tipY + ny, tipX - nx,
                 tipY - ny, color);
}

void drawHeader() {
  if (!okHead) return;
  TFT_eSprite& s = sHead;
  s.fillSprite(C_BG);
  s.setTextWrap(false);

  s.drawLine(5, 10, 12, 3, C_YELLOW);
  s.drawLine(12, 3, 19, 10, C_YELLOW);
  s.drawRect(7, 9, 11, 10, C_YELLOW);
  s.fillRect(11, 13, 3, 6, C_BG);

  s.fillRect(26, 2, 47, 20, C_YELLOW);
  s.setTextDatum(MC_DATUM);
  s.setTextColor(TFT_BLACK, C_YELLOW);
  s.drawString("sys//pet", 49, 12, 1);

  char aura[16];
  feed::fmtThousands(g_hud.aura, aura, sizeof aura);
  if (AURA_X + s.textWidth(aura, 4) > AURA_MAX_RIGHT) std::strcpy(aura, "--");
  const int numW = s.textWidth(aura, 4);
  s.setTextDatum(ML_DATUM);
  s.setTextColor(C_INK, C_BG);
  s.drawString(aura, AURA_X, 12, 4);

  char lv[16];
  if (g_hud.level > 0) std::snprintf(lv, sizeof lv, "Lv%d", g_hud.level);
  else std::strcpy(lv, "Lv-");
  const int labelW = s.textWidth("AURA", 1) > s.textWidth(lv, 1)
                         ? s.textWidth("AURA", 1)
                         : s.textWidth(lv, 1);
  if (AURA_X + numW + 3 + labelW <= AURA_MAX_RIGHT) {
    const int lx = AURA_X + numW + 3;
    s.setTextDatum(TL_DATUM);
    s.setTextColor(C_YELLOW, C_BG);
    s.drawString("AURA", lx, 2, 1);
    s.drawString(lv, lx, 12, 1);
  }

  // Rotate button, drawn after AURA so it stays on top if AURA runs long.
  s.fillRoundRect(A_BTN.x, A_BTN.y, A_BTN.w, A_BTN.h, 4, C_TRACK);
  s.drawRoundRect(A_BTN.x, A_BTN.y, A_BTN.w, A_BTN.h, 4, C_YELLOW);
  drawRotateIcon(s, A_BTN.x + A_BTN.w / 2, A_BTN.y + A_BTN.h / 2, C_YELLOW,
                 C_TRACK);

  char hhmm[12];
  char ss[4];
  if (g_clock) {
    feed::fmtClock(g_epoch, hhmm, sizeof hhmm, ss, sizeof ss);
  } else {
    std::strcpy(hhmm, "--:--");
    std::strcpy(ss, "--");
  }
  s.setTextDatum(MR_DATUM);
  s.setTextColor(C_INK, C_BG);
  s.drawString(hhmm, 298, 12, 4);
  s.setTextDatum(BL_DATUM);
  s.setTextColor(C_MUTED, C_BG);
  s.drawString(ss, 301, 22, 2);

  s.pushSprite(A_HEAD.x, A_HEAD.y);
}

// One CPU/GPU block of the status panel. `y` is the line 1 label top (§6.3a).
void drawBlock(TFT_eSprite& s, int y, const char* label, const char* name,
               int32_t temp, const char* aux, uint16_t auxColor, int32_t load,
               bool lost) {
  const uint16_t cInk = lost ? C_MUTED : C_INK;
  const uint16_t cYel = lost ? C_MUTED : C_YELLOW;

  // 1. Line 1: label + short name
  s.setTextDatum(TL_DATUM);
  s.setTextColor(cYel);
  s.drawString(label, 4, y, 2);
  s.setTextColor(C_MUTED);
  s.drawString(name, 4 + s.textWidth(label, 2) + 4, y + 6, 1);

  // 2. Line 2 digits (font 4, transparent)
  char tempTxt[16];
  feed::fmtInt(temp, tempTxt, sizeof tempTxt);
  s.setTextDatum(TL_DATUM);
  s.setTextColor(cInk);
  s.drawString(tempTxt, 4, y + 15, 4);

  char loadTxt[16];
  feed::fmtInt(load, loadTxt, sizeof loadTxt);
  s.setTextDatum(TR_DATUM);
  s.setTextColor(cInk);
  s.drawString(loadTxt, 144, y + 15, 4);

  // 3. Units (font 2, transparent) and clock/power (font 1, transparent)
  if (std::strcmp(tempTxt, "--") != 0) {
    const int degX = 4 + s.textWidth(tempTxt, 4) + 5;
    s.fillCircle(degX + 2, y + 22, 2, cInk);
    s.setTextDatum(TL_DATUM);
    s.setTextColor(cInk);
    s.drawString("C", degX + 5, y + 18, 2);
  }
  if (std::strcmp(loadTxt, "--") != 0) {
    s.setTextDatum(TL_DATUM);
    s.setTextColor(cInk);
    s.drawString("%", 145, y + 18, 2);
  }

  // Clock/power sits TR_DATUM at x 106. Skip if load digits would come within 2 px.
  const int loadLeft = 144 - s.textWidth(loadTxt, 4);
  if (loadLeft - 2 >= 106) {
    s.setTextDatum(TR_DATUM);
    s.setTextColor(auxColor);
    s.drawString(aux, 106, y + 26, 1);
  }

  // 4. Bar (h 4, x 4..153)
  s.fillRect(4, y + 35, 150, 4, C_TRACK);
  if (load != feed::NO_INT) {
    const int pct = load < 0 ? 0 : (load > 100 ? 100 : load);
    const int w = pct * 150 / 100;
    if (w > 0) s.fillRect(4, y + 35, w, 4, pct >= 85 ? C_FILL_HOT : C_FILL);
  }
  s.setTextDatum(TL_DATUM);
}

void drawMemRow(TFT_eSprite& s, int y, int barY, const char* label,
                float usedGb, float totalGb, uint16_t cInk) {
  s.setTextDatum(TL_DATUM);
  s.setTextColor(C_MUTED);
  s.drawString(label, 4, y, 2);

  char used[24];
  feed::fmtUsedTotal(usedGb, totalGb, used, sizeof used);
  s.setTextColor(cInk);
  s.drawString(used, 46, y, 2);

  if (std::strcmp(used, "--") != 0) {
    const int unitX = 46 + s.textWidth(used, 2);
    if (unitX + s.textWidth(" GB", 2) <= 157) {
      s.setTextColor(C_MUTED);
      s.drawString(" GB", unitX, y, 2);
    }
  }

  s.fillRect(4, barY, 150, 4, C_TRACK);
  const float ratio = feed::usedRatio(usedGb, totalGb);
  if (std::isfinite(ratio)) {
    const int w = static_cast<int>(ratio * 150.0f + 0.5f);
    if (w > 0) s.fillRect(4, barY, w, 4, C_FILL);
  }
}

void drawStatus() {
  if (!okStatus) return;
  TFT_eSprite& s = sStatus;
  const bool lost = g_link == feed::Link::Lost;
  const uint16_t cInk = lost ? C_MUTED : C_INK;

  s.fillSprite(C_PANEL);
  s.setTextWrap(false);
  s.drawRect(0, 0, A_STATUS.w, A_STATUS.h, C_TRACK);

  s.fillRect(2, 2, 60, 15, C_YELLOW);
  s.setTextDatum(MC_DATUM);
  s.setTextColor(TFT_BLACK, C_YELLOW);
  s.drawString("STATUS", 32, 9, 2);

  char lv[16];
  if (g_hud.level > 0) std::snprintf(lv, sizeof lv, "Lv.%d", g_hud.level);
  else std::strcpy(lv, "Lv.-");
  s.setTextDatum(MR_DATUM);
  s.setTextColor(cInk, C_PANEL);
  s.drawString(lv, 154, 10, 2);
  s.drawFastHLine(0, 16, A_STATUS.w, C_YELLOW);

  char name[24];
  feed::shortCpuName(g_live.cpu_name, name, sizeof name);
  char aux[48];
  feed::fmtFixed(g_live.cpu_clock_ghz, 2, aux, sizeof aux);
  if (std::strcmp(aux, "--") != 0 && std::strlen(aux) + 1 < sizeof aux)
    std::strcat(aux, "G");
  drawBlock(s, 17, "CPU", name, g_live.cpu_temp, aux,
            lost ? C_MUTED : C_BLUE, g_live.cpu, lost);

  feed::shortGpuName(g_live.gpu_name, name, sizeof name);
  feed::fmtFixed(g_live.gpu_power_w, 0, aux, sizeof aux);
  if (std::strcmp(aux, "--") != 0 && std::strlen(aux) + 1 < sizeof aux)
    std::strcat(aux, "W");
  drawBlock(s, 56, "GPU", name, g_live.gpu_temp, aux,
            lost ? C_MUTED : C_MAGENTA, g_live.gpu, lost);

  drawMemRow(s, 96, 113, "RAM", g_live.ram_used_gb, g_live.ram_total_gb, cInk);
  drawMemRow(s, 118, 135, "VRAM", g_live.vram_used_gb, g_live.vram_total_gb,
             cInk);

  s.pushSprite(A_STATUS.x, A_STATUS.y);
}

// --- message box ---------------------------------------------------------

// Word-wrap `text` into at most two lines of the inner width. Sets g_msgMore
// when text is left over after the second line.
void wrapMessage(const char* text) {
  g_msgLine1[0] = '\0';
  g_msgLine2[0] = '\0';
  g_msgMore = false;

  const char* p = text;
  for (int line = 0; line < 2; ++line) {
    while (*p == ' ') ++p;
    if (*p == '\0') return;

    char fit[MSG_MAX];
    size_t n = 0;
    while (p[n] != '\0' && n + 1 < sizeof fit) {
      fit[n] = p[n];
      fit[n + 1] = '\0';
      if (sMsg.textWidth(fit, 2) > MSG_INNER_W) break;
      ++n;
    }
    if (n == 0) return;

    size_t take = n;
    if (p[n] != '\0') {          // text remains after the fitting prefix
      size_t space = 0;
      bool haveSpace = false;
      for (size_t i = 1; i <= n; ++i) {
        if (p[i - 1] == ' ' && i - 1 > 0) {
          space = i - 1;
          haveSpace = true;
        }
      }
      if (haveSpace) take = space;
    }

    char* dst = (line == 0) ? g_msgLine1 : g_msgLine2;
    std::memcpy(dst, p, take);
    dst[take] = '\0';

    p += take;
    while (*p == ' ') ++p;
    if (*p == '\0') return;
    if (line == 1) g_msgMore = true;
  }
}

int clockMinute() {
  if (!g_clock) return -1;
  return static_cast<int>((g_epoch / 60) % 1440);
}

size_t revealedCount(uint32_t now) {
  const size_t len = std::strlen(g_msgText);
  const uint32_t ms = now - g_msgStart;
  const size_t n = static_cast<size_t>(ms / 40u);   // 25 bytes per second
  return n < len ? n : len;
}

void drawMessage(uint32_t now) {
  if (!okMsg) return;
  TFT_eSprite& s = sMsg;
  s.fillSprite(C_BG);
  s.setTextWrap(false);
  s.drawRect(0, 0, A_MSG.w, A_MSG.h, C_YELLOW);

  s.fillRect(3, 3, 52, 12, C_ORANGE);
  s.setTextDatum(TL_DATUM);
  s.setTextColor(TFT_BLACK, C_ORANGE);
  s.drawString("[SYSTEM]", 5, 5, 1);

  char hhmm[12];
  char ss[4];
  if (g_clock) {
    feed::fmtClock(g_epoch, hhmm, sizeof hhmm, ss, sizeof ss);
  } else {
    std::strcpy(hhmm, "--:--");
  }
  s.setTextColor(C_MUTED, C_BG);
  s.drawString(hhmm, 60, 5, 1);

  if (g_hud.pages > 0) {
    char pg[16];
    std::snprintf(pg, sizeof pg, "P%d/%d", g_hud.page, g_hud.pages);
    s.setTextDatum(TR_DATUM);
    s.drawString(pg, 316, 5, 1);
    s.setTextDatum(TL_DATUM);
  }

  const size_t len = std::strlen(g_msgText);
  const size_t len1 = std::strlen(g_msgLine1);
  const size_t revealed = revealedCount(now);
  const bool typing = revealed < len;

  char t1[MSG_MAX];
  const size_t n1 = revealed < len1 ? revealed : len1;
  std::memcpy(t1, g_msgLine1, n1);
  t1[n1] = '\0';
  s.setTextDatum(TL_DATUM);
  s.setTextColor(C_INK, C_BG);
  s.drawString(t1, 4, 18, 2);

  char t2[MSG_MAX];
  t2[0] = '\0';
  int cursorX = 4 + s.textWidth(t1, 2);
  int cursorY = 18;
  if (revealed > len1) {
    const size_t len2 = std::strlen(g_msgLine2);
    size_t n2 = revealed - len1;
    if (n2 > len2) n2 = len2;
    std::memcpy(t2, g_msgLine2, n2);
    t2[n2] = '\0';

    const bool complete = !typing;
    const int dotsW = (complete && g_msgMore) ? s.textWidth("...", 2) : 0;
    if (complete && g_msgMore) {
      while (t2[0] != '\0' && s.textWidth(t2, 2) + dotsW > MSG_INNER_W) {
        t2[std::strlen(t2) - 1] = '\0';
      }
    }
    s.drawString(t2, 4, 34, 2);
    if (complete && g_msgMore) {
      s.drawString("...", 4 + s.textWidth(t2, 2), 34, 2);
    }
    cursorX = 4 + s.textWidth(t2, 2) + dotsW;
    cursorY = 34;
  }

  const bool blinkOn = !typing && (((now / 250u) % 2u) == 0u);
  const bool cursor = typing || blinkOn;
  if (cursor) s.fillRect(cursorX, cursorY, 6, 16, C_YELLOW);
  g_cursorDrawn = cursor;

  s.pushSprite(A_MSG.x, A_MSG.y);
}

void drawFooter() {
  if (!okFoot) return;
  TFT_eSprite& s = sFoot;
  s.fillSprite(C_BG);
  s.setTextWrap(false);

  char date[24];
  if (g_clock) feed::fmtDate(g_epoch, date, sizeof date);
  else std::strcpy(date, "--- -- --- ----");
  char fans[48];
  feed::fmtFans(g_live, fans, sizeof fans);
  char uptime[32];
  feed::fmtUptime(g_live.uptime_s, uptime, sizeof uptime);

  char line[160];
  std::snprintf(line, sizeof line, "%s  FAN %s  UP %s", date, fans, uptime);
  s.setTextDatum(TL_DATUM);
  s.setTextColor(C_MUTED, C_BG);
  s.drawString(line, 4, 3, 1);

  s.pushSprite(A_FOOT.x, A_FOOT.y);
}

// --- orchestration -------------------------------------------------------

void redrawAll() {
  const uint32_t now = millis();
  tft.fillScreen(C_BG);
  drawHazard();
  drawHeader();
  drawFooter();
  if (!okHead) drawMemMarker(A_HEAD);
  if (!okFoot) drawMemMarker(A_FOOT);

  if (g_diagMode) {
    diagViewClear();
    if (g_diag != nullptr) diagViewDraw(*g_diag, now, g_diagSubPage);
    return;
  }

  drawStatus();
  drawMessage(now);
  if (okPet) {
    petViewDraw(sPet, now);
    sPet.pushSprite(A_PET.x, A_PET.y);
  } else {
    drawMemMarker(A_PET);
  }
  if (!okStatus) drawMemMarker(A_STATUS);
  if (!okMsg) drawMemMarker(A_MSG);
}

void pollHud(uint32_t now) {
  const PetHud hud = petHud();
  const bool head =
      (hud.aura != g_hud.aura) || (hud.level != g_hud.level);
  const bool meta = (hud.page != g_hud.page) || (hud.pages != g_hud.pages);
  if (hud.level != g_hud.level) g_statusDirty = true;
  g_hud = hud;
  if (head) g_headDirty = true;

  char safe[MSG_MAX];
  feed::asciiSafe(hud.message == nullptr ? "" : hud.message, safe, sizeof safe);
  const bool contentChanged = std::strcmp(safe, g_msgText) != 0;
  if (contentChanged) {
    std::memcpy(g_msgText, safe, sizeof g_msgText);
    wrapMessage(g_msgText);
    g_msgStart = now;
  }

  const int minute = clockMinute();
  const bool minuteChanged = minute != g_msgMinute;
  g_msgMinute = minute;

  const size_t len = std::strlen(g_msgText);
  const size_t revealed = revealedCount(now);
  const bool typing = revealed < len;
  const bool blinkOn = !typing && (((now / 250u) % 2u) == 0u);
  const bool cursor = typing || blinkOn;
  if (contentChanged || meta || minuteChanged || typing ||
      cursor != g_cursorDrawn) {
    drawMessage(now);
  }
}

}  // namespace

void uiEnter() {
  // Order matters: the pet sprite first, then the table's order (§6).
  if (!okPet) okPet = allocArea(sPet, A_PET, 16, "pet");
  if (!okStatus) okStatus = allocArea(sStatus, A_STATUS, 8, "status");
  if (!okMsg) okMsg = allocArea(sMsg, A_MSG, 8, "message");
  if (!okHead) okHead = allocArea(sHead, A_HEAD, 16, "header");
  if (!okFoot) okFoot = allocArea(sFoot, A_FOOT, 8, "footer");
  g_hud = petHud();
  g_statusDirty = true;
  g_rotDirty = true;
}

void uiEnterPet() {
  if (!okPet) okPet = allocArea(sPet, A_PET, 16, "pet");
}

void uiLeave() {
  sPet.deleteSprite();
  sStatus.deleteSprite();
  sMsg.deleteSprite();
  sHead.deleteSprite();
  sFoot.deleteSprite();
  okPet = okStatus = okMsg = okHead = okFoot = false;
}

void uiBegin() {
  feed::clear(g_live);
  g_link = feed::Link::Waiting;
  g_hud = petHud();
  feed::asciiSafe(g_hud.message == nullptr ? "" : g_hud.message, g_msgText,
                  sizeof g_msgText);
  wrapMessage(g_msgText);
  g_msgStart = millis();
  g_msgMinute = clockMinute();
}

void uiTick(uint32_t now) {
  static uint32_t lastPet = 0;
  static uint32_t lastPoll = 0;
  static uint32_t lastSecond = 0;

  // After a rotation every area, the hazard stripe included, is redrawn once
  // on the next tick (§6.1a).
  if (g_rotDirty) {
    g_rotDirty = false;
    g_headDirty = false;
    g_statusDirty = false;
    redrawAll();
  }
  if (!g_diagMode && okPet && now - lastPet >= 66) {
    lastPet = now;
    petViewDraw(sPet, now);
    sPet.pushSprite(A_PET.x, A_PET.y);
  }
  if (now - lastPoll >= 40) {
    lastPoll = now;
    pollHud(now);
  }
  if (now - lastSecond >= 1000) {
    lastSecond = now;
    drawFooter();
    g_headDirty = true;
    if (g_diagMode && g_diag != nullptr) {
      diagViewDraw(*g_diag, now, g_diagSubPage);
    }
  }
  if (g_headDirty) {
    g_headDirty = false;
    drawHeader();
  }
  if (!g_diagMode && g_statusDirty) {
    g_statusDirty = false;
    drawStatus();
  }
}

void uiOnLive(const feed::Live& live) {
  g_live = live;
  g_statusDirty = true;
  g_headDirty = true;
}

void uiOnLink(feed::Link link) {
  if (link != g_link) {
    g_link = link;
    g_statusDirty = true;
  }
}

void uiSetClock(int64_t epoch, bool valid) {
  if (epoch != g_epoch || valid != g_clock) {
    g_epoch = epoch;
    g_clock = valid;
    g_headDirty = true;
  }
}

void uiRotationChanged() { g_rotDirty = true; }

bool uiHitRotateButton(int x, int y) {
  return x >= BTN_HIT_X0 && x <= BTN_HIT_X1 && y >= 0 && y <= BTN_HIT_Y1;
}

void uiSetDiagSource(const feed::Diag* d) { g_diag = d; }

void uiToggleDiag() {
  g_diagMode = !g_diagMode;
  if (g_diagMode) {
    g_diagSubPage = 0;
    diagViewClear();
    if (g_diag != nullptr) diagViewDraw(*g_diag, millis(), g_diagSubPage);
  } else {
    uiRotationChanged();
  }
}

void uiDiagNextSubPage() {
  if (!g_diagMode) return;
  g_diagSubPage = (g_diagSubPage == 0) ? 1 : 0;
  if (g_diag != nullptr) diagViewDraw(*g_diag, millis(), g_diagSubPage);
}

bool uiIsDiag() { return g_diagMode; }

TFT_eSprite* uiPetSprite() { return okPet ? &sPet : nullptr; }

bool uiHitFooter(int x, int y) {
  (void)x;
  return y >= A_FOOT.y;
}

bool uiHitDiagPage(int x, int y) {
  (void)x;
  return y >= 30 && y <= 225;
}
}  // namespace sysv
