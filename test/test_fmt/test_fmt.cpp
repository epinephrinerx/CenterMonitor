// test/test_fmt/test_fmt.cpp
// Unity tests for feed formatting functions (spec R-ESP-001 phase 1, §5)
// Author: Test Author

#ifdef ARDUINO
#include <Arduino.h>
#endif
#include <unity.h>
#include <math.h>
#include <string.h>
#include "fmt.h"
#include "feed.h"

// File-scope shared test fixture to avoid stack allocation (§3.4, §13 T-2)
static feed::Live s_live;

void setUp() {}
void tearDown() {}

// ============================================================================
// §5 parseTime tests
// ============================================================================

// Spec §5: parseTime valid inputs and UTC calculation
void test_fmt_parse_time_valid() {
  int64_t out = -1;

  // Hand calc: 1970-01-01T00:00:00 UTC is epoch 0
  TEST_ASSERT_TRUE(feed::parseTime("1970-01-01T00:00:00", out));
  TEST_ASSERT_EQUAL_INT64(0, out);

  // Hand calc: 1970-01-01T00:00:01 UTC is epoch 1
  TEST_ASSERT_TRUE(feed::parseTime("1970-01-01T00:00:01", out));
  TEST_ASSERT_EQUAL_INT64(1, out);

  // Hand calc for "2026-11-18T20:24:54":
  // Years 1970 to 2025 = 56 years (14 leap years: 1972,76,80,84,88,92,96,2000,04,08,12,16,20,24; 42 normal years).
  // Days in 1970..2025 = 42 * 365 + 14 * 366 = 15330 + 5124 = 20454 days.
  // Days in 2026 before Nov 18: Jan(31) + Feb(28) + Mar(31) + Apr(30) + May(31) + Jun(30) + Jul(31) + Aug(31) + Sep(30) + Oct(31) = 304 days.
  // Nov 18 days elapsed in month = 17 days.
  // Total elapsed days = 20454 + 304 + 17 = 20775 days.
  // 20775 * 86400 s/day = 1794960000 s.
  // Time 20:24:54 = 20*3600 + 24*60 + 54 = 72000 + 1440 + 54 = 73494 s.
  // Total epoch = 1794960000 + 73494 = 1795033494.
  TEST_ASSERT_TRUE(feed::parseTime("2026-11-18T20:24:54", out));
  TEST_ASSERT_EQUAL_INT64(1795033494LL, out);

  // Leap years: 2000 is divisible by 400 -> leap year; Feb 29 valid
  TEST_ASSERT_TRUE(feed::parseTime("2000-02-29T12:00:00", out));

  // Leap years: 2024 is divisible by 4 -> leap year; Feb 29 valid
  TEST_ASSERT_TRUE(feed::parseTime("2024-02-29T00:00:00", out));

  // Non-leap year: 2026 Feb 28 valid
  TEST_ASSERT_TRUE(feed::parseTime("2026-02-28T23:59:59", out));
}

