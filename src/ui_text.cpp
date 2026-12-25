#include "ui_text.h"

#include <Arduino.h>
#include <pgmspace.h>

#include "fonts/inter_bold_24.h"
#include "fonts/inter_bold_46.h"
#include "fonts/inter_med_10.h"
#include "fonts/inter_med_14.h"
#include "fonts/inter_semi_22.h"

namespace {

constexpr size_t CACHE_CAP = 8;

struct FontSlot {
  TFT_eSPI* gfx;
  Face face;
  uint32_t seq;
  bool loaded;
};

FontSlot g_slots[CACHE_CAP]{};
uint32_t g_seq = 0;
bool g_fallbackLogged = false;

const uint8_t* fontArray(Face f) {
  switch (f) {
    case Face::Small:  return INTER_MED_10;
    case Face::Body:   return INTER_MED_14;
    case Face::Title:  return INTER_SEMI_22;
    case Face::Num:    return INTER_BOLD_24;
    case Face::NumBig: return INTER_BOLD_46;
  }
  return INTER_MED_14;
}

const char* faceName(Face f) {
  switch (f) {
    case Face::Small:  return "Small";
    case Face::Body:   return "Body";
    case Face::Title:  return "Title";
    case Face::Num:    return "Num";
    case Face::NumBig: return "NumBig";
  }
  return "Body";
}

uint8_t fallbackBitmapFont(Face f) {
  switch (f) {
    case Face::Small:  return 1;
    case Face::Body:   return 2;
    case Face::Title:
    case Face::Num:
    case Face::NumBig: return 4;
  }
  return 2;
}

uint32_t readGlyphCount(const uint8_t* arr) {
  return (static_cast<uint32_t>(pgm_read_byte(&arr[0])) << 24) |
         (static_cast<uint32_t>(pgm_read_byte(&arr[1])) << 16) |
         (static_cast<uint32_t>(pgm_read_byte(&arr[2])) << 8) |
         static_cast<uint32_t>(pgm_read_byte(&arr[3]));
}

bool hasHeapFor(const uint8_t* arr) {
  const uint32_t n = readGlyphCount(arr);
  return ESP.getFreeHeap() >= 12u * n + 8192u &&
         ESP.getMaxAllocHeap() >= 4u * n + 4096u;
}

int findSlot(const TFT_eSPI* gfx) {
  for (size_t i = 0; i < CACHE_CAP; ++i) {
    if (g_slots[i].gfx == gfx) return static_cast<int>(i);
  }
  return -1;
}

int allocSlot() {
  for (size_t i = 0; i < CACHE_CAP; ++i) {
    if (g_slots[i].gfx == nullptr) return static_cast<int>(i);
  }
  size_t oldest = 0;
  for (size_t i = 1; i < CACHE_CAP; ++i) {
    if (g_slots[i].seq < g_slots[oldest].seq) oldest = i;
  }
  if (g_slots[oldest].loaded && g_slots[oldest].gfx != nullptr) {
    g_slots[oldest].gfx->unloadFont();
  }
  g_slots[oldest] = {};
  return static_cast<int>(oldest);
}

bool ensureFace(TFT_eSPI& gfx, Face f) {
  int idx = findSlot(&gfx);
  if (idx >= 0 && g_slots[idx].loaded && g_slots[idx].face == f) {
    g_slots[idx].seq = ++g_seq;
    return true;
  }

  if (idx >= 0 && g_slots[idx].loaded) {
    gfx.unloadFont();
    g_slots[idx].loaded = false;
  } else if (idx < 0) {
    idx = allocSlot();
    g_slots[idx].gfx = &gfx;
  }

  const uint8_t* arr = fontArray(f);
  if (!hasHeapFor(arr)) {
    if (!g_fallbackLogged) {
      g_fallbackLogged = true;
      Serial.printf("font fallback %s\n", faceName(f));
    }
    g_slots[idx].seq = ++g_seq;
    return false;
  }

  gfx.loadFont(arr);
  g_slots[idx].face = f;
  g_slots[idx].loaded = true;
  g_slots[idx].seq = ++g_seq;
  return true;
}

// Per-face vertical adjustment by datum group (T*, M*, B*/L_BASELINE),
// bounded to +/-3 px per PHASE8 §11.9.
int32_t yOffset(Face f, uint8_t datum) {
  int group = 0;  // 0: T*, 1: M*, 2: B* / baseline
  if (datum == ML_DATUM || datum == MC_DATUM || datum == MR_DATUM) group = 1;
  else if (datum >= BL_DATUM) group = 2;

  static constexpr int8_t kOffset[5][3] = {
      // T*, M*, B*
      {-2, 0,  2},   // Small  (10px, h=13)
      {-1, 0,  0},   // Body   (14px, h=18)
      {-2, -3, -3},  // Title  (22px, h=26)
      {-3, 1,  0},   // Num    (24px, h=28)
      {2,  3, -2},   // NumBig (46px, h=42, subset)
  };
  return kOffset[static_cast<size_t>(f)][group];
}

}  // namespace

int16_t uiDrawString(TFT_eSPI& gfx, const char* s, int32_t x, int32_t y, Face f) {
  if (ensureFace(gfx, f)) {
    const int32_t dy = yOffset(f, gfx.getTextDatum());
    return gfx.drawString(s, x, y + dy);
  }
  return gfx.drawString(s, x, y, fallbackBitmapFont(f));
}

int16_t uiTextWidth(TFT_eSPI& gfx, const char* s, Face f) {
  if (ensureFace(gfx, f)) {
    return gfx.textWidth(s);
  }
  return gfx.textWidth(s, fallbackBitmapFont(f));
}

int16_t uiFontHeight(TFT_eSPI& gfx, Face f) {
  if (ensureFace(gfx, f)) {
    return gfx.fontHeight();
  }
  return gfx.fontHeight(fallbackBitmapFont(f));
}

int uiYOffset(TFT_eSPI& gfx, Face f) {
  if (!ensureFace(gfx, f)) return 0;
  return static_cast<int>(yOffset(f, gfx.getTextDatum()));
}

void uiRelease(TFT_eSPI& gfx) {
  const int idx = findSlot(&gfx);
  if (idx >= 0) {
    if (g_slots[idx].loaded) gfx.unloadFont();
    g_slots[idx] = {};
  } else {
    gfx.unloadFont();
  }
}

void uiResetFallbackLog() { g_fallbackLogged = false; }
