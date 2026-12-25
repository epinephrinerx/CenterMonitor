#include "center_view.h"

#include <TFT_eSPI.h>
#include <math.h>
#include <string.h>

#include "ai/ui.h"
#include "controls.h"
#include "sys/pet_view.h"
#include "sys/ui.h"
#include "ui_icons.h"
#include "ui_text.h"

extern TFT_eSPI tft;

namespace {

// พิกัดตาม spec §11 ข้อ 1
constexpr int PET_X = 2, PET_Y = 31, PET_W = 104, PET_H = 91;
constexpr int PET_SRC_W = 160, PET_SRC_H = 140;
constexpr int AL_X = 2, AL_Y = 124, AL_W = 104, AL_H = 114;
constexpr int AL_INNER_W = 96, AL_LINES = 6, AL_LINE_H = 16, AL_BODY_Y = 136;
constexpr int SYS_X = 110, SYS_R = 317, SYS_HEAD_Y = 31, SYS_ROW_Y = 41, SYS_ROW_H = 20;
constexpr int AI_X = 110, AI_R = 317, AI_HEAD_Y = 125, AI_ROW_Y = 137, AI_ROW_H = 33;
constexpr int AI_ROWS = 3;
constexpr int LOGO = 14, LOGO_BOX = 15;

constexpr uint32_t PET_MS = 66, UPDATE_MS = 250, ALERT_TURN_MS = 4000, AI_TURN_MS = 10000;

const uint16_t C_GREY = TFT_DARKGREY;
const uint16_t C_TRACK = 0x2104;

TFT_eSprite logoSpr(&tft);
bool logoOk = false;

// สถานะที่วาดล่าสุด: ค่า hash ต่อช่อง (ไม่เก็บ Snapshot ซ้ำ)
struct Drawn {
  char clock[8];
  uint32_t sysHead, sys[4], aiHead, ai[AI_ROWS], alert;
  uint32_t petAt, updateAt, alertAt, aiPageAt;
  uint8_t alertIdx, alertCount, aiPage;
  uint8_t aiMode[AI_ROWS];  // 0 = bars, 1 = err text, 2 = row needs a clear
  bool started;
};
Drawn dr;

uint32_t mix(uint32_t h, const void* data, size_t n) {
  const uint8_t* p = static_cast<const uint8_t*>(data);
  for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
  return h;
}
uint32_t mixStr(uint32_t h, const char* s) { return mix(h, s, strlen(s)); }
uint32_t mixInt(uint32_t h, int32_t v) { return mix(h, &v, sizeof v); }
constexpr uint32_t SEED = 2166136261u;

bool dirty(uint32_t& slot, uint32_t key, bool full) {
  if (!full && slot == key) return false;
  slot = key;
  return true;
}

// ---------- header ----------
void drawRotateBtn() {
  const int x = rotateBtnX(tft.width());
  const int cx = x + BTN_W / 2, cy = HEADER_H / 2;
  constexpr uint16_t track = 0x298A;
  uiHeaderButton(tft, x, BTN_Y, BTN_W, BTN_H, track, TFT_DARKGREY, TFT_BLACK);
  uiRotateIcon(tft, cx, cy, TFT_WHITE, track);
}

void drawHeader(const char* clock) {
  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  uiDrawString(tft, "CenterMonitor", 30, HEADER_H / 2, Face::Body);
  uiHomeIcon(tft, 0, TFT_WHITE, TFT_BLACK);
  drawRotateBtn();
  tft.drawFastHLine(0, HEADER_H, tft.width(), TFT_DARKGREY);
  (void)clock;
}

void drawClock(const char* clock) {
  const int x = tft.width() - 6 - CLOCK_W - 4;
  tft.fillRect(x, 0, tft.width() - x, HEADER_H, TFT_BLACK);
  tft.setTextDatum(MR_DATUM);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  uiDrawString(tft, clock, tft.width() - 6, HEADER_H / 2, Face::Body);
}

// ---------- pet ----------
void drawPet(uint32_t now, bool full) {
  TFT_eSprite* s = sysv::uiPetSprite();
  if (s == nullptr) {
    if (!full) return;
    tft.fillRect(PET_X, PET_Y, PET_W, PET_H, TFT_BLACK);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(C_GREY, TFT_BLACK);
    uiDrawString(tft, "MEM", PET_X + PET_W / 2, PET_Y + PET_H / 2, Face::Body);
    return;
  }
  sysv::petViewDraw(*s, now);
  static uint16_t row[PET_W];
  const bool swap = tft.getSwapBytes();
  tft.setSwapBytes(true);
  for (int dy = 0; dy < PET_H; dy++) {
    const int sy = dy * PET_SRC_H / PET_H;
    for (int dx = 0; dx < PET_W; dx++) row[dx] = s->readPixel(dx * PET_SRC_W / PET_W, sy);
    tft.pushImage(PET_X, PET_Y + dy, PET_W, 1, row);
  }
  tft.setSwapBytes(swap);
}

// ---------- SystemMonitor ----------
uint16_t loadColor(int pct) {
  if (pct >= 90) return TFT_RED;
  if (pct >= 70) return TFT_YELLOW;
  return TFT_GREEN;
}

void drawBar(int x, int y, int w, int h, int pct, uint16_t color) {
  if (pct > 100) pct = 100;
  const int fw = pct < 0 ? 0 : w * pct / 100;
  if (fw > 0) tft.fillRect(x, y, fw, h, color);
  tft.fillRect(x + fw, y, w - fw, h, C_TRACK);
}

void fmtGb(char* out, size_t n, float v, bool trim) {
  snprintf(out, n, "%.1f", v);
  if (trim) {
    const size_t len = strlen(out);
    if (len > 2 && strcmp(out + len - 2, ".0") == 0) out[len - 2] = '\0';
  }
}

// ช่องของแถว SystemMonitor
struct SysRow {
  const char* label;
  char temp[8];   // "" = ไม่มีคอลัมน์
  char value[20];
  int pad;        // text padding of the value
  int pct;        // -1 = แถบว่าง
};

void drawSysRow(int i, const SysRow& r, bool grey) {
  const int y = SYS_ROW_Y + i * SYS_ROW_H;
  const uint16_t ink = grey ? C_GREY : TFT_WHITE;
  tft.setTextColor(ink, TFT_BLACK, true);
  tft.setTextDatum(TL_DATUM);
  tft.setTextPadding(0);
  uiDrawString(tft, r.label, 112, y + 2, Face::Body);
  tft.setTextDatum(TR_DATUM);
  if (r.temp[0]) {
    tft.setTextPadding(34);
    uiDrawString(tft, r.temp, 175, y + 2, Face::Body);
  }
  tft.setTextPadding(r.pad);
  uiDrawString(tft, r.value, 215, y + 2, Face::Body);
  tft.setTextPadding(0);
  drawBar(220, y + 6, 98, 8, r.pct, grey ? C_GREY : loadColor(r.pct));
}

void makeLoadRow(SysRow& r, const char* label, int32_t temp, int32_t load) {
  r.label = label;
  r.temp[0] = '\0';
  if (temp != feed::NO_INT) snprintf(r.temp, sizeof r.temp, "%ldC", static_cast<long>(temp));
  else strlcpy(r.temp, "--", sizeof r.temp);
  if (load != feed::NO_INT) snprintf(r.value, sizeof r.value, "%ld%%", static_cast<long>(load));
  else strlcpy(r.value, "--", sizeof r.value);
  r.pct = load != feed::NO_INT ? static_cast<int>(load) : -1;
  r.pad = 38;
}

void makeMemRow(SysRow& r, const char* label, float used, float total) {
  r.label = label;
  r.temp[0] = '\0';
  r.pad = 215 - (112 + uiTextWidth(tft, label, Face::Body)) - 3;
  if (isnan(used) || isnan(total) || total <= 0.0f) {
    strlcpy(r.value, "--", sizeof r.value);
    r.pct = -1;
    return;
  }
  char u[10], t[10];
  const int limit = r.pad;
  fmtGb(u, sizeof u, used, false);
  fmtGb(t, sizeof t, total, true);
  snprintf(r.value, sizeof r.value, "%s/%sG", u, t);
  if (uiTextWidth(tft, r.value, Face::Body) > limit) {
    snprintf(u, sizeof u, "%.0f", used);
    snprintf(r.value, sizeof r.value, "%s/%sG", u, t);
  }
  if (uiTextWidth(tft, r.value, Face::Body) > limit) {
    snprintf(t, sizeof t, "%.0f", total);
    snprintf(r.value, sizeof r.value, "%s/%sG", u, t);
  }
  float p = used * 100.0f / total;
  r.pct = static_cast<int>(p < 0.0f ? 0.0f : (p > 100.0f ? 100.0f : p) + 0.5f);
}

void drawSystem(const CenterIn& in, bool full) {
  const bool lost = in.sys == Src::Lost;
  const char* status = in.sys == Src::None ? "waiting" : (lost ? "lost" : "");
  uint32_t hk = mixStr(SEED, status);
  if (dirty(dr.sysHead, hk, full)) {
    const int headH = uiFontHeight(tft, Face::Small);
    const int maxH = SYS_ROW_Y - SYS_HEAD_Y + 2;
    tft.fillRect(SYS_X, SYS_HEAD_Y, SYS_R - SYS_X + 1, headH < maxH ? headH : maxH, TFT_BLACK);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(TFT_CYAN, TFT_BLACK);
    uiDrawString(tft, "SystemMonitor", 112, SYS_HEAD_Y, Face::Small);
    tft.setTextDatum(TR_DATUM);
    tft.setTextColor(C_GREY, TFT_BLACK);
    uiDrawString(tft, status, SYS_R - 1, SYS_HEAD_Y, Face::Small);
  }
  SysRow rows[4];
  const feed::Live* l = in.live;
  makeLoadRow(rows[0], "CPU", l ? l->cpu_temp : feed::NO_INT, l ? l->cpu : feed::NO_INT);
  makeLoadRow(rows[1], "GPU", l ? l->gpu_temp : feed::NO_INT, l ? l->gpu : feed::NO_INT);
  makeMemRow(rows[2], "RAM", l ? l->ram_used_gb : NAN, l ? l->ram_total_gb : NAN);
  makeMemRow(rows[3], "VRAM", l ? l->vram_used_gb : NAN, l ? l->vram_total_gb : NAN);
  for (int i = 0; i < 4; i++) {
    uint32_t k = mixStr(mixStr(mixStr(SEED, rows[i].temp), rows[i].value), lost ? "L" : "N");
    k = mixInt(k, rows[i].pct);
    if (dirty(dr.sys[i], k, full)) drawSysRow(i, rows[i], lost);
  }
}

// ---------- AIMonitor ----------
void fitTo(char* text, int maxW, Face f) {
  while (strlen(text) > 1 && uiTextWidth(tft, text, f) > maxW) text[strlen(text) - 1] = '\0';
}

struct Win {
  bool has;
  bool hasPct;
  int pct;
  uint8_t sev;
};

Win windowOf(const aiv::Provider& p, uint8_t cat) {
  const char* titles[aiv::MAX_WINDOWS];
  const uint8_t n = p.count > aiv::MAX_WINDOWS ? aiv::MAX_WINDOWS : p.count;
  for (uint8_t i = 0; i < n; i++) titles[i] = p.w[i].title;
  Win w{false, false, 0, 0};
  const int idx = pickWindow(titles, n, cat);
  if (idx < 0) return w;
  const aiv::QuotaWindow& q = p.w[idx];
  w.has = true;
  w.hasPct = q.hasPct && !isnan(q.pct);
  if (w.hasPct) w.pct = static_cast<int>(q.pct < 0.0f ? 0.0f : (q.pct > 100.0f ? 100.0f : q.pct) + 0.5f);
  w.sev = aiv::effectiveSeverity(q);
  return w;
}

void drawWinBar(int y, const Win& w, bool grey, int labelX, const char* label, int barX, int pctRight) {
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(grey ? C_GREY : TFT_WHITE, TFT_BLACK, true);
  uiDrawString(tft, label, labelX, y, Face::Small);
  const bool ok = w.has && w.hasPct;
  drawBar(barX, y, 52, 8, ok ? w.pct : -1, grey ? C_GREY : aiv::severityColor(w.sev));
  char t[8] = "--";
  if (ok) snprintf(t, sizeof t, "%d%%", w.pct);
  tft.setTextDatum(TR_DATUM);
  tft.setTextPadding(26);
  uiDrawString(tft, t, pctRight, y, Face::Small);
  tft.setTextPadding(0);
}

void dimLogo() {
  for (int y = 0; y < LOGO_BOX; y++) {
    for (int x = 0; x < LOGO_BOX; x++) {
      logoSpr.drawPixel(x, y, (logoSpr.readPixel(x, y) >> 1) & 0x7BEF);
    }
  }
}

void drawAiRow(int slot, const aiv::Provider* p, bool lost) {
  const int y = AI_ROW_Y + slot * AI_ROW_H;
  uint8_t& mode = dr.aiMode[slot];
  if (p == nullptr) {
    tft.fillRect(AI_X, y, AI_R - AI_X + 1, AI_ROW_H, TFT_BLACK);
    mode = 2;
    return;
  }
  const bool grey = lost || p->stale;
  const uint8_t want = p->err[0] ? 1 : 0;
  if (mode != want) {
    const int clearY = mode == 2 ? y : y + 18;
    const int clearH = mode == 2 ? AI_ROW_H : uiFontHeight(tft, Face::Small);
    tft.fillRect(AI_X, clearY, AI_R - AI_X + 1, clearH, TFT_BLACK);
    mode = want;
  }
  if (logoOk) {
    logoSpr.fillSprite(TFT_BLACK);
    aiv::drawLogo(logoSpr, *p, LOGO_BOX / 2, LOGO_BOX / 2, LOGO, TFT_BLACK, TFT_WHITE);
    if (grey) dimLogo();
    logoSpr.pushSprite(112, y);
  }
  int nameR = AI_R - 1;
  const int staleW = uiTextWidth(tft, "stale", Face::Small);
  const int smallH = uiFontHeight(tft, Face::Small);
  tft.setTextPadding(0);
  if (p->stale) {
    tft.setTextColor(C_GREY, TFT_BLACK, true);
    tft.setTextDatum(TR_DATUM);
    uiDrawString(tft, "stale", AI_R - 1, y + 4, Face::Small);
    nameR -= staleW + 4;
  } else {
    tft.fillRect(AI_R - staleW - 4, y + 4, staleW + 4, smallH, TFT_BLACK);
  }
  const int y2 = y + 20;
  if (p->err[0]) {
    char e[sizeof p->err];
    strlcpy(e, p->err, sizeof e);
    fitTo(e, AI_R - 112, Face::Small);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(C_GREY, TFT_BLACK);
    tft.setTextPadding(AI_R - 112);
    uiDrawString(tft, e, 112, y2, Face::Small);
    tft.setTextPadding(0);
  } else {
    drawWinBar(y2, windowOf(*p, 0), grey, 112, "S", 120, 197);
    const int wX = 214 - uiTextWidth(tft, "W", Face::Small) - 1;
    drawWinBar(y2, windowOf(*p, 1), grey, wX, "W", 214, 291);
  }

  char name[sizeof p->name];
  strlcpy(name, p->name, sizeof name);
  fitTo(name, nameR - 130, Face::Body);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(grey ? C_GREY : TFT_WHITE, TFT_BLACK);
  tft.setTextPadding(nameR - 130);
  uiDrawString(tft, name, 130, y, Face::Body);
  tft.setTextPadding(0);
}

void drawAiCenter(const char* text) {
  tft.fillRect(AI_X, AI_ROW_Y, AI_R - AI_X + 1, AI_ROW_H * AI_ROWS, TFT_BLACK);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(C_GREY, TFT_BLACK);
  uiDrawString(tft, text, (AI_X + AI_R) / 2, AI_ROW_Y + AI_ROW_H * AI_ROWS / 2, Face::Body);
  for (int i = 0; i < AI_ROWS; i++) dr.aiMode[i] = 2;
}

uint32_t rowKey(const aiv::Provider& p, bool lost) {
  uint32_t k = mixStr(mixStr(SEED, p.name), p.err);
  k = mixInt(k, (p.stale ? 1 : 0) | (lost ? 2 : 0));
  for (uint8_t c = 0; c < 2; c++) {
    const Win w = windowOf(p, c);
    k = mixInt(k, w.has ? (w.hasPct ? w.pct : 200) : 300);
    k = mixInt(k, w.sev);
  }
  return k;
}

void drawAi(const CenterIn& in, bool full) {
  const bool have = in.snap != nullptr && in.ai != Src::None;
  const bool lost = in.ai == Src::Lost;
  const uint8_t count = have ? in.snap->count : 0;
  const uint8_t pages = count > AI_ROWS ? (count + AI_ROWS - 1) / AI_ROWS : 1;
  if (in.now - dr.aiPageAt >= AI_TURN_MS) {
    if (pages > 1) dr.aiPage++;
    dr.aiPageAt = in.now;
  }
  if (dr.aiPage >= pages) dr.aiPage = 0;

  const char* status = !have ? "waiting" : (lost ? "lost" : "");
  uint32_t hk = mixStr(SEED, status);
  hk = mixInt(hk, pages > 1 ? dr.aiPage * 16 + pages : 0);
  if (dirty(dr.aiHead, hk, full)) {
    const int headH = uiFontHeight(tft, Face::Small);
    const int maxH = AI_ROW_Y - (AI_HEAD_Y - 1);
    tft.fillRect(AI_X, AI_HEAD_Y - 1, AI_R - AI_X + 1, headH < maxH ? headH : maxH, TFT_BLACK);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(TFT_CYAN, TFT_BLACK);
    uiDrawString(tft, "AIMonitor", 112, AI_HEAD_Y, Face::Small);
    tft.setTextColor(C_GREY, TFT_BLACK);
    uiDrawString(tft, status, 112 + uiTextWidth(tft, "AIMonitor", Face::Small) + 6, AI_HEAD_Y, Face::Small);
    if (pages > 1) {
      char pg[8];
      snprintf(pg, sizeof pg, "%u/%u", dr.aiPage + 1, pages);
      tft.setTextDatum(TR_DATUM);
      uiDrawString(tft, pg, AI_R - 1, AI_HEAD_Y, Face::Small);
    }
  }
  if (!have || count == 0) {
    const char* msg = !have ? "waiting" : "no services";
    if (dirty(dr.ai[0], mixStr(SEED, msg), full)) drawAiCenter(msg);
    dr.ai[1] = dr.ai[2] = 0;
    return;
  }
  for (int i = 0; i < AI_ROWS; i++) {
    const int idx = dr.aiPage * AI_ROWS + i;
    const aiv::Provider* p = idx < count ? &in.snap->p[idx] : nullptr;
    // เลขช่อง 0 ใช้ร่วมกับข้อความกลางช่อง: เพิ่มบิตสูงกันชนกัน
    const uint32_t k = p ? rowKey(*p, lost) ^ 0x5a5a0000u : 1u;
    if (dirty(dr.ai[i], k, full)) {
      drawAiRow(i, p, lost);
    }
  }
}

// ---------- Alert ----------
constexpr int LINE_LEN = 34;
char alLines[AL_LINES][LINE_LEN];

int textW(const char* t) { return uiTextWidth(tft, t, Face::Body); }

// ตัดตามคำด้วยฟอนต์ 2; คำที่ยาวเกินความกว้างตัดกลางคำ; เกิน AL_LINES ทิ้ง
int wrapText(const char* text) {
  int n = 0;
  alLines[0][0] = '\0';
  const char* p = text;
  while (*p && n < AL_LINES) {
    while (*p == ' ') p++;
    if (!*p) break;
    char word[LINE_LEN];
    size_t wl = 0;
    while (p[wl] && p[wl] != ' ' && wl < sizeof word - 1) wl++;
    memcpy(word, p, wl);
    word[wl] = '\0';
    p += wl;
    while (word[0] && n < AL_LINES) {
      char* cur = alLines[n];
      char cand[LINE_LEN * 2];
      snprintf(cand, sizeof cand, "%s%s%s", cur, cur[0] ? " " : "", word);
      if (strlen(cand) < LINE_LEN && textW(cand) <= AL_INNER_W) {
        strlcpy(cur, cand, LINE_LEN);
        word[0] = '\0';
      } else if (cur[0]) {
        n++;
        if (n < AL_LINES) alLines[n][0] = '\0';
      } else {
        size_t k = strlen(word);
        char part[LINE_LEN];
        while (k > 1) {
          memcpy(part, word, k);
          part[k] = '\0';
          if (textW(part) <= AL_INNER_W) break;
          k--;
        }
        memcpy(cur, word, k);
        cur[k] = '\0';
        memmove(word, word + k, strlen(word + k) + 1);
        n++;
        if (n < AL_LINES) alLines[n][0] = '\0';
      }
    }
  }
  if (n < AL_LINES && alLines[n][0]) n++;
  return n > AL_LINES ? AL_LINES : n;
}

uint16_t ledColor(alert::Led led) {
  if (led == alert::Led::Red) return TFT_RED;
  if (led == alert::Led::Yellow) return TFT_YELLOW;
  return C_GREY;
}

void drawAlert(const CenterIn& in, bool full) {
  const uint8_t count = in.alertCount;
  if (count != dr.alertCount) {
    dr.alertCount = count;
    if (dr.alertIdx >= count) dr.alertIdx = 0;
  }
  if (in.now - dr.alertAt >= ALERT_TURN_MS) {
    if (count > 1) dr.alertIdx = (dr.alertIdx + 1) % count;
    dr.alertAt = in.now;
  }
  if (dr.alertIdx >= count) dr.alertIdx = 0;

  const char* text = count > 0 ? in.alerts[dr.alertIdx].text : sysv::petHud().message;
  if (count == 0 && (text == nullptr || text[0] == '\0')) text = "All quiet";
  uint32_t k = mixStr(SEED, text);
  k = mixInt(k, (count << 8) | (dr.alertIdx << 2) | static_cast<int>(in.led));
  if (!dirty(dr.alert, k, full)) return;

  if (full) uiRoundRect(tft, AL_X, AL_Y, AL_W, AL_H, 6, C_GREY, TFT_BLACK);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(ledColor(in.led), TFT_BLACK);
  tft.setTextPadding(56);
  uiDrawString(tft, "Alert", 7, AL_Y + 3, Face::Small);
  if (count > 1) {
    char nm[10];
    snprintf(nm, sizeof nm, "%u/%u", dr.alertIdx + 1, count);
    tft.setTextDatum(TR_DATUM);
    tft.setTextPadding(30);
    uiDrawString(tft, nm, AL_X + AL_W - 5, AL_Y + 3, Face::Small);
  } else {
    const int clearY = AL_Y + 3 + uiYOffset(tft, Face::Small);
    const int smallH = uiFontHeight(tft, Face::Small);
    const int maxH = AL_BODY_Y - clearY;
    tft.fillRect(AL_X + AL_W - 36, clearY, 32, maxH < smallH ? maxH : smallH, TFT_BLACK);
  }
  const int lines = wrapText(text);
  const int bodyH = (AL_Y + AL_H - 1) - AL_BODY_Y;
  tft.fillRect(AL_X + 4, AL_BODY_Y, AL_W - 8, bodyH, TFT_BLACK);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(count > 0 ? TFT_WHITE : TFT_LIGHTGREY, TFT_BLACK);
  tft.setTextPadding(0);
  for (int i = 0; i < lines; i++) uiDrawString(tft, alLines[i], 6, AL_BODY_Y + i * AL_LINE_H, Face::Body);
}

}  // namespace

