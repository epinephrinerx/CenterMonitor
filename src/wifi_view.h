#pragma once
#include <stdint.h>
#include "wifictl.h"

void wifiDraw(wifictl::State state, const char* ssid, const char* ip, int rssi,
              const char* data, const char* clock, bool tapAgain, bool full,
              const char* date);
void wifiSetupDraw(const char* apPass, const char* result, uint32_t remaining, bool full,
                   const char* date);
