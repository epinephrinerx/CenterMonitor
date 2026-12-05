#pragma once
#include <stdint.h>

namespace wifiPortal {
bool begin(uint32_t now);
void tick(uint32_t now);
void cancel(uint32_t now);
bool active();
const char* apPassword();  // Setup AP credential only; never the STA credential.
const char* resultText();
uint32_t remainingSeconds(uint32_t now);
}
