#include "center_view.h"

#include <TFT_eSPI.h>
#include <math.h>
#include <string.h>

#include "ai/ui.h"
#include "center_logic.h"
#include "controls.h"
#include "sys/pet_view.h"
#include "sys/ui.h"
#include "ui_icons.h"
#include "ui_text.h"

extern TFT_eSPI tft;

namespace {

// พิกัดตาม spec เฟส 10 §2.1
constexpr int PET_X = 2, PET_Y = 31, PET_W = 128, PET_H = 112;
constexpr int PET_SRC_W = 160, PET_SRC_H = 140;
constexpr int AL_X = 2, AL_Y = 145, AL_W = 128, AL_H = 80;
constexpr int AL_INNER_W = 120, AL_LINES = 4, AL_LINE_H = 13, AL_BODY_Y = 166;
constexpr int AL_ICON_X = 6, AL_TEXT_X = 20, AL_TEXT_W = AL_X + AL_W - 4 - AL_TEXT_X;
constexpr int SPLIT_X = 132;  // พื้นช่องซ้าย x 0–131, ช่องขวา 132–319
constexpr int SYS_X = 134, SYS_R = 317, SYS_HEAD_Y = 31, SYS_ROW_Y = 41, SYS_ROW_H = 20;
constexpr int AI_X = 134, AI_R = 317, AI_HEAD_Y = 125, AI_ROW_Y = 137, AI_ROW_H = 29;
constexpr int TEXT_X = 136;                  // ป้าย/โลโก้ในช่องขวา
constexpr int BAR_X = 242, BAR_W = 74;       // แถบของ SystemMonitor (ขวาสุด x 315)
constexpr int WIN_BAR_W = 44, S_BAR_X = 145, S_PCT_R = 217, W_BAR_X = 244, W_PCT_R = 316;
constexpr int AI_ROWS = 3;
constexpr int LOGO = 14, LOGO_BOX = 15;

constexpr uint32_t PET_MS = 66, UPDATE_MS = 250, AI_TURN_MS = 10000;

constexpr uint16_t rgb(uint32_t hex) {
  return ((hex >> 8) & 0xF800) | ((hex >> 5) & 0x07E0) | ((hex >> 3) & 0x001F);
}

// ชุดสีของแต่ละฝั่ง (spec เฟส 10 §6.2)
struct Pal {
  uint16_t bg, ink, ink2, muted, frame, track, btn, green, yellow, red, head;
};
const Pal PAL_DARK = {TFT_BLACK, TFT_WHITE,  TFT_LIGHTGREY, TFT_DARKGREY, TFT_DARKGREY, 0x2104,
                      0x298A,    TFT_GREEN,  TFT_YELLOW,    TFT_RED,      TFT_CYAN};
const Pal PAL_LIGHT = {TFT_WHITE,     rgb(0x0d0d0d), rgb(0x6b6a65), rgb(0x6b6a65),
                       rgb(0xb5b3ab), rgb(0xd6d5cf), rgb(0xd6d5cf), rgb(0x1f8a3b),
                       rgb(0xb36b00), rgb(0xc62828), rgb(0x00708a)};
const Pal* lp = &PAL_DARK;  // ช่องซ้าย: pet + Alert
const Pal* rp = &PAL_DARK;  // ช่องขวาและส่วนหัว
bool leftLight = false;

TFT_eSprite logoSpr(&tft);
bool logoOk = false;

// สถานะที่วาดล่าสุด: ค่า hash ต่อช่อง (ไม่เก็บ Snapshot ซ้ำ)
struct Drawn {
  char clock[8];
  char date[24];
  uint32_t sysHead, sys[4], aiHead, ai[AI_ROWS], alert;
  uint32_t petAt, updateAt, aiPageAt;
  uint8_t aiPage;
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
void drawHeaderBtn(int x) {
  uiHeaderButton(tft, x, BTN_Y, BTN_W, BTN_H, rp->btn, rp->frame, rp->bg);
}

void drawHeader() {
  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(rp->ink, rp->bg);
  uiDrawString(tft, "CenterMonitor", 6, HEADER_H / 2, Face::Body);
  const int w = tft.width(), cy = HEADER_H / 2;
  for (int i = 0; i < HDR_CENTER_N; i++) {
    const int x = hdrBtnX(w, HDR_CENTER_N, i), cx = x + BTN_W / 2;
    drawHeaderBtn(x);
    if (HDR_CENTER[i] == HdrBtn::Wifi) uiWifiIcon(tft, cx, cy, rp->ink, rp->btn);
    else if (HDR_CENTER[i] == HdrBtn::Theme) uiThemeIcon(tft, cx, cy, rp->ink, rp->btn);
    else uiRotateIcon(tft, cx, cy, rp->ink, rp->btn);
  }
  tft.drawFastHLine(0, HEADER_H, w, rp->frame);
}

void drawClock(const char* clock) {
  const int x = tft.width() - 6 - CLOCK_W - 4;
  tft.fillRect(x, 0, tft.width() - x, HEADER_H, rp->bg);
  tft.setTextDatum(MR_DATUM);
  tft.setTextColor(rp->ink, rp->bg);
  uiDrawString(tft, clock, tft.width() - 6, HEADER_H / 2, Face::Body);
}

// ---------- pet ----------
void drawPet(const CenterIn& in, bool full) {
  TFT_eSprite* s = sysv::uiPetSprite();
  if (s == nullptr) {
    if (!full) return;
    tft.fillRect(PET_X, PET_Y, PET_W, PET_H, lp->bg);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(lp->muted, lp->bg);
    uiDrawString(tft, "MEM", PET_X + PET_W / 2, PET_Y + PET_H / 2, Face::Body);
    return;
  }
  sysv::PetDrawOpts opts{false, pet::Mood::Waiting, leftLight};
  opts.overrideMood = alert::moodFor(in.alerts, in.alertCount, opts.mood);
  sysv::petViewDraw(*s, in.now, opts);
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
  if (pct >= 90) return rp->red;
  if (pct >= 70) return rp->yellow;
  return rp->green;
}

void drawBar(int x, int y, int w, int h, int pct, uint16_t color) {
  if (pct > 100) pct = 100;
  const int fw = pct < 0 ? 0 : w * pct / 100;
  if (fw > 0) tft.fillRect(x, y, fw, h, color);
  tft.fillRect(x + fw, y, w - fw, h, rp->track);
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
  const uint16_t ink = grey ? rp->muted : rp->ink;
  tft.setTextColor(ink, rp->bg, true);
  tft.setTextDatum(TL_DATUM);
  tft.setTextPadding(0);
  uiDrawString(tft, r.label, TEXT_X, y + 2, Face::Body);
  tft.setTextDatum(TR_DATUM);
  if (r.temp[0]) {
    tft.setTextPadding(34);
    uiDrawString(tft, r.temp, 199, y + 2, Face::Body);
  }
  tft.setTextPadding(r.pad);
  uiDrawString(tft, r.value, 239, y + 2, Face::Body);
  tft.setTextPadding(0);
  drawBar(BAR_X, y + 6, BAR_W, 8, r.pct, grey ? rp->muted : loadColor(r.pct));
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
  r.pad = 239 - (TEXT_X + uiTextWidth(tft, label, Face::Body)) - 3;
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
    tft.fillRect(SYS_X, SYS_HEAD_Y, SYS_R - SYS_X + 1, headH < maxH ? headH : maxH, rp->bg);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(rp->head, rp->bg);
    uiDrawString(tft, "SystemMonitor", TEXT_X, SYS_HEAD_Y, Face::Small);
    tft.setTextDatum(TR_DATUM);
    tft.setTextColor(rp->muted, rp->bg);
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

// สีระดับโควตา 4 ระดับของชุดสีช่องขวา
uint16_t quotaColor(uint8_t sev) {
  if (rp == &PAL_DARK) return aiv::severityColor(sev);
  if (sev >= alert::SEV_CRITICAL) return rp->red;
  if (sev == alert::SEV_VERY_HIGH) return rgb(0xc2571f);
  return sev == alert::SEV_HIGH ? rp->yellow : rp->green;
}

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
  tft.setTextColor(grey ? rp->muted : rp->ink, rp->bg, true);
  uiDrawString(tft, label, labelX, y, Face::Small);
  const bool ok = w.has && w.hasPct;
  drawBar(barX, y + 1, WIN_BAR_W, 8, ok ? w.pct : -1, grey ? rp->muted : quotaColor(w.sev));
  char t[8] = "--";
  if (ok) snprintf(t, sizeof t, "%d%%", w.pct);
  tft.setTextDatum(TR_DATUM);
  tft.setTextPadding(27);
  uiDrawString(tft, t, pctRight, y, Face::Small);
  tft.setTextPadding(0);
}

void dimLogo() {
  // ผสม 50 % กับพื้นของช่อง; pixel ที่เป็นสีพื้นอยู่แล้วคงเดิม
  const uint16_t half = (rp->bg >> 1) & 0x7BEF;
  for (int y = 0; y < LOGO_BOX; y++) {
    for (int x = 0; x < LOGO_BOX; x++) {
      const uint16_t c = logoSpr.readPixel(x, y);
      if (c != rp->bg) logoSpr.drawPixel(x, y, ((c >> 1) & 0x7BEF) + half);
    }
  }
}

void drawAiRow(int slot, const aiv::Provider* p, bool lost) {
  const int y = AI_ROW_Y + slot * AI_ROW_H;
  uint8_t& mode = dr.aiMode[slot];
  if (p == nullptr) {
    tft.fillRect(AI_X, y, AI_R - AI_X + 1, AI_ROW_H, rp->bg);
    mode = 2;
    return;
  }
  const bool grey = lost || p->stale;
  const uint8_t want = p->err[0] ? 1 : 0;
  if (mode != want) {
    const int clearY = mode == 2 ? y : y + 16;
    const int clearH = mode == 2 ? AI_ROW_H : 13;
    tft.fillRect(AI_X, clearY, AI_R - AI_X + 1, clearH, rp->bg);
    mode = want;
  }
  if (logoOk) {
    logoSpr.fillSprite(rp->bg);
    aiv::drawLogo(logoSpr, *p, LOGO_BOX / 2, LOGO_BOX / 2, LOGO, rp->bg, rp->ink);
    if (grey) dimLogo();
    logoSpr.pushSprite(TEXT_X, y);
  }
  int nameR = AI_R - 1;
  const int staleW = uiTextWidth(tft, "stale", Face::Small);
  const int smallH = uiFontHeight(tft, Face::Small);
  tft.setTextPadding(0);
  if (p->stale) {
    tft.setTextColor(rp->muted, rp->bg, true);
    tft.setTextDatum(TR_DATUM);
    uiDrawString(tft, "stale", AI_R - 1, y + 4, Face::Small);
    nameR -= staleW + 4;
  } else {
    tft.fillRect(AI_R - staleW - 4, y + 4, staleW + 4, smallH, rp->bg);
  }
  // บรรทัดที่ 2 ก่อน แล้วชื่อทับ เพื่อไม่ให้หางตัวอักษรของชื่อถูกตัด
  const int y2 = y + 18;
  if (p->err[0]) {
    char e[sizeof p->err];
    strlcpy(e, p->err, sizeof e);
    fitTo(e, AI_R - TEXT_X, Face::Small);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(rp->muted, rp->bg);
    tft.setTextPadding(AI_R - TEXT_X);
    uiDrawString(tft, e, TEXT_X, y2, Face::Small);
    tft.setTextPadding(0);
  } else {
    drawWinBar(y2, windowOf(*p, 0), grey, TEXT_X, "S", S_BAR_X, S_PCT_R);
    const int wX = W_BAR_X - uiTextWidth(tft, "W", Face::Small) - 1;
    drawWinBar(y2, windowOf(*p, 1), grey, wX, "W", W_BAR_X, W_PCT_R);
  }

  char name[sizeof p->name];
  strlcpy(name, p->name, sizeof name);
  const int nameX = TEXT_X + 18;
  fitTo(name, nameR - nameX, Face::Body);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(grey ? rp->muted : rp->ink, rp->bg);
  tft.setTextPadding(nameR - nameX);
  uiDrawString(tft, name, nameX, y, Face::Body);
  tft.setTextPadding(0);
}

void drawAiCenter(const char* text) {
  tft.fillRect(AI_X, AI_ROW_Y, AI_R - AI_X + 1, AI_ROW_H * AI_ROWS, rp->bg);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(rp->muted, rp->bg);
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
    tft.fillRect(AI_X, AI_HEAD_Y - 1, AI_R - AI_X + 1, headH < maxH ? headH : maxH, rp->bg);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(rp->head, rp->bg);
    uiDrawString(tft, "AIMonitor", TEXT_X, AI_HEAD_Y, Face::Small);
    tft.setTextColor(rp->muted, rp->bg);
    uiDrawString(tft, status, TEXT_X + uiTextWidth(tft, "AIMonitor", Face::Small) + 6, AI_HEAD_Y, Face::Small);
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

int textW(const char* t) { return uiTextWidth(tft, t, Face::Small); }

// ตัดตามคำด้วยฟอนต์ Small; คำที่ยาวเกินความกว้างตัดกลางคำ; เกิน AL_LINES ทิ้ง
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
  if (led == alert::Led::Red) return lp->red;
  if (led == alert::Led::Yellow) return lp->yellow;
  return lp->muted;
}

// ข้อความสั้นกว้างเกินช่อง: ตัดชื่อทีละตัว คง " <ตัวเลข>%" / "C" ท้ายไว้
void fitBrief(char* text, const alert::Item& it) {
  strlcpy(text, it.brief, alert::BRIEF_LEN);
  char* tail = strrchr(text, ' ');
  if (it.kind == alert::Kind::SysLost || it.kind == alert::Kind::AiLost || tail == nullptr) {
    fitTo(text, AL_TEXT_W, Face::Small);
    return;
  }
  while (tail > text + 1 && textW(text) > AL_TEXT_W) {
    memmove(tail - 1, tail, strlen(tail) + 1);
    tail--;
  }
}

void drawAlertRows(const CenterIn& in) {
  const uint8_t count = in.alertCount;
  const int shown = count > AL_LINES ? AL_LINES - 1 : count;
  tft.setTextPadding(0);
  tft.setTextDatum(TL_DATUM);
  for (int i = 0; i < shown; i++) {
    const alert::Item& it = in.alerts[i];
    const int y = AL_BODY_Y + i * AL_LINE_H;
    const uint16_t c = alert::isRed(it.kind) ? lp->red : lp->yellow;
    if (alert::fromSystem(it.kind)) uiSysGlyph(tft, AL_ICON_X + 5, y + 5, c, lp->bg);
    else uiAiGlyph(tft, AL_ICON_X + 5, y + 5, c, lp->bg);
    char text[alert::BRIEF_LEN];
    fitBrief(text, it);
    tft.setTextColor(lp->ink, lp->bg);
    uiDrawString(tft, text, AL_TEXT_X, y, Face::Small);
  }
  if (count > AL_LINES) {
    char more[12];
    snprintf(more, sizeof more, "+%u more", static_cast<unsigned>(count - shown));
    tft.setTextColor(lp->ink2, lp->bg);
    uiDrawString(tft, more, AL_TEXT_X, AL_BODY_Y + shown * AL_LINE_H, Face::Small);
  }
}

void drawAlert(const CenterIn& in, bool full) {
  const uint8_t count = in.alertCount;
  const char* text = count > 0 ? "" : sysv::petHud().message;
  if (count == 0 && (text == nullptr || text[0] == '\0')) text = "All quiet";
  uint32_t k = mixStr(SEED, text);
  k = mixInt(k, (count << 8) | static_cast<int>(in.led));
  for (uint8_t i = 0; i < count; i++) {
    k = mixInt(mixStr(k, in.alerts[i].brief), static_cast<int>(in.alerts[i].kind));
  }
  if (!dirty(dr.alert, k, full)) return;

  if (full) uiRoundRect(tft, AL_X, AL_Y, AL_W, AL_H, 6, lp->frame, lp->bg);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(ledColor(in.led), lp->bg);
  tft.setTextPadding(56);
  uiDrawString(tft, "Alert", 7, AL_Y + 3, Face::Small);
  tft.setTextPadding(0);
  tft.fillRect(AL_X + 4, AL_BODY_Y - 2, AL_W - 8, (AL_Y + AL_H - 2) - (AL_BODY_Y - 2), lp->bg);
  if (count > 0) {
    drawAlertRows(in);
    return;
  }
  const int lines = wrapText(text);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(lp->ink2, lp->bg);
  for (int i = 0; i < lines; i++) uiDrawString(tft, alLines[i], 6, AL_BODY_Y + i * AL_LINE_H, Face::Small);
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
  leftLight = centerLeftLight(in.theme);
  lp = leftLight ? &PAL_LIGHT : &PAL_DARK;
  rp = centerRightLight(in.theme) ? &PAL_LIGHT : &PAL_DARK;
  if (full || !dr.started) {
    full = true;
    const int w = tft.width(), bodyY = HEADER_H + 1, bodyH = footY(tft.height()) - bodyY;
    tft.fillRect(0, 0, w, bodyY, rp->bg);
    tft.fillRect(0, bodyY, SPLIT_X, bodyH, lp->bg);
    tft.fillRect(SPLIT_X, bodyY, w - SPLIT_X, bodyH, rp->bg);
    tft.setTextWrap(false);
    drawHeader();
    dr.clock[0] = '\0';
    if (!dr.started) dr.aiPageAt = in.now;
    dr.petAt = in.now - PET_MS;
    dr.updateAt = in.now - UPDATE_MS;
    dr.started = true;
  }
  if (strcmp(dr.clock, clockText) != 0) {
    strlcpy(dr.clock, clockText, sizeof dr.clock);
    drawClock(clockText);
  }
  if (full || strcmp(dr.date, in.date) != 0) {
    strlcpy(dr.date, in.date, sizeof dr.date);
    uiFooterDate(tft, footY(tft.height()), in.date, rp->muted, rp->bg);
  }
  if (in.now - dr.petAt >= PET_MS) {
    dr.petAt = in.now;
    drawPet(in, full);
  }
  if (in.now - dr.updateAt >= UPDATE_MS) {
    dr.updateAt = in.now;
    drawSystem(in, full);
    drawAi(in, full);
    drawAlert(in, full);
  }
}
