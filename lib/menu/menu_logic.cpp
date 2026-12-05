#include "menu_logic.h"

#include "fmt.h"
#include "controls.h"

Src sysState(bool everLive, uint32_t lastLiveMs, uint32_t nowMs) {
  if (!everLive) return Src::None;
  return feed::linkStatus(true, lastLiveMs, nowMs) == feed::Link::Lost
             ? Src::Lost : Src::Live;
}

Src aiState(bool hasSnap, uint32_t secsSinceFrame) {
  if (!hasSnap) return Src::None;
  return secsSinceFrame >= 180 ? Src::Lost : Src::Live;
}

MenuHit menuHit(int x, int y, int screenW) {
  if (headerHit(x, y, screenW) == HIT_ROTATE) return MenuHit::Rotate;
  if (headerHit(x, y, screenW) == HIT_THEME) return MenuHit::Wifi;
  if (x >= 5 && x <= 314 && y >= 31 && y <= 113) return MenuHit::Center;
  if (y >= 115 && y <= 235) {
    if (x >= 5 && x <= 158) return MenuHit::System;
    if (x >= 161 && x <= 314) return MenuHit::Ai;
  }
  return MenuHit::None;
}
