#include "menu_logic.h"

#include "fmt.h"

Src sysState(bool everLive, uint32_t lastLiveMs, uint32_t nowMs) {
  if (!everLive) return Src::None;
  return feed::linkStatus(true, lastLiveMs, nowMs) == feed::Link::Lost
             ? Src::Lost : Src::Live;
}

Src aiState(bool hasSnap, uint32_t secsSinceFrame) {
  if (!hasSnap) return Src::None;
  return secsSinceFrame >= 180 ? Src::Lost : Src::Live;
}
