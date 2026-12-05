#pragma once
#include <stdint.h>
#include <stddef.h>

namespace feed {

constexpr int32_t NO_INT = INT32_MIN;      // "no value" for ints. Floats use NAN.
constexpr int POINTS = 60;
constexpr int MAX_FANS = 3;
constexpr int MAX_DISKS = 8;
constexpr size_t NAME_LEN = 33;            // 32 bytes + NUL
constexpr size_t LABEL_LEN = 12;           // 11 bytes + NUL
constexpr size_t TIME_LEN = 20;            // "yyyy-MM-ddTHH:mm:ss" + NUL

struct Fan { char label[LABEL_LEN]; int32_t rpm; };

struct Live {
  int32_t v;
  char t[TIME_LEN];                        // "" when missing
  int32_t uptime_s, cpu, cpu_temp, gpu, gpu_temp;
  float cpu_clock_ghz, gpu_power_w;
  char cpu_name[NAME_LEN], gpu_name[NAME_LEN];   // "" when null
  float vram_used_gb, vram_total_gb, ram_used_gb, ram_total_gb;
  Fan fans[MAX_FANS];
  uint8_t fan_count;
  float net_down, net_up, disk_read, disk_write;
};

struct Disk { int32_t n; float free_gb; float read[POINTS]; float write[POINTS]; };

struct Minute {
  int32_t v;
  char t[TIME_LEN];
  int32_t interval_s, points;
  int32_t cpu[POINTS], cpu_temp[POINTS], ram[POINTS], gpu[POINTS];
  float net_down[POINTS], net_up[POINTS];
  float ram_used_gb, ram_total_gb;
  Disk disks[MAX_DISKS];
  uint8_t disk_count;      // disks kept (≤ MAX_DISKS)
  uint8_t disk_total;      // object elements in "disks" (may be > MAX_DISKS), clamped to 255
  bool arrays_full;        // §3.3
};

enum class Kind : uint8_t { Empty, Live, Minute, Ignored, Error };

struct Result {
  Kind kind;
  const char* error;       // static string when kind == Error, else nullptr: "not_json", "bad_json", "no_kind"
};

// Parse one line of `len` bytes (without the trailing '\n'; may end with '\r').
// `live` is written only when the result is Kind::Live, `minute` only when Kind::Minute.
// On any other result both are left byte-for-byte as they were.
Result parseLine(const char* line, size_t len, Live& live, Minute& minute);

void clear(Live& l);       // every field to "no value", strings "", fan_count 0, v NO_INT
void clear(Minute& m);     // same; arrays_full false; disk_count/disk_total 0

}  // namespace feed
