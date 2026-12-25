// ตรรกะแจ้งเตือนของหน้า Center และสี LED (spec เฟส 2A §4, §11)
// ห้าม include Arduino.h / TFT_eSPI.h: เทสต์ native ได้
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "feed.h"
#include "pet.h"

namespace alert {

// ค่าตรงกับ aiv::Severity
constexpr uint8_t SEV_NORMAL = 0, SEV_HIGH = 1, SEV_VERY_HIGH = 2, SEV_CRITICAL = 3;

enum class Kind : uint8_t { SysLost, AiLost, Meltdown, Hot, HighLoad, QuotaCritical, QuotaHigh };

struct SysIn {
  bool live;  // เคยได้รับข้อมูล
  bool lost;
  int32_t cpu, gpu, cpuTemp, gpuTemp;  // feed::NO_INT = ไม่ทราบ
};

struct QuotaIn {
  const char* name;
  bool stale;
  uint8_t sev;  // ระดับแย่สุดระหว่าง Session/Weekly
  bool hasPct;
  float pct;  // ของหน้าต่างที่แย่สุดนั้น
};

struct AiIn {
  bool live;
  bool lost;
  uint8_t count;
  QuotaIn q[6];
};

constexpr uint8_t TEXT_LEN = 32;
constexpr uint8_t BRIEF_LEN = 16;
struct Item {
  Kind kind;
  char text[TEXT_LEN];
  char brief[BRIEF_LEN];  // ข้อความสั้นของหน้า Center (spec เฟส 10 §4.1)
};

// เรียงตามลำดับใน spec §4; เกิน cap ตัดท้าย
uint8_t collect(const SysIn& s, const AiIn& a, Item* out, uint8_t cap);

enum class Led : uint8_t { Off, Yellow, Red };
Led ledFor(const Item* items, uint8_t n);

bool fromSystem(Kind k);  // true = ฝั่ง System, false = ฝั่ง AI
bool isRed(Kind k);       // ตรงกับ ledFor
// อารมณ์ pet บนหน้า Center ตามเรื่องที่แย่สุด; ไม่มีเรื่อง → false และไม่แตะ out
bool moodFor(const Item* items, uint8_t n, pet::Mood& out);

}  // namespace alert
