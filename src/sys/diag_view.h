#pragma once
#include <stdint.h>

#include "diag.h"

// Diagnostic page drawn straight to the TFT in rect (0, 30, 320, 196).
// Two sub-pages (0 = 1/2, 1 = 2/2).

namespace sysv {
void diagViewClear();
void diagViewDraw(const feed::Diag& d, uint32_t nowMs, uint8_t subPage);
}  // namespace sysv
