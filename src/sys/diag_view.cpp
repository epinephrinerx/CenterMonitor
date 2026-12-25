#include "diag_view.h"

#include <TFT_eSPI.h>

#include <cstdio>
#include <cstring>

#include "../ui_text.h"
#include "fmt.h"
#include "ui.h"

extern TFT_eSPI tft;

namespace sysv {
namespace {

constexpr int PAGE_X = 0;
constexpr int PAGE_Y = 30;
constexpr int PAGE_W = 320;
constexpr int PAGE_H = 196;
constexpr int ROW_X = 4;
constexpr int ROW_Y0 = 34;
constexpr int MAX_COLS = 52;

int rowDy() {
  const int h = uiFontHeight(tft, Face::Small);
  return h > 12 ? 13 : 12;
}

int rowY0() {
  return uiFontHeight(tft, Face::Small) > 12 ? PAGE_Y : ROW_Y0;
}

const char* const kShortNames[feed::FIELD_COUNT] = {
    "t",    "up",   "cpu",  "ctmp", "cclk", "cnam",
    "gpu",  "gtmp", "gpw",  "gnam", "vru",  "vrt",
    "rmu",  "rmt",  "ndn",  "nup",  "drd",  "dwr"};

void drawRowText(int row, const char* text, uint16_t color) {
  const int dy = rowDy();
  const int y = rowY0() + row * dy;
  tft.fillRect(PAGE_X, y, PAGE_W, dy, uiPalette().bg);
  if (text == nullptr || text[0] == '\0') return;

  char buf[MAX_COLS + 1];
  size_t n = std::strlen(text);
  if (n > MAX_COLS) n = MAX_COLS;
  std::memcpy(buf, text, n);
  buf[n] = '\0';

  tft.setTextDatum(TL_DATUM);
  tft.setTextWrap(false);
  const int textY = y - uiYOffset(tft, Face::Small);
  char* space = (buf[0] != ' ') ? std::strchr(buf, ' ') : nullptr;
  if (space != nullptr) {
    *space = '\0';
    tft.setTextColor(uiPalette().yellow, uiPalette().bg);
    uiDrawString(tft, buf, ROW_X, textY, Face::Small);
    const int xRest = ROW_X + uiTextWidth(tft, buf, Face::Small);
    *space = ' ';
    tft.setTextColor(color, uiPalette().bg);
    uiDrawString(tft, space, xRest, textY, Face::Small);
  } else {
    tft.setTextColor(buf[0] != ' ' ? uiPalette().yellow : color, uiPalette().bg);
    uiDrawString(tft, buf, ROW_X, textY, Face::Small);
  }
}

const char* verdictWord(feed::Verdict v) {
  switch (v) {
    case feed::Verdict::Ok:
      return "OK";
    case feed::Verdict::Fail:
      return "FAIL";
    case feed::Verdict::NotEnough:
    default:
      return "-";
  }
}

uint16_t verdictColor(feed::Verdict v) {
  switch (v) {
    case feed::Verdict::Ok:
      return uiPalette().ok;
    case feed::Verdict::Fail:
      return uiPalette().fail;
    case feed::Verdict::NotEnough:
    default:
      return uiPalette().muted;
  }
}

void drawVerdictRow(int row, const feed::Diag& d) {
  const int dy = rowDy();
  const int y = rowY0() + row * dy;
  tft.fillRect(PAGE_X, y, PAGE_W, dy, uiPalette().bg);
  tft.setTextDatum(TL_DATUM);
  tft.setTextWrap(false);
  const int textY = y - uiYOffset(tft, Face::Small);

  int x = ROW_X;
  const char* prefix = "VERDICT ";
  tft.setTextColor(uiPalette().yellow, uiPalette().bg);
  uiDrawString(tft, prefix, x, textY, Face::Small);
  x += uiTextWidth(tft, prefix, Face::Small);

  struct Item {
    const char* label;
    feed::Verdict v;
  };
  const Item items[4] = {
      {"L=", feed::verdictLive(d)},
      {"M=", feed::verdictMinute(d)},
      {"O=", feed::verdictOrder(d)},
      {"E=", feed::verdictErrors(d)},
  };
  const int spaceW = uiTextWidth(tft, " ", Face::Small);
  for (int i = 0; i < 4; ++i) {
    tft.setTextColor(uiPalette().ink, uiPalette().bg);
    uiDrawString(tft, items[i].label, x, textY, Face::Small);
    x += uiTextWidth(tft, items[i].label, Face::Small);

    const char* w = verdictWord(items[i].v);
    tft.setTextColor(verdictColor(items[i].v), uiPalette().bg);
    uiDrawString(tft, w, x, textY, Face::Small);
    x += uiTextWidth(tft, w, Face::Small);

    if (i < 3) {
      uiDrawString(tft, " ", x, textY, Face::Small);
      x += spaceW;
    }
  }
}

void formatMaskRows(uint32_t mask, char* row1, size_t cap1, char* row2,
                    size_t cap2) {
  if (mask == 0) {
    std::snprintf(row1, cap1, " none");
    row2[0] = '\0';
    return;
  }
  std::snprintf(row1, cap1, " ");
  row2[0] = '\0';
  size_t len1 = 1;
  size_t len2 = 0;
  bool onSecond = false;

  for (int i = 0; i < feed::FIELD_COUNT; ++i) {
    if ((mask & (1u << i)) == 0) continue;
    const char* name = kShortNames[i];
    const size_t nlen = std::strlen(name);
    if (!onSecond) {
      const size_t need = (len1 > 1 ? 1 : 0) + nlen;
      if (len1 + need <= MAX_COLS) {
        if (len1 > 1) row1[len1++] = ' ';
        std::memcpy(row1 + len1, name, nlen);
        len1 += nlen;
        row1[len1] = '\0';
        continue;
      }
      onSecond = true;
      std::snprintf(row2, cap2, " ");
      len2 = 1;
    }
    const size_t need2 = (len2 > 1 ? 1 : 0) + nlen;
    if (len2 + need2 <= MAX_COLS) {
      if (len2 > 1) row2[len2++] = ' ';
      std::memcpy(row2 + len2, name, nlen);
      len2 += nlen;
      row2[len2] = '\0';
    }
  }
}

void drawSubPage1(const feed::Diag& d, uint32_t ageS) {
  char line[64];
  char b1[16];
  char b2[16];

  std::snprintf(line, sizeof line, "DIAG 1/2  age %lus",
                static_cast<unsigned long>(ageS));
  drawRowText(0, line, uiPalette().yellow);

  feed::fmtInt(d.live_v_last, b1, sizeof b1);
  std::snprintf(line, sizeof line, "live n=%lu v=%s vbad=%lu",
                static_cast<unsigned long>(d.live_n), b1,
                static_cast<unsigned long>(d.live_v_bad));
  drawRowText(1, line, uiPalette().ink);

  std::snprintf(line, sizeof line, " gap last=%lu min=%lu",
                static_cast<unsigned long>(d.live_gap_last),
                static_cast<unsigned long>(d.live_gap_min));
  drawRowText(2, line, uiPalette().ink);

  std::snprintf(line, sizeof line, " gap max=%lu slow=%lu",
                static_cast<unsigned long>(d.live_gap_max),
                static_cast<unsigned long>(d.live_gap_over));
  drawRowText(3, line, uiPalette().ink);

  std::snprintf(line, sizeof line, " fast=%lu over512=%lu",
                static_cast<unsigned long>(d.live_gap_under),
                static_cast<unsigned long>(d.live_over_512));
  drawRowText(4, line, uiPalette().ink);

  std::snprintf(line, sizeof line, " len last=%lu max=%lu",
                static_cast<unsigned long>(d.live_len_last),
                static_cast<unsigned long>(d.live_len_max));
  drawRowText(5, line, uiPalette().ink);

  feed::fmtInt(d.minute_v_last, b1, sizeof b1);
  std::snprintf(line, sizeof line, "min  n=%lu v=%s vbad=%lu",
                static_cast<unsigned long>(d.minute_n), b1,
                static_cast<unsigned long>(d.minute_v_bad));
  drawRowText(6, line, uiPalette().ink);

  std::snprintf(line, sizeof line, " gap last=%lu min=%lu",
                static_cast<unsigned long>(d.minute_gap_last),
                static_cast<unsigned long>(d.minute_gap_min));
  drawRowText(7, line, uiPalette().ink);

  std::snprintf(line, sizeof line, " gap max=%lu off=%lu",
                static_cast<unsigned long>(d.minute_gap_max),
                static_cast<unsigned long>(d.minute_gap_off));
  drawRowText(8, line, uiPalette().ink);

  std::snprintf(line, sizeof line, " len last=%lu max=%lu",
                static_cast<unsigned long>(d.minute_len_last),
                static_cast<unsigned long>(d.minute_len_max));
  drawRowText(9, line, uiPalette().ink);

  feed::fmtInt(d.minute_points_last, b1, sizeof b1);
  feed::fmtInt(d.minute_interval_last, b2, sizeof b2);
  std::snprintf(line, sizeof line, " pts=%s int=%s full=%d", b1, b2,
                d.minute_full_last ? 1 : 0);
  drawRowText(10, line, uiPalette().ink);

  std::snprintf(line, sizeof line, " dsk=%u/%u shape=%lu part=%lu",
                static_cast<unsigned>(d.minute_disk_count_last),
                static_cast<unsigned>(d.minute_disk_total_last),
                static_cast<unsigned long>(d.minute_shape_bad),
                static_cast<unsigned long>(d.minute_shape_partial));
  drawRowText(11, line, uiPalette().ink);

  std::snprintf(line, sizeof line, "order ok=%lu bad=%lu",
                static_cast<unsigned long>(d.order_ok),
                static_cast<unsigned long>(d.order_bad));
  drawRowText(12, line, uiPalette().ink);

  std::snprintf(line, sizeof line, " t-match=%lu t-diff=%lu",
                static_cast<unsigned long>(d.t_match),
                static_cast<unsigned long>(d.t_differ));
  drawRowText(13, line, uiPalette().ink);

  drawVerdictRow(14, d);
}

void drawSubPage2(const feed::Diag& d, uint32_t ageS) {
  char line[64];
  char r1[64];
  char r2[64];

  std::snprintf(line, sizeof line, "DIAG 2/2  age %lus",
                static_cast<unsigned long>(ageS));
  drawRowText(0, line, uiPalette().yellow);

  std::snprintf(line, sizeof line, "errors nj=%lu bj=%lu nk=%lu",
                static_cast<unsigned long>(d.err_not_json),
                static_cast<unsigned long>(d.err_bad_json),
                static_cast<unsigned long>(d.err_no_kind));
  drawRowText(1, line, uiPalette().ink);

  std::snprintf(line, sizeof line, " ovf=%lu other=%lu empty=%lu",
                static_cast<unsigned long>(d.overflow_n),
                static_cast<unsigned long>(d.other_n),
                static_cast<unsigned long>(d.empty_n));
  drawRowText(2, line, uiPalette().ink);

  drawRowText(3, "noval", uiPalette().yellow);
  formatMaskRows(d.noval_mask_last, r1, sizeof r1, r2, sizeof r2);
  drawRowText(4, r1, uiPalette().ink);
  drawRowText(5, r2, uiPalette().ink);

  drawRowText(6, "any", uiPalette().yellow);
  formatMaskRows(d.noval_mask_any, r1, sizeof r1, r2, sizeof r2);
  drawRowText(7, r1, uiPalette().ink);
  drawRowText(8, r2, uiPalette().ink);

  drawRowText(9, "zero", uiPalette().yellow);
  formatMaskRows(d.zero_mask_last, r1, sizeof r1, r2, sizeof r2);
  drawRowText(10, r1, uiPalette().ink);
  drawRowText(11, r2, uiPalette().ink);

  char f0[16], f1[16], f2[16];
  feed::fmtInt(d.fan_rpm_last[0], f0, sizeof f0);
  feed::fmtInt(d.fan_rpm_last[1], f1, sizeof f1);
  feed::fmtInt(d.fan_rpm_last[2], f2, sizeof f2);
  std::snprintf(line, sizeof line, "fans %u: %s/%s/%s",
                static_cast<unsigned>(d.fan_count_last), f0, f1, f2);
  drawRowText(12, line, uiPalette().ink);

  drawRowText(13, "tap page = 1/2   tap footer = back", uiPalette().muted);
  drawRowText(14, "", uiPalette().bg);
}

}  // namespace

void diagViewClear() { tft.fillRect(PAGE_X, PAGE_Y, PAGE_W, PAGE_H, uiPalette().bg); }

void diagViewDraw(const feed::Diag& d, uint32_t nowMs, uint8_t subPage) {
  const uint32_t ageS = (nowMs - d.reset_ms_) / 1000u;
  if (subPage == 0) {
    drawSubPage1(d, ageS);
  } else {
    drawSubPage2(d, ageS);
  }
}
}  // namespace sysv
