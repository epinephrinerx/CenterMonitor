#pragma once
#include <stdint.h>
enum class Src : uint8_t { None, Live, Lost };
Src sysState(bool everLive, uint32_t lastLiveMs, uint32_t nowMs);
Src aiState(bool hasSnap, uint32_t secsSinceFrame);
enum class MenuHit : uint8_t { None, Center, System, Ai, Rotate, Wifi };
MenuHit menuHit(int x, int y, int screenW);