void centerEnter() {
  logoSpr.setColorDepth(16);
  logoOk = logoSpr.createSprite(LOGO_BOX, LOGO_BOX) != nullptr;
  memset(&dr, 0, sizeof dr);
}

void centerLeave() {
  if (logoOk) {
    uiRelease(logoSpr);
    logoSpr.deleteSprite();
  }
  logoOk = false;
}

void centerDraw(const CenterIn& in, const char* clockText, bool full) {
  if (full || !dr.started) {
    full = true;
    tft.fillScreen(TFT_BLACK);
    tft.setTextWrap(false);
    drawHeader(clockText);
    dr.clock[0] = '\0';
    if (!dr.started) dr.aiPageAt = dr.alertAt = in.now;
    dr.petAt = in.now - PET_MS;
    dr.updateAt = in.now - UPDATE_MS;
    dr.started = true;
  }
  if (strcmp(dr.clock, clockText) != 0) {
    strlcpy(dr.clock, clockText, sizeof dr.clock);
    drawClock(clockText);
  }
  if (in.now - dr.petAt >= PET_MS) {
    dr.petAt = in.now;
    drawPet(in.now, full);
  }
  if (in.now - dr.updateAt >= UPDATE_MS) {
    dr.updateAt = in.now;
    drawSystem(in, full);
    drawAi(in, full);
    drawAlert(in, full);
  }
}

bool centerHitPet(int x, int y) {
  return x >= PET_X && x < PET_X + PET_W && y >= PET_Y && y < PET_Y + PET_H;
}
