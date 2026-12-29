#pragma once
#include <TFT_eSPI.h>
#include "pet.h"

namespace sysv {
struct PenguinFx {
  pet::Mood mood;
  const char* rank;     // pet::rank(aura), drawn at the top right (step 13)
  int32_t delta;        // lastDelta, 0 = none
  uint32_t deltaAgeMs;  // nowMs - lastDeltaMs; popup shown while < 1500
  bool light;           // white background with dark labels (Center screen)
  pet::Scale scale;     // {1,1} or zero = full size; no initialiser, this stays a C++11 aggregate
};

// Draw the pet area (160x140 times fx.scale) into the top left of s. Deterministic for a given (fx, nowMs).
void drawPenguin(TFT_eSprite& s, const PenguinFx& fx, uint32_t nowMs);
}  // namespace sysv