// Spec §5: "Returns false and leaves `out` unchanged on any format error or out-of-range field
// (year 1970–2099, month 1–12, day 1–days-in-month incl. leap years, hour 0–23, minute 0–59, second 0–59)."
void test_fmt_parse_time_invalid() {
  int64_t out = 12345LL;

  // Non-leap year Feb 29 invalid
  TEST_ASSERT_FALSE(feed::parseTime("2026-02-29T00:00:00", out));
  TEST_ASSERT_EQUAL_INT64(12345LL, out);

  // Year < 1970 out of range
  TEST_ASSERT_FALSE(feed::parseTime("1969-12-31T23:59:59", out));
  TEST_ASSERT_EQUAL_INT64(12345LL, out);

  // Year > 2099 out of range
  TEST_ASSERT_FALSE(feed::parseTime("2100-01-01T00:00:00", out));
  TEST_ASSERT_EQUAL_INT64(12345LL, out);

  // Month 0 out of range
  TEST_ASSERT_FALSE(feed::parseTime("2026-00-15T12:00:00", out));
  TEST_ASSERT_EQUAL_INT64(12345LL, out);

  // Month 13 out of range
  TEST_ASSERT_FALSE(feed::parseTime("2026-13-15T12:00:00", out));
  TEST_ASSERT_EQUAL_INT64(12345LL, out);

  // Day 0 out of range
  TEST_ASSERT_FALSE(feed::parseTime("2026-05-00T12:00:00", out));
  TEST_ASSERT_EQUAL_INT64(12345LL, out);

  // Day 32 out of range
  TEST_ASSERT_FALSE(feed::parseTime("2026-01-32T12:00:00", out));
  TEST_ASSERT_EQUAL_INT64(12345LL, out);

  // Day 31 in 30-day month (April)
  TEST_ASSERT_FALSE(feed::parseTime("2026-04-31T12:00:00", out));
  TEST_ASSERT_EQUAL_INT64(12345LL, out);

  // Hour 24 out of range
  TEST_ASSERT_FALSE(feed::parseTime("2026-05-10T24:00:00", out));
  TEST_ASSERT_EQUAL_INT64(12345LL, out);

  // Minute 60 out of range
  TEST_ASSERT_FALSE(feed::parseTime("2026-05-10T12:60:00", out));
  TEST_ASSERT_EQUAL_INT64(12345LL, out);

  // Second 60 out of range
  TEST_ASSERT_FALSE(feed::parseTime("2026-05-10T12:00:60", out));
  TEST_ASSERT_EQUAL_INT64(12345LL, out);

  // Length not 19 characters
  TEST_ASSERT_FALSE(feed::parseTime("2026-11-18T20:24", out));
  TEST_ASSERT_EQUAL_INT64(12345LL, out);
  TEST_ASSERT_FALSE(feed::parseTime("2026-11-18T20:24:54Z", out));
  TEST_ASSERT_EQUAL_INT64(12345LL, out);

  // Format delimiter errors
  TEST_ASSERT_FALSE(feed::parseTime("2026/11/18 20:24:54", out));
  TEST_ASSERT_EQUAL_INT64(12345LL, out);
}

// ============================================================================
// §5 clockNow tests
// ============================================================================

// Spec §5 table row:
// "anchor 1000, anchorMs 0xFFFFF000, now 0x00000BB8 (wrapped; 7096 ms later) -> 1007"
void test_fmt_clock_now_table_row_and_wrap() {
  // Hand calc:
  // uint32_t diff = (uint32_t)(0x00000BB8 - 0xFFFFF000)
  // 0x00000BB8 = 3000
  // 0xFFFFF000 = 4294963200 = 2^32 - 4096
  // Unsigned subtraction: 3000 - (2^32 - 4096) = 3000 + 4096 = 7096 ms
  // Whole seconds: 7096 / 1000 = 7 s
  // Result: anchor 1000 + 7 = 1007
  int64_t now = feed::clockNow(1000LL, 0xFFFFF000UL, 0x00000BB8UL);
  TEST_ASSERT_EQUAL_INT64(1007LL, now);

  // Non-wrapped standard calculation:
  // anchor 2000, anchorMs 5000, nowMs 8500 -> diff 3500 ms -> 3 s -> 2003
  int64_t now2 = feed::clockNow(2000LL, 5000UL, 8500UL);
  TEST_ASSERT_EQUAL_INT64(2003LL, now2);
}

// ============================================================================
// §5 fmtClock & fmtDate tests
// ============================================================================

// Spec §5: fmtClock(epoch, hhmm, cap1, ss, cap2) -> "20:24", "54"
void test_fmt_clock() {
  char hhmm[8];
  char ss[4];
  // Epoch 1795033494 corresponds to 20:24:54 UTC
  feed::fmtClock(1795033494LL, hhmm, sizeof(hhmm), ss, sizeof(ss));
  TEST_ASSERT_EQUAL_STRING("20:24", hhmm);
  TEST_ASSERT_EQUAL_STRING("54", ss);

  // Truncation check: cap1 = 4 -> "20:" + NUL (3 chars + NUL = 4 bytes)
  char hhmm_trunc[4];
  feed::fmtClock(1795033494LL, hhmm_trunc, sizeof(hhmm_trunc), ss, sizeof(ss));
  TEST_ASSERT_EQUAL_STRING("20:", hhmm_trunc);
}

