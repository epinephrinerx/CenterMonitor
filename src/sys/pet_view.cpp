#include "pet_view.h"

#include <Arduino.h>
#include <Preferences.h>

#include "penguin.h"
#include "pet.h"

namespace sysv {
namespace {

pet::Engine g_engine;
Preferences g_prefs;
bool g_prefsOk = false;
bool g_retryPending = false;
uint32_t g_failMs = 0;

#ifdef PET_TIMING
uint32_t g_drawMaxUs = 0;
uint32_t g_timingWinMs = 0;
#endif

}  // namespace

void petViewBegin() {
  g_prefsOk = g_prefs.begin("sysmonesp", false);
  int32_t aura = pet::AURA_START;
  if (!g_prefsOk) {
    Serial.println("# err nvs open");
  } else {
    aura = g_prefs.getInt("aura", pet::AURA_START);
  }
  g_retryPending = false;
  g_failMs = 0;
  g_engine.begin(aura, millis());
}

void petViewTick(const feed::Live* live, feed::Link link, uint32_t nowMs) {
  g_engine.tick(live, link, nowMs);

  if (g_prefsOk && g_engine.needsSave(nowMs) &&
      (!g_retryPending ||
       static_cast<uint32_t>(nowMs - g_failMs) >= pet::SAVE_MS)) {
    const int32_t aura = g_engine.aura();
    const size_t written = g_prefs.putInt("aura", aura);
    if (written == 4) {
      g_engine.markSaved(nowMs);
      g_retryPending = false;
      Serial.printf("# nvs aura=%ld\n", static_cast<long>(aura));
    } else {
      Serial.println("# err nvs aura");
      g_failMs = nowMs;
      g_retryPending = true;
    }
  }
}

void petViewDraw(TFT_eSprite& s, uint32_t nowMs) {
  petViewDraw(s, nowMs, PetDrawOpts{false, pet::Mood::Waiting, false});
}

void petViewDraw(TFT_eSprite& s, uint32_t nowMs, const PetDrawOpts& o) {
  const PenguinFx fx{
      o.overrideMood ? o.mood : g_engine.mood(),
      pet::rank(g_engine.aura()),
      g_engine.lastDelta(),
      static_cast<uint32_t>(nowMs - g_engine.lastDeltaMs()),
      o.light,
      o.scale,
  };

#ifdef PET_TIMING
  const uint32_t t0 = micros();
  drawPenguin(s, fx, nowMs);
  const uint32_t dt = static_cast<uint32_t>(micros() - t0);
  if (dt > g_drawMaxUs) g_drawMaxUs = dt;
  if (g_timingWinMs == 0) g_timingWinMs = nowMs;
  if (static_cast<uint32_t>(nowMs - g_timingWinMs) >= 5000) {
    Serial.printf("# pet draw max=%lu\n", static_cast<unsigned long>(g_drawMaxUs));
    g_drawMaxUs = 0;
    g_timingWinMs = nowMs;
  }
#else
  drawPenguin(s, fx, nowMs);
#endif
}

void petViewTap() {
  g_engine.tap();
}

PetHud petHud() {
  PetHud hud;
  hud.aura = g_engine.aura();
  hud.level = pet::level(hud.aura);
  hud.rank = pet::rank(hud.aura);
  hud.mood = pet::moodWord(g_engine.mood());
  hud.message = g_engine.message();
  hud.page = g_engine.page();
  hud.pages = g_engine.pages();
  return hud;
}
}  // namespace sysv
