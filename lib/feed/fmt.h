#pragma once
#include <stdint.h>
#include <stddef.h>

#include "feed.h"

namespace feed {

// String-output functions write nothing when `cap == 0`. Otherwise they write a
// NUL-terminated string and never more than `cap` bytes including the NUL.
// When `cap` is too small, they truncate at a byte boundary.

// "yyyy-MM-ddTHH:mm:ss" (exactly 19 chars) → seconds since 1970-01-01T00:00:00,
// treating the text as UTC. Returns false and leaves `out` unchanged on any
// format error or out-of-range field (year 1970–2099, month 1–12,
// day 1–days-in-month incl. leap years, hour 0–23, minute 0–59, second 0–59).
bool parseTime(const char* t, int64_t& out);

// Clock shown on screen: anchorEpoch + whole seconds since anchorMs (unsigned
// subtraction, so it is correct across one millis() wrap).
int64_t clockNow(int64_t anchorEpoch, uint32_t anchorMs, uint32_t nowMs);

void fmtClock(int64_t epoch, char* hhmm, size_t cap1, char* ss, size_t cap2);   // "20:24", "54"
void fmtDate(int64_t epoch, char* out, size_t cap);      // "WED 18 NOV 2026" (English, upper case)
void fmtUptime(int32_t s, char* out, size_t cap);
void fmtInt(int32_t v, char* out, size_t cap);           // NO_INT → "--", else decimal ("-5", "0", "77")
void fmtThousands(int32_t v, char* out, size_t cap);     // NO_INT → "--", 1516 → "1,516", -1234 → "-1,234"
void fmtFixed(float v, int decimals, char* out, size_t cap);
void fmtUsedTotal(float used, float total, char* out, size_t cap);
float usedRatio(float used, float total);                // bar fill 0..1; NAN when it cannot be drawn
void fmtFans(const Live& l, char* out, size_t cap);
void shortCpuName(const char* in, char* out, size_t cap);
void shortGpuName(const char* in, char* out, size_t cap);
// Replace every byte ≥ 0x80 run that forms one UTF-8 sequence (or any single
// invalid byte) with '?'. Control bytes < 0x20 become ' '. Used before drawing
// any text that came from the feed.
void asciiSafe(const char* in, char* out, size_t cap);

enum class Link : uint8_t { Waiting, Ok, Lost };
constexpr uint32_t LINK_LOST_MS = 10000;
// everLive false → Waiting. (uint32_t)(nowMs − lastLiveMs) ≤ LINK_LOST_MS → Ok. Else Lost.
Link linkStatus(bool everLive, uint32_t lastLiveMs, uint32_t nowMs);

}  // namespace feed
