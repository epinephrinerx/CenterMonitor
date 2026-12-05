// Pure feed v2 parser. No Arduino.h, no TFT headers: ArduinoJson and the C++
// standard library only, so the same code runs on the board and in tests.

#include "feed.h"

#include <ArduinoJson.h>

#include <cmath>
#include <cstring>

namespace feed {
namespace {

// --- byte-counting reader -------------------------------------------------
// ArduinoJson cannot tell how many bytes it consumed from a char*, so we feed
// it through a reader that advances a cursor we own. For an object root the
// deserializer stops right after the closing '}', which is what §3.1 step 5
// needs to spot trailing bytes.

struct Cursor {
  const char* p;
  const char* end;
};

struct CountReader {
  Cursor* c;

  int read() {
    if (c->p >= c->end) return -1;
    return static_cast<unsigned char>(*c->p++);
  }

  size_t readBytes(char* buffer, size_t length) {
    size_t n = 0;
    while (n < length && c->p < c->end) buffer[n++] = *c->p++;
    return n;
  }
};

// --- field conversion rules (§3.2) ---------------------------------------

int32_t toInt(JsonVariantConst v) {
  if (v.is<int32_t>()) {
    const int32_t n = v.as<int32_t>();
    return n == NO_INT ? NO_INT : n;   // INT32_MIN is reserved for "no value"
  }
  if (v.is<float>()) {
    const double d = v.as<double>();
    if (!std::isfinite(d)) return NO_INT;
    // Check [INT32_MIN+1, INT32_MAX] after rounding before calling lround()
    // so a 32-bit long on ESP32 cannot overflow.
    const double minD = static_cast<double>(NO_INT) + 1.0;
    const double maxD = static_cast<double>(INT32_MAX);
    if (d <= minD - 0.5 || d >= maxD + 0.5) return NO_INT;
    return static_cast<int32_t>(std::lround(d));
  }
  return NO_INT;
}

float toFloat(JsonVariantConst v) {
  if (!v.is<float>()) return NAN;
  const float f = static_cast<float>(v.as<double>());
  return std::isfinite(f) ? f : NAN;
}

// Cut `n` bytes of `s` back to a UTF-8 character boundary.
size_t utf8SafeCut(const char* s, size_t n) {
  while (n > 0) {
    size_t lead = n - 1;
    while (lead > 0 && (static_cast<unsigned char>(s[lead]) & 0xC0) == 0x80) --lead;
    const unsigned char b = static_cast<unsigned char>(s[lead]);
    size_t seq = 0;
    if (b >= 0xC0 && b < 0xE0) seq = 2;
    else if (b >= 0xE0 && b < 0xF0) seq = 3;
    else if (b >= 0xF0 && b < 0xF8) seq = 4;
    else break;                          // single byte or invalid lead byte
    if (lead + seq <= n) break;          // the whole sequence fits
    n = lead;
  }
  return n;
}

void copyString(JsonVariantConst v, char* out, size_t cap) {
  if (cap == 0) return;
  out[0] = '\0';
  if (!v.is<const char*>()) return;
  const char* s = v.as<const char*>();
  if (s == nullptr) return;
  size_t n = std::strlen(s);
  if (n > cap - 1) {
    n = utf8SafeCut(s, cap - 1);
  }
  std::memcpy(out, s, n);
  out[n] = '\0';
}

// --- live ----------------------------------------------------------------

void fillFans(JsonVariantConst v, Live& l) {
  l.fan_count = 0;
  JsonArrayConst arr = v.as<JsonArrayConst>();
  if (arr.isNull()) return;
  for (JsonVariantConst e : arr) {
    JsonObjectConst o = e.as<JsonObjectConst>();
    if (o.isNull()) continue;
    const int32_t rpm = toInt(o["rpm"]);
    if (rpm == NO_INT || rpm < 0) continue;
    if (l.fan_count >= MAX_FANS) break;
    Fan& f = l.fans[l.fan_count];
    copyString(o["label"], f.label, LABEL_LEN);
    f.rpm = rpm;
    ++l.fan_count;
  }
}

void fillLive(JsonObjectConst root, Live& l) {
  l.v = toInt(root["v"]);
  copyString(root["t"], l.t, TIME_LEN);
  l.uptime_s = toInt(root["uptime_s"]);
  l.cpu = toInt(root["cpu"]);
  l.cpu_temp = toInt(root["cpu_temp"]);
  l.cpu_clock_ghz = toFloat(root["cpu_clock_ghz"]);
  copyString(root["cpu_name"], l.cpu_name, NAME_LEN);
  l.gpu = toInt(root["gpu"]);
  l.gpu_temp = toInt(root["gpu_temp"]);
  l.gpu_power_w = toFloat(root["gpu_power_w"]);
  copyString(root["gpu_name"], l.gpu_name, NAME_LEN);
  l.vram_used_gb = toFloat(root["vram_used_gb"]);
  l.vram_total_gb = toFloat(root["vram_total_gb"]);
  l.ram_used_gb = toFloat(root["ram_used_gb"]);
  l.ram_total_gb = toFloat(root["ram_total_gb"]);
  fillFans(root["fans"], l);
  l.net_down = toFloat(root["net_down"]);
  l.net_up = toFloat(root["net_up"]);
  l.disk_read = toFloat(root["disk_read"]);
  l.disk_write = toFloat(root["disk_write"]);
}

// --- minute --------------------------------------------------------------

size_t readIntArray(JsonVariantConst v, int32_t* out, int n) {
  for (int i = 0; i < n; ++i) out[i] = NO_INT;
  JsonArrayConst arr = v.as<JsonArrayConst>();
  if (arr.isNull()) return 0;
  int i = 0;
  for (JsonVariantConst e : arr) {
    if (i < n) out[i] = toInt(e);
    ++i;
  }
  return arr.size();
}

size_t readFloatArray(JsonVariantConst v, float* out, int n) {
  for (int i = 0; i < n; ++i) out[i] = NAN;
  JsonArrayConst arr = v.as<JsonArrayConst>();
  if (arr.isNull()) return 0;
  int i = 0;
  for (JsonVariantConst e : arr) {
    if (i < n) out[i] = toFloat(e);
    ++i;
  }
  return arr.size();
}

void fillMinute(JsonObjectConst root, Minute& m) {
  m.v = toInt(root["v"]);
  copyString(root["t"], m.t, TIME_LEN);
  m.interval_s = toInt(root["interval_s"]);
  m.points = toInt(root["points"]);

  const size_t lenCpu = readIntArray(root["cpu"], m.cpu, POINTS);
  const size_t lenTemp = readIntArray(root["cpu_temp"], m.cpu_temp, POINTS);
  const size_t lenRam = readIntArray(root["ram"], m.ram, POINTS);
  const size_t lenGpu = readIntArray(root["gpu"], m.gpu, POINTS);
  const size_t lenDown = readFloatArray(root["net_down"], m.net_down, POINTS);
  const size_t lenUp = readFloatArray(root["net_up"], m.net_up, POINTS);
  m.ram_used_gb = toFloat(root["ram_used_gb"]);
  m.ram_total_gb = toFloat(root["ram_total_gb"]);

  const JsonVariantConst disksVar = root["disks"];
  const bool disksIsArray = disksVar.is<JsonArrayConst>();
  bool keptDisksFull = true;
  m.disk_count = 0;
  m.disk_total = 0;
  if (disksIsArray) {
    unsigned objects = 0;
    for (JsonVariantConst e : disksVar.as<JsonArrayConst>()) {
      JsonObjectConst o = e.as<JsonObjectConst>();
      if (o.isNull()) continue;
      if (objects < 255) ++objects;
      if (m.disk_count >= MAX_DISKS) continue;
      Disk& d = m.disks[m.disk_count];
      d.n = toInt(o["n"]);
      d.free_gb = toFloat(o["free_gb"]);
      const size_t readLen = readFloatArray(o["read"], d.read, POINTS);
      const size_t writeLen = readFloatArray(o["write"], d.write, POINTS);
      if (readLen != POINTS || writeLen != POINTS) keptDisksFull = false;
      ++m.disk_count;
    }
    m.disk_total = static_cast<uint8_t>(objects);
  }

  m.arrays_full = disksIsArray && keptDisksFull && lenCpu == POINTS &&
                  lenTemp == POINTS && lenRam == POINTS && lenGpu == POINTS &&
                  lenDown == POINTS && lenUp == POINTS;
}

}  // namespace

void clear(Live& l) {
  l.v = NO_INT;
  l.t[0] = '\0';
  l.uptime_s = NO_INT;
  l.cpu = NO_INT;
  l.cpu_temp = NO_INT;
  l.cpu_clock_ghz = NAN;
  l.cpu_name[0] = '\0';
  l.gpu = NO_INT;
  l.gpu_temp = NO_INT;
  l.gpu_power_w = NAN;
  l.gpu_name[0] = '\0';
  l.vram_used_gb = NAN;
  l.vram_total_gb = NAN;
  l.ram_used_gb = NAN;
  l.ram_total_gb = NAN;
  for (int i = 0; i < MAX_FANS; ++i) {
    l.fans[i].label[0] = '\0';
    l.fans[i].rpm = NO_INT;
  }
  l.fan_count = 0;
  l.net_down = NAN;
  l.net_up = NAN;
  l.disk_read = NAN;
  l.disk_write = NAN;
}

void clear(Minute& m) {
  m.v = NO_INT;
  m.t[0] = '\0';
  m.interval_s = NO_INT;
  m.points = NO_INT;
  for (int i = 0; i < POINTS; ++i) {
    m.cpu[i] = NO_INT;
    m.cpu_temp[i] = NO_INT;
    m.ram[i] = NO_INT;
    m.gpu[i] = NO_INT;
    m.net_down[i] = NAN;
    m.net_up[i] = NAN;
  }
  m.ram_used_gb = NAN;
  m.ram_total_gb = NAN;
  for (int i = 0; i < MAX_DISKS; ++i) {
    m.disks[i].n = NO_INT;
    m.disks[i].free_gb = NAN;
    for (int j = 0; j < POINTS; ++j) {
      m.disks[i].read[j] = NAN;
      m.disks[i].write[j] = NAN;
    }
  }
  m.disk_count = 0;
  m.disk_total = 0;
  m.arrays_full = false;
}

Result parseLine(const char* line, size_t len, Live& live, Minute& minute) {
  if (line == nullptr) return Result{Kind::Empty, nullptr};

  // §3.1 step 1 — strip leading blanks and trailing '\r'/blanks.
  size_t begin = 0;
  size_t end = len;
  while (begin < end && (line[begin] == ' ' || line[begin] == '\t')) ++begin;
  while (end > begin &&
         (line[end - 1] == '\r' || line[end - 1] == ' ' || line[end - 1] == '\t'))
    --end;
  if (begin == end) return Result{Kind::Empty, nullptr};

  // §3.1 step 2 — an embedded NUL is not valid JSON text.
  for (size_t i = begin; i < end; ++i) {
    if (line[i] == '\0') return Result{Kind::Error, "bad_json"};
  }

  // §3.1 step 3
  if (line[begin] != '{') return Result{Kind::Error, "not_json"};

  // §3.1 step 4
  static Live tmpLive;
  static Minute tmpMinute;
  Cursor cur{line + begin, line + end};
  CountReader reader{&cur};
  JsonDocument doc;
  const DeserializationError err = deserializeJson(doc, reader);
  if (err) return Result{Kind::Error, "bad_json"};
  const JsonObjectConst root = doc.as<JsonObjectConst>();
  if (root.isNull()) return Result{Kind::Error, "bad_json"};

  // §3.1 step 5 — only blanks may follow the root object.
  for (const char* p = cur.p; p < cur.end; ++p) {
    if (*p != ' ' && *p != '\t') return Result{Kind::Error, "bad_json"};
  }

  // §3.1 step 6
  const JsonVariantConst kind = root["k"];
  if (!kind.is<const char*>()) return Result{Kind::Error, "no_kind"};
  const char* const name = kind.as<const char*>();

  // §3.1 step 7
  if (std::strcmp(name, "live") == 0) {
    clear(tmpLive);
    fillLive(root, tmpLive);
    live = tmpLive;
    return Result{Kind::Live, nullptr};
  }
  if (std::strcmp(name, "minute") == 0) {
    clear(tmpMinute);
    fillMinute(root, tmpMinute);
    minute = tmpMinute;
    return Result{Kind::Minute, nullptr};
  }
  return Result{Kind::Ignored, nullptr};
}

}  // namespace feed
