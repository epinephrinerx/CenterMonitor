// Phase 1 screen: header, hazard stripe, status panel, pet area (drawn by
// petView), message box and footer. Colours are RGB888 from §6 converted with
// AIMonitor's rgb() helper.

#include "ui.h"

#include <Arduino.h>
#include <TFT_eSPI.h>

#include <cmath>
#include <cstdio>
#include <cstring>

#include "../ui_icons.h"
#include "../ui_text.h"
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
constexpr int BTN_HIT_X0 = 184, BTN_HIT_X1 = 232, BTN_HIT_Y1 = 23;
constexpr Area A_WIFI = {238, 2, 28, 20};  // ปุ่ม WiFi (R-CM-016)
constexpr int WIFI_HIT_X0 = 233, WIFI_HIT_X1 = 271;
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
  uiDrawString(tft, "MEM", a.x + a.w / 2, a.y + a.h / 2, Face::Body);
}

bool allocArea(TFT_eSprite& s, const Area& a, uint8_t depth, const char* name) {
  s.setColorDepth(depth);
  if (s.createSprite(a.w, a.h) != nullptr) return true;
  uiRelease(s);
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

void drawHeader() {
  if (!okHead) return;
  TFT_eSprite& s = sHead;
  s.fillSprite(C_BG);
  s.setTextWrap(false);

  uiHomeIcon(s, -3, C_YELLOW, C_BG);

  // Group by Face (Title -> Small -> Body) to minimize font switches (§11.30).
  char aura[16];
  feed::fmtThousands(g_hud.aura, aura, sizeof aura);
  if (AURA_X + uiTextWidth(s, aura, Face::Title) > AURA_MAX_RIGHT) std::strcpy(aura, "--");
  const int numW = uiTextWidth(s, aura, Face::Title);
  s.setTextDatum(ML_DATUM);
  s.setTextColor(C_INK, C_BG);
  uiDrawString(s, aura, AURA_X, 12, Face::Title);

  char hhmm[12];
  char ss[4];
  if (g_clock) {
    feed::fmtClock(g_epoch, hhmm, sizeof hhmm, ss, sizeof ss);
  } else {
    std::strcpy(hhmm, "--:--");
  }
  s.setTextDatum(MR_DATUM);
  s.setTextColor(C_INK, C_BG);
  uiDrawString(s, hhmm, 314, 12, Face::Body);

  // Rotate button, drawn after AURA so it stays on top if AURA runs long.
  uiHeaderButton(s, A_BTN.x, A_BTN.y, A_BTN.w, A_BTN.h, C_TRACK, C_YELLOW, C_BG);
  uiRotateIcon(s, A_BTN.x + A_BTN.w / 2, A_BTN.y + A_BTN.h / 2, C_YELLOW, C_TRACK);
  if (!g_diagMode) {
    uiHeaderButton(s, A_WIFI.x, A_WIFI.y, A_WIFI.w, A_WIFI.h, C_TRACK, C_YELLOW, C_BG);
    uiWifiIcon(s, A_WIFI.x + A_WIFI.w / 2, A_WIFI.y + A_WIFI.h / 2, C_YELLOW, C_TRACK);
  }

  s.fillRect(26, 2, 47, 20, C_YELLOW);
  s.setTextDatum(MC_DATUM);
  s.setTextColor(TFT_BLACK, C_YELLOW);
  uiDrawString(s, "sys//pet", 49, 12, Face::Small);

  char lv[16];
  if (g_hud.level > 0) std::snprintf(lv, sizeof lv, "Lv%d", g_hud.level);
  else std::strcpy(lv, "Lv-");
  const int labelW = uiTextWidth(s, "AURA", Face::Small) > uiTextWidth(s, lv, Face::Small)
                         ? uiTextWidth(s, "AURA", Face::Small)
                         : uiTextWidth(s, lv, Face::Small);
  if (AURA_X + numW + 3 + labelW <= AURA_MAX_RIGHT) {
    const int lx = AURA_X + numW + 3;
    s.setTextDatum(TL_DATUM);
    s.setTextColor(C_YELLOW, C_BG);
    uiDrawString(s, "AURA", lx, 2, Face::Small);
    uiDrawString(s, lv, lx, 12, Face::Small);
  }

  s.pushSprite(A_HEAD.x, A_HEAD.y);
}

// Prepared CPU/GPU block data for multi-block face-grouped drawing (§11.30).
struct BlockDraw {
  int y;
  const char* label;
  const char* name;
  char tempTxt[16];
  char loadTxt[16];
  const char* aux;
  uint16_t auxColor;
  int32_t load;
  int tempW;
  int loadLeft;
  int labelW;
};

void drawBlockTitle(TFT_eSprite& s, BlockDraw& b, uint16_t cInk) {
  s.setTextColor(cInk, C_PANEL);
  s.setTextDatum(TL_DATUM);
  uiDrawString(s, b.tempTxt, 4, b.y + 15, Face::Title);
  b.tempW = uiTextWidth(s, b.tempTxt, Face::Title);
  s.setTextDatum(TR_DATUM);
  uiDrawString(s, b.loadTxt, 144, b.y + 15, Face::Title);
  b.loadLeft = 144 - uiTextWidth(s, b.loadTxt, Face::Title);
}

void drawBlockBody(TFT_eSprite& s, BlockDraw& b, uint16_t cInk, uint16_t cYel) {
  s.setTextDatum(TL_DATUM);
  s.setTextColor(cYel, C_PANEL);
  uiDrawString(s, b.label, 4, b.y, Face::Body);
  b.labelW = uiTextWidth(s, b.label, Face::Body);
  if (std::strcmp(b.tempTxt, "--") != 0) {
    const int degX = 4 + b.tempW + 5;
    s.fillSmoothCircle(degX + 2, b.y + 22, 2, cInk, C_PANEL);
    s.setTextColor(cInk, C_PANEL);
    uiDrawString(s, "C", degX + 5, b.y + 18, Face::Body);
  }
  if (std::strcmp(b.loadTxt, "--") != 0) {
    s.setTextColor(cInk, C_PANEL);
    uiDrawString(s, "%", 144, b.y + 18, Face::Body);
  }
}

void drawBlockSmallAndBar(TFT_eSprite& s, const BlockDraw& b) {
  s.setTextDatum(TL_DATUM);
  s.setTextColor(C_MUTED, C_PANEL);
  uiDrawString(s, b.name, 4 + b.labelW + 4, b.y + 6, Face::Small);
  if (b.loadLeft - 2 >= 106) {
    s.setTextDatum(TR_DATUM);
    s.setTextColor(b.auxColor, C_PANEL);
    uiDrawString(s, b.aux, 106, b.y + 26, Face::Small);
  }

  // Bar (h 4, x 4..153)
  s.fillRect(4, b.y + 35, 150, 4, C_TRACK);
  if (b.load != feed::NO_INT) {
    const int pct = b.load < 0 ? 0 : (b.load > 100 ? 100 : b.load);
    const int w = pct * 150 / 100;
    if (w > 0) s.fillRect(4, b.y + 35, w, 4, pct >= 85 ? C_FILL_HOT : C_FILL);
  }
  s.setTextDatum(TL_DATUM);
}

void drawMemRow(TFT_eSprite& s, int y, int barY, const char* label,
                float usedGb, float totalGb, uint16_t cInk) {
  s.setTextDatum(TL_DATUM);
  s.setTextColor(C_MUTED, C_PANEL);
  uiDrawString(s, label, 4, y, Face::Body);

  char used[24];
  feed::fmtUsedTotal(usedGb, totalGb, used, sizeof used);
  s.setTextColor(cInk, C_PANEL);
  uiDrawString(s, used, 46, y, Face::Body);

  if (std::strcmp(used, "--") != 0) {
    const int unitX = 46 + uiTextWidth(s, used, Face::Body);
    if (unitX + uiTextWidth(s, " GB", Face::Body) <= 157) {
      s.setTextColor(C_MUTED, C_PANEL);
      uiDrawString(s, " GB", unitX, y, Face::Body);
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

  const uint16_t cYel = lost ? C_MUTED : C_YELLOW;

  char cpuName[24];
  feed::shortCpuName(g_live.cpu_name, cpuName, sizeof cpuName);
  char cpuAux[48];
  feed::fmtFixed(g_live.cpu_clock_ghz, 2, cpuAux, sizeof cpuAux);
  if (std::strcmp(cpuAux, "--") != 0 && std::strlen(cpuAux) + 1 < sizeof cpuAux)
    std::strcat(cpuAux, "G");
  BlockDraw cpu{17, "CPU", cpuName, "", "", cpuAux, lost ? C_MUTED : C_BLUE, g_live.cpu, 0, 0, 0};
  feed::fmtInt(g_live.cpu_temp, cpu.tempTxt, sizeof cpu.tempTxt);
  feed::fmtInt(g_live.cpu, cpu.loadTxt, sizeof cpu.loadTxt);

  char gpuName[24];
  feed::shortGpuName(g_live.gpu_name, gpuName, sizeof gpuName);
  char gpuAux[48];
  feed::fmtFixed(g_live.gpu_power_w, 0, gpuAux, sizeof gpuAux);
  if (std::strcmp(gpuAux, "--") != 0 && std::strlen(gpuAux) + 1 < sizeof gpuAux)
    std::strcat(gpuAux, "W");
  BlockDraw gpu{56, "GPU", gpuName, "", "", gpuAux, lost ? C_MUTED : C_MAGENTA, g_live.gpu, 0, 0, 0};
  feed::fmtInt(g_live.gpu_temp, gpu.tempTxt, sizeof gpu.tempTxt);
  feed::fmtInt(g_live.gpu, gpu.loadTxt, sizeof gpu.loadTxt);

  // Round 1: Title
  drawBlockTitle(s, cpu, cInk);
  drawBlockTitle(s, gpu, cInk);

  // Round 2: Body
  s.fillRect(2, 2, 60, 15, C_YELLOW);
  s.setTextDatum(MC_DATUM);
  s.setTextColor(TFT_BLACK, C_YELLOW);
  uiDrawString(s, "STATUS", 32, 9, Face::Body);

  char lv[16];
  if (g_hud.level > 0) std::snprintf(lv, sizeof lv, "Lv.%d", g_hud.level);
  else std::strcpy(lv, "Lv.-");
  s.setTextDatum(MR_DATUM);
  s.setTextColor(cInk, C_PANEL);
  uiDrawString(s, lv, 154, 10, Face::Body);
  s.drawFastHLine(0, 16, A_STATUS.w, C_YELLOW);

  drawBlockBody(s, cpu, cInk, cYel);
  drawBlockBody(s, gpu, cInk, cYel);
  drawMemRow(s, 96, 113, "RAM", g_live.ram_used_gb, g_live.ram_total_gb, cInk);
  drawMemRow(s, 118, 135, "VRAM", g_live.vram_used_gb, g_live.vram_total_gb, cInk);

  // Round 3: Small
  drawBlockSmallAndBar(s, cpu);
  drawBlockSmallAndBar(s, gpu);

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
      if (uiTextWidth(sMsg, fit, Face::Body) > MSG_INNER_W) break;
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
  uiDrawString(s, "[SYSTEM]", 5, 5, Face::Small);

  char hhmm[12];
  char ss[4];
  if (g_clock) {
    feed::fmtClock(g_epoch, hhmm, sizeof hhmm, ss, sizeof ss);
  } else {
    std::strcpy(hhmm, "--:--");
  }
  s.setTextColor(C_MUTED, C_BG);
  uiDrawString(s, hhmm, 60, 5, Face::Small);

  if (g_hud.pages > 0) {
    char pg[16];
    std::snprintf(pg, sizeof pg, "P%d/%d", g_hud.page, g_hud.pages);
    s.setTextDatum(TR_DATUM);
    uiDrawString(s, pg, 316, 5, Face::Small);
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
  uiDrawString(s, t1, 4, 18, Face::Body);

  char t2[MSG_MAX];
  t2[0] = '\0';
  int cursorX = 4 + uiTextWidth(s, t1, Face::Body);
  int cursorY = 18;
  if (revealed > len1) {
    const size_t len2 = std::strlen(g_msgLine2);
    size_t n2 = revealed - len1;
    if (n2 > len2) n2 = len2;
    std::memcpy(t2, g_msgLine2, n2);
    t2[n2] = '\0';

    const bool complete = !typing;
    const int dotsW = (complete && g_msgMore) ? uiTextWidth(s, "...", Face::Body) : 0;
    if (complete && g_msgMore) {
      while (t2[0] != '\0' && uiTextWidth(s, t2, Face::Body) + dotsW > MSG_INNER_W) {
        t2[std::strlen(t2) - 1] = '\0';
      }
    }
    uiDrawString(s, t2, 4, 34, Face::Body);
    const int t2w = uiTextWidth(s, t2, Face::Body);
    if (complete && g_msgMore) {
      uiDrawString(s, "...", 4 + t2w, 34, Face::Body);
    }
    cursorX = 4 + t2w + dotsW;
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
  uiDrawString(s, line, 4, 3, Face::Small);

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
  uiRelease(sPet);
  uiRelease(sStatus);
  uiRelease(sMsg);
  uiRelease(sHead);
  uiRelease(sFoot);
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

bool uiHitWifiButton(int x, int y) {
  return x >= WIFI_HIT_X0 && x <= WIFI_HIT_X1 && y >= 0 && y <= BTN_HIT_Y1;
}

void uiSetDiagSource(const feed::Diag* d) { g_diag = d; }

void uiToggleDiag() {
  g_diagMode = !g_diagMode;
  g_headDirty = true;  // ปุ่ม WiFi ซ่อน/กลับมาตามโหมด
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