// Spec §5: fmtDate(epoch, out, cap) -> "WED 18 NOV 2026" (English, upper case)
void test_fmt_date() {
  char buf[32];
  feed::fmtDate(1795033494LL, buf, sizeof(buf));
  // Source: §5 table / description: "WED 18 NOV 2026"
  TEST_ASSERT_EQUAL_STRING("WED 18 NOV 2026", buf);

  // Truncation check: cap = 7 -> "WED 18" + NUL (6 chars + NUL = 7 bytes)
  char buf_trunc[7];
  feed::fmtDate(1795033494LL, buf_trunc, sizeof(buf_trunc));
  TEST_ASSERT_EQUAL_STRING("WED 18", buf_trunc);
}

// ============================================================================
// §5 fmtUptime tests (every table row)
// ============================================================================

void test_fmt_uptime_table_rows() {
  char buf[32];

  // Spec §5 table row: NO_INT -> "--:--:--"
  feed::fmtUptime(feed::NO_INT, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("--:--:--", buf);

  // Spec §5 table row: < 0 -> "--:--:--"
  feed::fmtUptime(-1, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("--:--:--", buf);
  feed::fmtUptime(-100, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("--:--:--", buf);

  // Spec §5 table row: 0 -> "00:00:00"
  feed::fmtUptime(0, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("00:00:00", buf);

  // Spec §5 table row: 686 -> "00:11:26"
  // Hand calc: 686 / 3600 = 0h, 686 % 3600 = 686, 686 / 60 = 11m, 686 % 60 = 26s
  feed::fmtUptime(686, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("00:11:26", buf);

  // Spec §5 table row: 359999 -> "99:59:59"
  // Hand calc: 359999 / 3600 = 99h (356400s), remainder 3599s, 3599 / 60 = 59m, remainder 59s
  feed::fmtUptime(359999, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("99:59:59", buf);

  // Spec §5 table row: 360000 (>= 100 h) -> "4d 04:00" (days, then HH:MM of remainder)
  // Hand calc: 360000 / 86400 = 4 days (345600 s). Remainder = 14400 s = 4h 00m
  feed::fmtUptime(360000, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("4d 04:00", buf);

  // Hand calc: 360065 s -> 4 days, remainder 14465 s = 4h 01m 05s -> "4d 04:01"
  feed::fmtUptime(360065, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("4d 04:01", buf);
}

// ============================================================================
// §5 fmtInt & fmtThousands tests
// ============================================================================

void test_fmt_int() {
  char buf[32];

  // Spec §5: NO_INT -> "--"
  feed::fmtInt(feed::NO_INT, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("--", buf);

  // Spec §5: Decimal "-5", "0", "77"
  feed::fmtInt(-5, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("-5", buf);

  feed::fmtInt(0, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("0", buf);

  feed::fmtInt(77, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("77", buf);

  // Edge: INT32_MAX
  feed::fmtInt(2147483647, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("2147483647", buf);

  // Edge: INT32_MIN + 1
  feed::fmtInt(-2147483647, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("-2147483647", buf);
}

void test_fmt_thousands() {
  char buf[32];

  // Spec §5: NO_INT -> "--"
  feed::fmtThousands(feed::NO_INT, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("--", buf);

  // Spec §5: 0, 999
  feed::fmtThousands(0, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("0", buf);
  feed::fmtThousands(999, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("999", buf);

  // Spec §5: 1516 -> "1,516"
  feed::fmtThousands(1516, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("1,516", buf);

  // Spec §5: -1234 -> "-1,234"
  feed::fmtThousands(-1234, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("-1,234", buf);

  // Large numbers
  feed::fmtThousands(1000000, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("1,000,000", buf);

  feed::fmtThousands(-1000000, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("-1,000,000", buf);
}

// ============================================================================
// §5 fmtFixed tests (every table row)
// ============================================================================

void test_fmt_fixed_table_rows() {
  char buf[32];

  // Spec §5 table row: NAN or +-inf -> "--"
  feed::fmtFixed(NAN, 2, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("--", buf);

  feed::fmtFixed(INFINITY, 2, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("--", buf);

  feed::fmtFixed(-INFINITY, 2, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("--", buf);

  // Spec §5 table row: (4.0, 2) -> "4.00"
  feed::fmtFixed(4.0f, 2, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("4.00", buf);

  // Spec §5 table row: (3.834, 2) -> "3.83"
  feed::fmtFixed(3.834f, 2, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("3.83", buf);

  // Spec §5 table row: (152.4, 0) -> "152"
  feed::fmtFixed(152.4f, 0, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("152", buf);

  // Spec §5 table row: (-0.004, 2) -> "0.00" (never "-0.00")
  feed::fmtFixed(-0.004f, 2, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("0.00", buf);

  // Spec §5 table row: decimals < 0 or > 3 clamped to 0..3
  // -1 clamped to 0: 152.4 -> "152"
  feed::fmtFixed(152.4f, -1, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("152", buf);

  // 5 clamped to 3: 3.83412 -> "3.834"
  feed::fmtFixed(3.83412f, 5, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("3.834", buf);
}

// ============================================================================
// §5 fmtUsedTotal & usedRatio tests (every table row)
// ============================================================================

void test_fmt_used_total_table_rows() {
  char buf[32];

  // Spec §5 table row: used or total NAN, used < 0, or total <= 0 -> "--"
  feed::fmtUsedTotal(NAN, 16.0f, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("--", buf);

  feed::fmtUsedTotal(12.0f, NAN, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("--", buf);

  feed::fmtUsedTotal(-0.1f, 16.0f, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("--", buf);

  feed::fmtUsedTotal(12.0f, 0.0f, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("--", buf);

  feed::fmtUsedTotal(12.0f, -1.0f, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("--", buf);

  // Spec §5 table row: 12.84, 16 -> "12.8/16"
  // (used: 1 decimal. total: integer when within 0.05 of one, else 1 decimal)
  feed::fmtUsedTotal(12.84f, 16.0f, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("12.8/16", buf);

  // Spec §5 table row: 2.5, 12 -> "2.5/12"
  feed::fmtUsedTotal(2.5f, 12.0f, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("2.5/12", buf);

  // Spec §5 table row: 16.26, 31.6 -> "16.3/31.6"
  feed::fmtUsedTotal(16.26f, 31.6f, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("16.3/31.6", buf);

  // Total within 0.05 of an integer -> prints as integer
  // Hand calc: |15.96 - 16.0| = 0.04 <= 0.05 -> "16"
  feed::fmtUsedTotal(10.0f, 15.96f, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("10.0/16", buf);

  // Hand calc: |16.04 - 16.0| = 0.04 <= 0.05 -> "16"
  feed::fmtUsedTotal(10.0f, 16.04f, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("10.0/16", buf);

  // Hand calc: |16.06 - 16.0| = 0.06 > 0.05 -> prints as 1 decimal "16.1"
  feed::fmtUsedTotal(10.0f, 16.06f, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("10.0/16.1", buf);
}

void test_used_ratio_table_rows() {
  // Spec §5 table row: used or total NAN, used < 0, or total <= 0 -> NAN
  TEST_ASSERT_TRUE(isnan(feed::usedRatio(NAN, 16.0f)));
  TEST_ASSERT_TRUE(isnan(feed::usedRatio(12.0f, NAN)));
  TEST_ASSERT_TRUE(isnan(feed::usedRatio(-1.0f, 16.0f)));
  TEST_ASSERT_TRUE(isnan(feed::usedRatio(12.0f, 0.0f)));
  TEST_ASSERT_TRUE(isnan(feed::usedRatio(12.0f, -5.0f)));

  // Spec §5 table row: 12, 16 -> 0.75 (hand calc: 12.0 / 16.0 = 0.75)
  TEST_ASSERT_FLOAT_WITHIN(0.0001f, 0.75f, feed::usedRatio(12.0f, 16.0f));

  // Spec §5 table row: 20, 16 -> 1.0 (clamped)
  TEST_ASSERT_FLOAT_WITHIN(0.0001f, 1.0f, feed::usedRatio(20.0f, 16.0f));

  // Zero used: 0, 16 -> 0.0
  TEST_ASSERT_FLOAT_WITHIN(0.0001f, 0.0f, feed::usedRatio(0.0f, 16.0f));
}

// ============================================================================
// §5 fmtFans tests (every table row)
// ============================================================================

void test_fmt_fans_table_rows() {
  char buf[32];
  feed::clear(s_live);

  // Spec §5 table row: fan_count 0 -> "--"
  s_live.fan_count = 0;
  feed::fmtFans(s_live, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("--", buf);

  // Spec §5 table row: rpm 1650 -> "1650"
  s_live.fan_count = 1;
  s_live.fans[0].rpm = 1650;
  feed::fmtFans(s_live, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("1650", buf);

  // Spec §5 table row: rpm 2637, 1099 -> "2637/1099"
  s_live.fan_count = 2;
  s_live.fans[0].rpm = 2637;
  s_live.fans[1].rpm = 1099;
  feed::fmtFans(s_live, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("2637/1099", buf);

  // Spec §13 T-3: Three fans rpm 1000, 2000, 3000 -> "1000/2000/3000"
  // "rule: the rpm of each kept fan joined by '/', in order (e.g. 1000/2000/3000), matching the footer example FAN 9999/9999/9999 (§6.5)."
  s_live.fan_count = 3;
  s_live.fans[0].rpm = 1000;
  s_live.fans[1].rpm = 2000;
  s_live.fans[2].rpm = 3000;
  feed::fmtFans(s_live, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("1000/2000/3000", buf);
}

// ============================================================================
// §5 shortCpuName tests (every table row & rule)
// ============================================================================

void test_short_cpu_name_table_rows() {
  char buf[32];

  // Spec §5 table row: "AMD Ryzen 5 5500 6-Core Processo" -> "Ryzen 5 5500"
  // Hand reduction:
  // Step 3 drops " 6-Core Processo" (prefix of " N-Core Processor" starting at " N-")
  // Step 4 removes "AMD "
  // Result: "Ryzen 5 5500"
  feed::shortCpuName("AMD Ryzen 5 5500 6-Core Processo", buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("Ryzen 5 5500", buf);

  // Spec §5 table row: "11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz" -> "11th Gen i5-1135G7"
  // Hand reduction:
  // Step 1 cuts at " @" -> drops " @ 2.40GHz"
  // Step 4 removes "Intel(R) Core(TM) "
  // Result: "11th Gen i5-1135G7"
  feed::shortCpuName("11th Gen Intel(R) Core(TM) i5-1135G7 @ 2.40GHz", buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("11th Gen i5-1135G7", buf);

  // Spec §5 table row: "AMD Ryzen 7 7840HS w/ Radeon 780M Graphics" -> "Ryzen 7 7840HS w/ Ra"
  // Hand reduction:
  // Step 4 removes "AMD "
  // No rule matches "w/"; truncated to 20 bytes:
  // "Ryzen 7 7840HS w/ Ra" is exactly 20 ASCII characters.
  feed::shortCpuName("AMD Ryzen 7 7840HS w/ Radeon 780M Graphics", buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("Ryzen 7 7840HS w/ Ra", buf);
}

void test_short_cpu_name_rules() {
  char buf[32];

  // Empty input -> ""
  feed::shortCpuName("", buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("", buf);

  // Step 2: Cut at first " with "
  // "CPU Name with Radeon Graphics" -> "CPU Name"
  feed::shortCpuName("Ryzen 9 with Radeon Graphics", buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("Ryzen 9", buf);

  // Step 3: Full " N-Core Processor"
  feed::shortCpuName("Chip 8-Core Processor", buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("Chip", buf);

  // Step 4: Removal of "(R)", "(TM)", " CPU"
  feed::shortCpuName("MyBrand(R) Fast(TM) Core CPU", buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("MyBrand Fast Core", buf);

  // Collapsing whitespace and trim
  feed::shortCpuName("   Ryzen    7   ", buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("Ryzen 7", buf);
}

// ============================================================================
// §5 shortGpuName tests (every table row)
// ============================================================================

void test_short_gpu_name_table_rows() {
  char buf[32];

  // Spec §5 table row: "NVIDIA GeForce RTX 3060" -> "RTX 3060"
  // Removal of "NVIDIA GeForce "
  feed::shortGpuName("NVIDIA GeForce RTX 3060", buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("RTX 3060", buf);

  // Spec §5 table row: "Intel(R) Iris(R) Xe Graphics" -> "Iris Xe"
  // Removal of "Intel(R) ", "(R)", and " Graphics"
  feed::shortGpuName("Intel(R) Iris(R) Xe Graphics", buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("Iris Xe", buf);

  // Spec §5 table row: "AMD Radeon RX 6600" -> "Radeon RX 6600"
  // Removal of "AMD "
  feed::shortGpuName("AMD Radeon RX 6600", buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("Radeon RX 6600", buf);

  // Truncation to 20 bytes
  feed::shortGpuName("Radeon Very Super Duper Long Model Name", buf, sizeof(buf));
  // Hand calc: 20 chars max
  TEST_ASSERT_UINT32_WITHIN(0, 20, (uint32_t)strlen(buf));
}

// ============================================================================
// §5 asciiSafe tests (table row & control byte replacement)
// ============================================================================

void test_ascii_safe_table_row_and_rules() {
  char buf[32];

  // Spec §5 table row: "Caf\xC3\xA9 ok" -> "Caf? ok"
  // Hand calc: \xC3\xA9 is 2-byte UTF-8 sequence for 'é', replaced by single '?'
  feed::asciiSafe("Caf\xC3\xA9 ok", buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("Caf? ok", buf);

  // Spec §5: "Control bytes < 0x20 become ' '"
  feed::asciiSafe("Hello\tWorld\r\n!", buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("Hello World  !", buf);

  // Single invalid byte >= 0x80 replaced with '?'
  feed::asciiSafe("Invalid\xFF" "Byte", buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("Invalid?Byte", buf);
}

// ============================================================================
// §5 linkStatus tests
// ============================================================================

// Spec §5:
// "everLive false -> Waiting. (uint32_t)(nowMs - lastLiveMs) <= LINK_LOST_MS -> Ok. Else Lost."
// constexpr uint32_t LINK_LOST_MS = 10000;
void test_link_status() {
  // everLive false -> Waiting
  TEST_ASSERT_TRUE(feed::linkStatus(false, 1000UL, 1000UL) == feed::Link::Waiting);
  TEST_ASSERT_TRUE(feed::linkStatus(false, 0UL, 50000UL) == feed::Link::Waiting);

  // everLive true: diff == 0 -> Ok
  TEST_ASSERT_TRUE(feed::linkStatus(true, 1000UL, 1000UL) == feed::Link::Ok);

  // diff == 10000 (boundary) -> Ok
  TEST_ASSERT_TRUE(feed::linkStatus(true, 1000UL, 11000UL) == feed::Link::Ok);

  // diff == 10001 (boundary) -> Lost
  TEST_ASSERT_TRUE(feed::linkStatus(true, 1000UL, 11001UL) == feed::Link::Lost);

  // Wraparound of millis():
  // Hand calc: nowMs 0x00000050 (80) - lastLiveMs 0xFFFFFF00 (4294967040 = 2^32 - 256)
  // (uint32_t)diff = 80 + 256 = 336 ms <= 10000 -> Ok
  TEST_ASSERT_TRUE(feed::linkStatus(true, 0xFFFFFF00UL, 0x00000050UL) == feed::Link::Ok);

  // Wraparound: nowMs 0x00005000 (20480) - lastLiveMs 0xFFFFF000 (4294963200 = 2^32 - 4096)
  // (uint32_t)diff = 20480 + 4096 = 24576 ms > 10000 -> Lost
  TEST_ASSERT_TRUE(feed::linkStatus(true, 0xFFFFF000UL, 0x00005000UL) == feed::Link::Lost);
}

// ============================================================================
// §5 cap == 0 guarantee for all string-output functions
// ============================================================================

// Spec §5: "String-output functions write nothing when cap == 0."
// Inspector B requirement: fill the buffer with a sentinel and check every byte is unchanged.
void test_fmt_cap_zero_guarantee() {
  char buf[8];
  char sentinel[8];
  memset(sentinel, 0x5A, sizeof(sentinel));

  #define ASSERT_SENTINEL_UNCHANGED() TEST_ASSERT_EQUAL_MEMORY(sentinel, buf, sizeof(buf))

  memset(buf, 0x5A, sizeof(buf));
  feed::fmtClock(1795033494LL, buf, 0, buf, 0);
  ASSERT_SENTINEL_UNCHANGED();

  memset(buf, 0x5A, sizeof(buf));
  feed::fmtDate(1795033494LL, buf, 0);
  ASSERT_SENTINEL_UNCHANGED();

  memset(buf, 0x5A, sizeof(buf));
  feed::fmtUptime(686, buf, 0);
  ASSERT_SENTINEL_UNCHANGED();

  memset(buf, 0x5A, sizeof(buf));
  feed::fmtInt(77, buf, 0);
  ASSERT_SENTINEL_UNCHANGED();

  memset(buf, 0x5A, sizeof(buf));
  feed::fmtThousands(1516, buf, 0);
  ASSERT_SENTINEL_UNCHANGED();

  memset(buf, 0x5A, sizeof(buf));
  feed::fmtFixed(3.834f, 2, buf, 0);
  ASSERT_SENTINEL_UNCHANGED();

  memset(buf, 0x5A, sizeof(buf));
  feed::fmtUsedTotal(12.84f, 16.0f, buf, 0);
  ASSERT_SENTINEL_UNCHANGED();

  feed::clear(s_live);
  s_live.fan_count = 1;
  s_live.fans[0].rpm = 1000;
  memset(buf, 0x5A, sizeof(buf));
  feed::fmtFans(s_live, buf, 0);
  ASSERT_SENTINEL_UNCHANGED();

  memset(buf, 0x5A, sizeof(buf));
  feed::shortCpuName("Ryzen 5", buf, 0);
  ASSERT_SENTINEL_UNCHANGED();

  memset(buf, 0x5A, sizeof(buf));
  feed::shortGpuName("RTX 3060", buf, 0);
  ASSERT_SENTINEL_UNCHANGED();

  memset(buf, 0x5A, sizeof(buf));
  feed::asciiSafe("hello", buf, 0);
  ASSERT_SENTINEL_UNCHANGED();

  #undef ASSERT_SENTINEL_UNCHANGED
}

static int runAllTests() {
  UNITY_BEGIN();
  RUN_TEST(test_fmt_parse_time_valid);
  RUN_TEST(test_fmt_parse_time_invalid);
  RUN_TEST(test_fmt_clock_now_table_row_and_wrap);
  RUN_TEST(test_fmt_clock);
  RUN_TEST(test_fmt_date);
  RUN_TEST(test_fmt_uptime_table_rows);
  RUN_TEST(test_fmt_int);
  RUN_TEST(test_fmt_thousands);
  RUN_TEST(test_fmt_fixed_table_rows);
  RUN_TEST(test_fmt_used_total_table_rows);
  RUN_TEST(test_used_ratio_table_rows);
  RUN_TEST(test_fmt_fans_table_rows);
  RUN_TEST(test_short_cpu_name_table_rows);
  RUN_TEST(test_short_cpu_name_rules);
  RUN_TEST(test_short_gpu_name_table_rows);
  RUN_TEST(test_ascii_safe_table_row_and_rules);
  RUN_TEST(test_link_status);
  RUN_TEST(test_fmt_cap_zero_guarantee);
  return UNITY_END();
}

#ifdef ARDUINO
void setup() {
  delay(2000);
  runAllTests();
}

void loop() {}
#else
int main(int, char**) { return runAllTests(); }
#endif
