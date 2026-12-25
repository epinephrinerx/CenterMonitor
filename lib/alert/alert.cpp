#include "alert.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace alert {
namespace {

constexpr int NAME_MAX_CHARS = 10;
constexpr int HOT_C = 75, MELTDOWN_C = 88, LOAD_PCT = 70;

struct Out {
  Item* items;
  uint8_t cap;
  uint8_t n;
};

Item* next(Out& o, Kind kind) {
  if (o.items == nullptr || o.n >= o.cap) return nullptr;
  Item* it = &o.items[o.n++];
  it->kind = kind;
  it->text[0] = '\0';
  it->brief[0] = '\0';
  return it;
}

void addText(Out& o, Kind kind, const char* text, const char* brief) {
  Item* it = next(o, kind);
  if (it == nullptr) return;
  snprintf(it->text, TEXT_LEN, "%s", text);
  snprintf(it->brief, BRIEF_LEN, "%s", brief);
}

bool known(int32_t v) { return v != feed::NO_INT; }

// ตัวที่ค่าสูงกว่า เท่ากันใช้ CPU; ค่าที่ไม่ทราบไม่นับ
bool pickCpu(int32_t cpu, int32_t gpu) {
  if (!known(gpu)) return true;
  if (!known(cpu)) return false;
  return cpu >= gpu;
}

void addHeat(Out& o, const SysIn& s) {
  if (!known(s.cpuTemp) && !known(s.gpuTemp)) return;
  const bool cpu = pickCpu(s.cpuTemp, s.gpuTemp);
  const int32_t heat = cpu ? s.cpuTemp : s.gpuTemp;
  if (heat < HOT_C) return;
  char buf[TEXT_LEN];
  snprintf(buf, sizeof buf, "%s %ldC %s", cpu ? "CPU" : "GPU", static_cast<long>(heat),
           heat >= MELTDOWN_C ? "very hot" : "hot");
  char brief[BRIEF_LEN];
  snprintf(brief, sizeof brief, "%s %ldC", cpu ? "CPU" : "GPU", static_cast<long>(heat));
  addText(o, heat >= MELTDOWN_C ? Kind::Meltdown : Kind::Hot, buf, brief);
}

void addLoad(Out& o, const SysIn& s) {
  if (!known(s.cpu) && !known(s.gpu)) return;
  const bool cpu = pickCpu(s.cpu, s.gpu);
  const int32_t load = cpu ? s.cpu : s.gpu;
  if (load < LOAD_PCT) return;
  char buf[TEXT_LEN];
  snprintf(buf, sizeof buf, "%s %ld%% load", cpu ? "CPU" : "GPU", static_cast<long>(load));
  char brief[BRIEF_LEN];
  snprintf(brief, sizeof brief, "%s %ld%%", cpu ? "CPU" : "GPU", static_cast<long>(load));
  addText(o, Kind::HighLoad, buf, brief);
}

void addQuota(Out& o, const QuotaIn& q, Kind kind, const char* word) {
  char name[NAME_MAX_CHARS + 1];
  snprintf(name, sizeof name, "%s", q.name);
  char pct[8] = "--";
  if (q.hasPct && !isnan(q.pct)) {
    float p = q.pct < 0.0f ? 0.0f : (q.pct > 100.0f ? 100.0f : q.pct);
    snprintf(pct, sizeof pct, "%ld%%", lroundf(p));
  }
  char buf[TEXT_LEN];
  snprintf(buf, sizeof buf, "%s %s %s", name, pct, word);
  char brief[BRIEF_LEN];
  snprintf(brief, sizeof brief, "%.8s %s", q.name, pct);
  addText(o, kind, buf, brief);
}

bool usable(const QuotaIn& q) {
  return q.name != nullptr && q.name[0] != '\0' && !q.stale;
}

}  // namespace

uint8_t collect(const SysIn& s, const AiIn& a, Item* out, uint8_t cap) {
  Out o{out, cap, 0};
  if (s.lost) addText(o, Kind::SysLost, "SystemMonitor lost", "System lost");
  if (a.lost) addText(o, Kind::AiLost, "AIMonitor lost", "AI lost");
  if (s.live && !s.lost) {
    addHeat(o, s);
    addLoad(o, s);
  }
  if (a.live && !a.lost) {
    const uint8_t n = a.count > 6 ? 6 : a.count;
    for (uint8_t i = 0; i < n; i++) {
      if (usable(a.q[i]) && a.q[i].sev == SEV_CRITICAL) {
        addQuota(o, a.q[i], Kind::QuotaCritical, "critical");
      }
    }
    for (uint8_t i = 0; i < n; i++) {
      if (usable(a.q[i]) && (a.q[i].sev == SEV_HIGH || a.q[i].sev == SEV_VERY_HIGH)) {
        addQuota(o, a.q[i], Kind::QuotaHigh, "high");
      }
    }
  }
  return o.n;
}

Led ledFor(const Item* items, uint8_t n) {
  if (items == nullptr || n == 0) return Led::Off;
  Led led = Led::Yellow;
  for (uint8_t i = 0; i < n; i++) {
    if (items[i].kind == Kind::Meltdown || items[i].kind == Kind::QuotaCritical) {
      led = Led::Red;
    }
  }
  return led;
}

bool fromSystem(Kind k) {
  return k == Kind::SysLost || k == Kind::Meltdown || k == Kind::Hot || k == Kind::HighLoad;
}

bool isRed(Kind k) { return k == Kind::Meltdown || k == Kind::QuotaCritical; }

bool moodFor(const Item* items, uint8_t n, pet::Mood& out) {
  if (items == nullptr || n == 0) return false;
  bool grinding = false;
  for (uint8_t i = 0; i < n; i++) {
    const Kind k = items[i].kind;
    if (isRed(k)) {
      out = pet::Mood::Meltdown;
      return true;
    }
    if (k == Kind::Hot || k == Kind::HighLoad || k == Kind::QuotaHigh) grinding = true;
  }
  // ที่เหลือมีแต่ SysLost / AiLost
  out = grinding ? pet::Mood::Grinding : pet::Mood::Waiting;
  return true;
}

}  // namespace alert
