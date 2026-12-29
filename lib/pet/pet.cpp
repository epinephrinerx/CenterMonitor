#include "pet.h"

#include <cstring>

namespace pet {

namespace {

int32_t clampAura(int32_t aura) {
  if (aura < AURA_MIN) return AURA_MIN;
  if (aura > AURA_MAX) return AURA_MAX;
  return aura;
}

bool appendStr(char* out, size_t cap, size_t& pos, const char* str) {
  while (*str != '\0' && pos + 1 < cap) {
    out[pos++] = *str++;
  }
  return *str == '\0';
}

void formatTokenValue(const char* name, size_t nameLen, const feed::Live* live,
                      char* buf, size_t bufCap) {
  if (live == nullptr) {
    std::strncpy(buf, "--", bufCap);
    buf[bufCap - 1] = '\0';
    return;
  }

  auto match = [&](const char* lit) {
    return std::strlen(lit) == nameLen && std::strncmp(name, lit, nameLen) == 0;
  };

  if (match("cpu")) {
    feed::fmtInt(live->cpu, buf, bufCap);
    if (std::strcmp(buf, "--") != 0) std::strncat(buf, "%", bufCap - std::strlen(buf) - 1);
  } else if (match("gpu")) {
    feed::fmtInt(live->gpu, buf, bufCap);
    if (std::strcmp(buf, "--") != 0) std::strncat(buf, "%", bufCap - std::strlen(buf) - 1);
  } else if (match("cpu_temp")) {
    feed::fmtInt(live->cpu_temp, buf, bufCap);
    if (std::strcmp(buf, "--") != 0) std::strncat(buf, "C", bufCap - std::strlen(buf) - 1);
  } else if (match("gpu_temp")) {
    feed::fmtInt(live->gpu_temp, buf, bufCap);
    if (std::strcmp(buf, "--") != 0) std::strncat(buf, "C", bufCap - std::strlen(buf) - 1);
  } else if (match("cpu_clock")) {
    feed::fmtFixed(live->cpu_clock_ghz, 2, buf, bufCap);
    if (std::strcmp(buf, "--") != 0) std::strncat(buf, "G", bufCap - std::strlen(buf) - 1);
  } else if (match("gpu_w")) {
    feed::fmtFixed(live->gpu_power_w, 0, buf, bufCap);
    if (std::strcmp(buf, "--") != 0) std::strncat(buf, "W", bufCap - std::strlen(buf) - 1);
  } else if (match("fan")) {
    int count = live->fan_count < feed::MAX_FANS ? live->fan_count : feed::MAX_FANS;
    int32_t maxRpm = -1;
    for (int i = 0; i < count; ++i) {
      int32_t rpm = live->fans[i].rpm;
      if (rpm != feed::NO_INT && rpm >= 0 && rpm > maxRpm) {
        maxRpm = rpm;
      }
    }
    if (maxRpm < 0) {
      std::strncpy(buf, "--", bufCap);
      buf[bufCap - 1] = '\0';
    } else {
      feed::fmtInt(maxRpm, buf, bufCap);
      if (std::strcmp(buf, "--") != 0) std::strncat(buf, " rpm", bufCap - std::strlen(buf) - 1);
    }
  } else if (match("ram")) {
    feed::fmtUsedTotal(live->ram_used_gb, live->ram_total_gb, buf, bufCap);
    if (std::strcmp(buf, "--") != 0) std::strncat(buf, "G", bufCap - std::strlen(buf) - 1);
  } else {
    buf[0] = '\0';
  }
}

bool isKnownToken(const char* name, size_t len) {
  const char* const kTokens[] = {"cpu", "gpu", "cpu_temp", "gpu_temp",
                                 "cpu_clock", "gpu_w", "fan", "ram"};
  for (const char* t : kTokens) {
    if (std::strlen(t) == len && std::strncmp(name, t, len) == 0) {
      return true;
    }
  }
  return false;
}

}  // namespace

const char* moodWord(Mood m) {
  switch (m) {
    case Mood::Waiting: return "waiting";
    case Mood::Asleep: return "asleep";
    case Mood::Chill: return "chill";
    case Mood::Vibing: return "vibing";
    case Mood::Grinding: return "grinding";
    case Mood::Cooking: return "cooking";
    case Mood::Meltdown: return "meltdown";
  }
  return "waiting";
}

Mood rawMood(const feed::Live* live, feed::Link link) {
  if (link == feed::Link::Waiting) return Mood::Waiting;
  if (link == feed::Link::Lost) return Mood::Asleep;
  if (live == nullptr) return Mood::Vibing;

  bool heatKnown = (live->cpu_temp != feed::NO_INT || live->gpu_temp != feed::NO_INT);
  int32_t heat = feed::NO_INT;
  if (live->cpu_temp != feed::NO_INT && live->gpu_temp != feed::NO_INT) {
    heat = live->cpu_temp > live->gpu_temp ? live->cpu_temp : live->gpu_temp;
  } else if (live->cpu_temp != feed::NO_INT) {
    heat = live->cpu_temp;
  } else if (live->gpu_temp != feed::NO_INT) {
    heat = live->gpu_temp;
  }

  bool loadKnown = (live->cpu != feed::NO_INT || live->gpu != feed::NO_INT);
  int32_t load = feed::NO_INT;
  if (live->cpu != feed::NO_INT && live->gpu != feed::NO_INT) {
    load = live->cpu > live->gpu ? live->cpu : live->gpu;
  } else if (live->cpu != feed::NO_INT) {
    load = live->cpu;
  } else if (live->gpu != feed::NO_INT) {
    load = live->gpu;
  }

  if (heatKnown && heat >= 88) return Mood::Meltdown;
  if (heatKnown && heat >= 75) return Mood::Cooking;
  if (loadKnown && load >= 70) return Mood::Grinding;
  if (loadKnown && load < 15 && (!heatKnown || heat < 60)) return Mood::Chill;
  return Mood::Vibing;
}

int32_t auraDelta(Mood m) {
  switch (m) {
    case Mood::Chill: return 2;
    case Mood::Vibing: return 1;
    case Mood::Grinding: return 3;
    case Mood::Cooking: return -2;
    case Mood::Meltdown: return -5;
    case Mood::Waiting:
    case Mood::Asleep: return 0;
  }
  return 0;
}

int level(int32_t aura) {
  if (aura < 0) aura = 0;
  int lvl = 1 + static_cast<int>(aura / 400);
  return lvl > 99 ? 99 : lvl;
}

const char* rank(int32_t aura) {
  if (aura < 500) return "N";
  if (aura < 1500) return "R";
  if (aura < 3000) return "SR";
  if (aura < 6000) return "SSR";
  return "UR";
}

uint8_t pageCount(Mood m) {
  switch (m) {
    case Mood::Waiting: return 1;
    case Mood::Asleep: return 2;
    default: return 3;
  }
}

const char* templateFor(Mood m, uint8_t index) {
  if (index >= pageCount(m)) return nullptr;
  switch (m) {
    case Mood::Waiting:
      return "waiting for SystemMonitor on USB...";
    case Mood::Asleep:
      return index == 0 ? "no data for a while. is SystemMonitor running?"
                        : "zzz... wake me up when the pc is back.";
    case Mood::Chill:
      if (index == 0) return "cpu {cpu} at {cpu_temp}. ice cold. we chillin.";
      if (index == 1) return "ram {ram}. plenty of room, no stress.";
      return "gpu {gpu} at {gpu_temp}. lowkey peaceful rn.";
    case Mood::Vibing:
      if (index == 0) return "cpu {cpu}, gpu {gpu}. steady vibes, no cap.";
      if (index == 1) return "temps {cpu_temp} / {gpu_temp}. all good fr.";
      return "fans at {fan}. smooth sailing.";
    case Mood::Grinding:
      if (index == 0) return "cpu {cpu} at {cpu_clock}. we grinding rn.";
      if (index == 1) return "gpu {gpu} pulling {gpu_w}. locked in.";
      return "ram {ram}. big brain workload.";
    case Mood::Cooking:
      if (index == 0) return "fans at {fan}. sweating fr. maybe close a tab or two.";
      if (index == 1) return "cpu {cpu_temp}, gpu {gpu_temp}. getting toasty in here.";
      return "gpu pulling {gpu_w}. kinda cooked ngl.";
    case Mood::Meltdown:
      if (index == 0) return "cpu {cpu_temp}!! not a drill. save your work.";
      if (index == 1) return "gpu {gpu_temp} at {gpu_w}. i am literally melting.";
      return "fans screaming at {fan}. pls let me rest.";
  }
  return nullptr;
}

void render(const char* tpl, const feed::Live* live, char* out, size_t cap) {
  if (cap == 0 || out == nullptr) return;
  if (tpl == nullptr) {
    out[0] = '\0';
    return;
  }

  size_t pos = 0;
  const char* p = tpl;
  while (*p != '\0' && pos + 1 < cap) {
    if (*p == '{') {
      const char* close = std::strchr(p + 1, '}');
      if (close != nullptr) {
        size_t nameLen = static_cast<size_t>(close - (p + 1));
        if (isKnownToken(p + 1, nameLen)) {
          char val[32];
          formatTokenValue(p + 1, nameLen, live, val, sizeof(val));
          appendStr(out, cap, pos, val);
          p = close + 1;
          continue;
        }
      }
    }
    out[pos++] = *p++;
  }
  out[pos] = '\0';
}

void Engine::begin(int32_t aura, uint32_t nowMs) {
  aura_ = clampAura(aura);
  savedAura_ = aura_;
  lastSaveMs_ = nowMs;

  mood_ = Mood::Waiting;
  candidate_ = Mood::Waiting;
  hasCandidate_ = false;
  candidateMs_ = 0;

  hasTicked_ = false;
  lastTickMs_ = 0;
  lastTickOk_ = false;
  okTimeMs_ = 0;

  lastDelta_ = 0;
  lastDeltaMs_ = 0;

  page_ = 0;
  pageMs_ = 0;
  tapPending_ = false;

  feed::clear(liveCopy_);
  hasLive_ = false;
  message_[0] = '\0';
}

void Engine::tick(const feed::Live* live, feed::Link link, uint32_t nowMs) {
  if (live != nullptr) {
    liveCopy_ = *live;
    hasLive_ = true;
  }

  Mood raw = rawMood(hasLive_ ? &liveCopy_ : nullptr, link);
  bool moodChanged = false;

  if (!hasTicked_) {
    mood_ = raw;
    hasCandidate_ = false;
    moodChanged = true;
  } else {
    if (raw == Mood::Waiting || raw == Mood::Asleep ||
        mood_ == Mood::Waiting || mood_ == Mood::Asleep) {
      if (raw != mood_) {
        mood_ = raw;
        moodChanged = true;
      }
      hasCandidate_ = false;
    } else if (raw == mood_) {
      hasCandidate_ = false;
    } else {
      if (!hasCandidate_ || candidate_ != raw) {
        candidate_ = raw;
        candidateMs_ = nowMs;
        hasCandidate_ = true;
      } else if (static_cast<uint32_t>(nowMs - candidateMs_) >= MOOD_HOLD_MS) {
        mood_ = candidate_;
        hasCandidate_ = false;
        moodChanged = true;
      }
    }
  }

  if (moodChanged) {
    page_ = 1;
    pageMs_ = nowMs;
    tapPending_ = false;
    renderCurrent();
  } else if (tapPending_) {
    pageMs_ = nowMs;
    tapPending_ = false;
  } else if (static_cast<uint32_t>(nowMs - pageMs_) >= PAGE_MS) {
    uint8_t pc = pageCount(mood_);
    page_ = (page_ >= pc) ? 1 : static_cast<uint8_t>(page_ + 1);
    pageMs_ = nowMs;
    renderCurrent();
  }

  if (!hasTicked_) {
    hasTicked_ = true;
    lastTickMs_ = nowMs;
    lastTickOk_ = (link == feed::Link::Ok);
  } else {
    if (link == feed::Link::Ok) {
      if (lastTickOk_) {
        uint32_t dt = static_cast<uint32_t>(nowMs - lastTickMs_);
        if (dt > 2000) dt = 2000;
        okTimeMs_ += dt;
        while (okTimeMs_ >= AURA_STEP_MS) {
          okTimeMs_ -= AURA_STEP_MS;
          int32_t prev = aura_;
          int32_t next = clampAura(prev + auraDelta(mood_));
          aura_ = next;
          int32_t d = next - prev;
          if (d != 0) {
            lastDelta_ = d;
            lastDeltaMs_ = nowMs;
          }
        }
      }
      lastTickOk_ = true;
    } else {
      lastTickOk_ = false;
    }
    lastTickMs_ = nowMs;
  }
}

void Engine::tap() {
  if (!hasTicked_) return;
  uint8_t pc = pageCount(mood_);
  page_ = (page_ >= pc) ? 1 : static_cast<uint8_t>(page_ + 1);
  tapPending_ = true;
  renderCurrent();
}

void Engine::renderCurrent() {
  const char* tpl = templateFor(mood_, static_cast<uint8_t>(page_ - 1));
  render(tpl, hasLive_ ? &liveCopy_ : nullptr, message_, sizeof(message_));
}

Mood Engine::mood() const { return mood_; }
int32_t Engine::aura() const { return aura_; }
const char* Engine::message() const { return message_; }
uint8_t Engine::page() const { return page_; }
uint8_t Engine::pages() const { return hasTicked_ ? pageCount(mood_) : 0; }
int32_t Engine::lastDelta() const { return lastDelta_; }
uint32_t Engine::lastDeltaMs() const { return lastDeltaMs_; }

int32_t scaled(int32_t v, Scale k) {
  if (k.num <= 0 || k.den <= 0) return v;
  const int64_t p = static_cast<int64_t>(v) * k.num;
  const int64_t half = k.den / 2;
  return static_cast<int32_t>((p >= 0 ? p + half : p - half) / k.den);
}

bool Engine::needsSave(uint32_t nowMs) const {
  return aura_ != savedAura_ &&
         static_cast<uint32_t>(nowMs - lastSaveMs_) >= SAVE_MS;
}

void Engine::markSaved(uint32_t nowMs) {
  savedAura_ = aura_;
  lastSaveMs_ = nowMs;
}

}  // namespace pet
