#include "diag_view.h"

#include <TFT_eSPI.h>

#include <cstdio>
#include <cstring>

#include "../ui_text.h"
#include "fmt.h"

extern TFT_eSPI tft;

namespace sysv {
namespace {

constexpr uint16_t rgb(uint32_t hex) {
  return ((hex >> 8) & 0xF800) | ((hex >> 5) & 0x07E0) | ((hex >> 3) & 0x001F);
}
const uint16_t C_BG = rgb(0x0b0b14);
const uint16_t C_YELLOW = rgb(0xffc400);
const uint16_t C_INK = rgb(0xffffff);
const uint16_t C_MUTED = rgb(0x8a8fa8);
const uint16_t C_OK = rgb(0x4ade80);
const uint16_t C_FAIL = rgb(0xff5a5a);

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
  tft.fillRect(PAGE_X, y, PAGE_W, dy, C_BG);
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
    tft.setTextColor(C_YELLOW, C_BG);
    uiDrawString(tft, buf, ROW_X, textY, Face::Small);
    const int xRest = ROW_X + uiTextWidth(tft, buf, Face::Small);
    *space = ' ';
    tft.setTextColor(color, C_BG);
    uiDrawString(tft, space, xRest, textY, Face::Small);
  } else {
    tft.setTextColor(buf[0] != ' ' ? C_YELLOW : color, C_BG);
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
      return C_OK;
    case feed::Verdict::Fail:
      return C_FAIL;
    case feed::Verdict::NotEnough:
    default:
      return C_MUTED;
  }
}

void drawVerdictRow(int row, const feed::Diag& d) {
  const int dy = rowDy();
  const int y = rowY0() + row * dy;
  tft.fillRect(PAGE_X, y, PAGE_W, dy, C_BG);
  tft.setTextDatum(TL_DATUM);
  tft.setTextWrap(false);
  const int textY = y - uiYOffset(tft, Face::Small);

  int x = ROW_X;
  const char* prefix = "VERDICT ";
  tft.setTextColor(C_YELLOW, C_BG);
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
    tft.setTextColor(C_INK, C_BG);
    uiDrawString(tft, items[i].label, x, textY, Face::Small);
    x += uiTextWidth(tft, items[i].label, Face::Small);

    const char* w = verdictWord(items[i].v);
    tft.setTextColor(verdictColor(items[i].v), C_BG);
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
  drawRowText(0, line, C_YELLOW);

  feed::fmtInt(d.live_v_last, b1, sizeof b1);
  std::snprintf(line, sizeof line, "live n=%lu v=%s vbad=%lu",
                static_cast<unsigned long>(d.live_n), b1,
                static_cast<unsigned long>(d.live_v_bad));
  drawRowText(1, line, C_INK);

  std::snprintf(line, sizeof line, " gap last=%lu min=%lu",
                static_cast<unsigned long>(d.live_gap_last),
                static_cast<unsigned long>(d.live_gap_min));
  drawRowText(2, line, C_INK);

  std::snprintf(line, sizeof line, " gap max=%lu slow=%lu",
                static_cast<unsigned long>(d.live_gap_max),
                static_cast<unsigned long>(d.live_gap_over));
  drawRowText(3, line, C_INK);

  std::snprintf(line, sizeof line, " fast=%lu over512=%lu",
                static_cast<unsigned long>(d.live_gap_under),
                static_cast<unsigned long>(d.live_over_512));
  drawRowText(4, line, C_INK);

  std::snprintf(line, sizeof line, " len last=%lu max=%lu",
                static_cast<unsigned long>(d.live_len_last),
                static_cast<unsigned long>(d.live_len_max));
  drawRowText(5, line, C_INK);

  feed::fmtInt(d.minute_v_last, b1, sizeof b1);
  std::snprintf(line, sizeof line, "min  n=%lu v=%s vbad=%lu",
                static_cast<unsigned long>(d.minute_n), b1,
                static_cast<unsigned long>(d.minute_v_bad));
  drawRowText(6, line, C_INK);

  std::snprintf(line, sizeof line, " gap last=%lu min=%lu",
                static_cast<unsigned long>(d.minute_gap_last),
                static_cast<unsigned long>(d.minute_gap_min));
  drawRowText(7, line, C_INK);

  std::snprintf(line, sizeof line, " gap max=%lu off=%lu",
                static_cast<unsigned long>(d.minute_gap_max),
                static_cast<unsigned long>(d.minute_gap_off));
  drawRowText(8, line, C_INK);

  std::snprintf(line, sizeof line, " len last=%lu max=%lu",
                static_cast<unsigned long>(d.minute_len_last),
                static_cast<unsigned long>(d.minute_len_max));
  drawRowText(9, line, C_INK);

  feed::fmtInt(d.minute_points_last, b1, sizeof b1);
  feed::fmtInt(d.minute_interval_last, b2, sizeof b2);
  std::snprintf(line, sizeof line, " pts=%s int=%s full=%d", b1, b2,
                d.minute_full_last ? 1 : 0);
  drawRowText(10, line, C_INK);

  std::snprintf(line, sizeof line, " dsk=%u/%u shape=%lu part=%lu",
                static_cast<unsigned>(d.minute_disk_count_last),
                static_cast<unsigned>(d.minute_disk_total_last),
                static_cast<unsigned long>(d.minute_shape_bad),
                static_cast<unsigned long>(d.minute_shape_partial));
  drawRowText(11, line, C_INK);

  std::snprintf(line, sizeof line, "order ok=%lu bad=%lu",
                static_cast<unsigned long>(d.order_ok),
                static_cast<unsigned long>(d.order_bad));
  drawRowText(12, line, C_INK);

  std::snprintf(line, sizeof line, " t-match=%lu t-diff=%lu",
                static_cast<unsigned long>(d.t_match),
                static_cast<unsigned long>(d.t_differ));
  drawRowText(13, line, C_INK);

  drawVerdictRow(14, d);
}

