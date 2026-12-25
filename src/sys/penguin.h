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
};

// Draw the full 160x140 pet area into s. Deterministic for a given (fx, nowMs).
void drawPenguin(TFT_eSprite& s, const PenguinFx& fx, uint32_t nowMs);
}  // namespace sysv
