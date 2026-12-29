#pragma once
#include <TFT_eSPI.h>
#include "feed.h"
#include "fmt.h"
#include "pet.h"

namespace sysv {
struct PetHud {
  int32_t aura;          // feed::NO_INT when not available
  int level;             // 0 = not available
  const char* rank;      // "" = none
  const char* mood;      // short lower-case word shown in the pet area, e.g. "cooking"
  const char* message;   // text for the message box ("" = none); must stay valid until the next petViewTick/petViewTap
  uint8_t page, pages;   // message page, e.g. 1/3. pages 0 = hide
};

void petViewBegin();                                   // once in setup, after NVS is ready
// Called once per second and right after each live line (live is nullptr before the first live line).
void petViewTick(const feed::Live* live, feed::Link link, uint32_t nowMs);
// Draw the 160×140 pet area into `s` (already created by the UI, 16- or 8-bit). Called every 66 ms.
// Not called when the pet sprite could not be allocated (§6).
void petViewDraw(TFT_eSprite& s, uint32_t nowMs);
// ตัวเลือกของหน้า Center: override หน้าตาที่วาด (Engine ไม่รู้) และพื้นสว่าง
struct PetDrawOpts {
  bool overrideMood;
  pet::Mood mood;
  bool light;
  pet::Scale scale;    // zero-initialised = full size
};
void petViewDraw(TFT_eSprite& s, uint32_t nowMs, const PetDrawOpts& o);
void petViewTap();  // short tap outside the rotate button (§6.1a)
PetHud petHud();
}  // namespace sysv