void drawSubPage2(const feed::Diag& d, uint32_t ageS) {
  char line[64];
  char r1[64];
  char r2[64];

  std::snprintf(line, sizeof line, "DIAG 2/2  age %lus",
                static_cast<unsigned long>(ageS));
  drawRowText(0, line, C_YELLOW);

  std::snprintf(line, sizeof line, "errors nj=%lu bj=%lu nk=%lu",
                static_cast<unsigned long>(d.err_not_json),
                static_cast<unsigned long>(d.err_bad_json),
                static_cast<unsigned long>(d.err_no_kind));
  drawRowText(1, line, C_INK);

  std::snprintf(line, sizeof line, " ovf=%lu other=%lu empty=%lu",
                static_cast<unsigned long>(d.overflow_n),
                static_cast<unsigned long>(d.other_n),
                static_cast<unsigned long>(d.empty_n));
  drawRowText(2, line, C_INK);

  drawRowText(3, "noval", C_YELLOW);
  formatMaskRows(d.noval_mask_last, r1, sizeof r1, r2, sizeof r2);
  drawRowText(4, r1, C_INK);
  drawRowText(5, r2, C_INK);

  drawRowText(6, "any", C_YELLOW);
  formatMaskRows(d.noval_mask_any, r1, sizeof r1, r2, sizeof r2);
  drawRowText(7, r1, C_INK);
  drawRowText(8, r2, C_INK);

  drawRowText(9, "zero", C_YELLOW);
  formatMaskRows(d.zero_mask_last, r1, sizeof r1, r2, sizeof r2);
  drawRowText(10, r1, C_INK);
  drawRowText(11, r2, C_INK);

  char f0[16], f1[16], f2[16];
  feed::fmtInt(d.fan_rpm_last[0], f0, sizeof f0);
  feed::fmtInt(d.fan_rpm_last[1], f1, sizeof f1);
  feed::fmtInt(d.fan_rpm_last[2], f2, sizeof f2);
  std::snprintf(line, sizeof line, "fans %u: %s/%s/%s",
                static_cast<unsigned>(d.fan_count_last), f0, f1, f2);
  drawRowText(12, line, C_INK);

  drawRowText(13, "tap page = 1/2   tap footer = back", C_MUTED);
  drawRowText(14, "", C_BG);
}

}  // namespace

void diagViewClear() { tft.fillRect(PAGE_X, PAGE_Y, PAGE_W, PAGE_H, C_BG); }

void diagViewDraw(const feed::Diag& d, uint32_t nowMs, uint8_t subPage) {
  const uint32_t ageS = (nowMs - d.reset_ms_) / 1000u;
  if (subPage == 0) {
    drawSubPage1(d, ageS);
  } else {
    drawSubPage2(d, ageS);
  }
}
}  // namespace sysv
