// test/test_diag/test_diag.cpp
// Unity tests for feed::Diag counters, verdicts, and report (spec R-ESP-003 phase 3, §2, §3, §4, §7)
// Author: Test Author

#ifdef ARDUINO
#include <Arduino.h>
#endif
#include <unity.h>
#include <string.h>
#include <math.h>
#include "feed.h"
#include "diag.h"

// File-scope shared test fixtures to avoid stack allocation (phase 1 spec §13 T-2)
static feed::Diag s_diag;
static feed::Live s_live;
static feed::Minute s_minute;
static char s_report_buf[2048];
static char s_raw_buf[650];
static char s_minute_raw_buf[3000];

void setUp() {}
void tearDown() {}

// Helpers to initialize clean, fully valid Live and Minute structs
static void clear_and_set_valid_live(feed::Live& l) {
  feed::clear(l);
  l.v = 2;
  strncpy(l.t, "2026-11-25T12:00:00", sizeof(l.t));
  l.uptime_s = 100;
  l.cpu = 25;
  l.cpu_temp = 45;
  l.cpu_clock_ghz = 2.4f;
  strncpy(l.cpu_name, "Intel CPU", sizeof(l.cpu_name));
  l.gpu = 15;
  l.gpu_temp = 50;
  l.gpu_power_w = 20.0f;
  strncpy(l.gpu_name, "Iris Xe", sizeof(l.gpu_name));
  l.vram_used_gb = 1.0f;
  l.vram_total_gb = 4.0f;
  l.ram_used_gb = 8.0f;
  l.ram_total_gb = 16.0f;
  l.net_down = 100.0f;
  l.net_up = 50.0f;
  l.disk_read = 10.0f;
  l.disk_write = 5.0f;
  l.fan_count = 0;
}

static void clear_and_set_valid_minute(feed::Minute& m) {
  feed::clear(m);
  m.v = 2;
  strncpy(m.t, "2026-11-25T12:00:00", sizeof(m.t));
  m.interval_s = 1;
  m.points = 60;
  m.arrays_full = true;
  m.disk_count = 1;
  m.disk_total = 1;
}

// ============================================================================
// 1. Counts (§3.1, §7)
// ============================================================================

// Spec §3.1: "Empty: empty_n++. Ignored: other_n++. Live: live_n++. Minute: minute_n++."
void test_diag_counts_kinds() {
  clear_and_set_valid_live(s_live);
  clear_and_set_valid_minute(s_minute);
  feed::diagReset(s_diag, 0, 0);

  // Empty
  feed::diagOnLine(s_diag, "", 0,
                  feed::Result{feed::Kind::Empty, nullptr}, s_live, s_minute, 1000);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.empty_n);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.other_n);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.live_n);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.minute_n);

  // Ignored
  feed::diagOnLine(s_diag, "{\"k\":\"other\"}", strlen("{\"k\":\"other\"}"),
                  feed::Result{feed::Kind::Ignored, nullptr}, s_live, s_minute, 2000);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.empty_n);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.other_n);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.live_n);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.minute_n);

  // Live
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 3000);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.live_n);

  // Minute
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 63000);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.minute_n);
}

// Spec §3.1: "Error: increase err_not_json, err_bad_json or err_no_kind according to r.error."
void test_diag_counts_errors() {
  clear_and_set_valid_live(s_live);
  clear_and_set_valid_minute(s_minute);
  feed::diagReset(s_diag, 0, 0);

  feed::diagOnLine(s_diag, "not_json", strlen("not_json"),
                  feed::Result{feed::Kind::Error, "not_json"}, s_live, s_minute, 1000);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.err_not_json);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.err_bad_json);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.err_no_kind);

  feed::diagOnLine(s_diag, "{", strlen("{"),
                  feed::Result{feed::Kind::Error, "bad_json"}, s_live, s_minute, 2000);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.err_not_json);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.err_bad_json);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.err_no_kind);

  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Error, "no_kind"}, s_live, s_minute, 3000);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.err_not_json);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.err_bad_json);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.err_no_kind);
}

// ============================================================================
// 2. Gaps (§3.2, §7)
// ============================================================================

// Spec §3.2: "From the second live line on: gap is nowMs - nowMs of previous live line;
// set live_gap_last, keep min and max (min starts at the first gap); 0 until two lines were seen"
void test_diag_live_gaps_tracking() {
  clear_and_set_valid_live(s_live);
  clear_and_set_valid_minute(s_minute);
  feed::diagReset(s_diag, 0, 0);

  // Before second line, all gaps are 0
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.live_gap_last);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.live_gap_min);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.live_gap_max);

  // First line at 1000 ms: still 0
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 1000);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.live_gap_last);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.live_gap_min);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.live_gap_max);

  // Second line at 2000 ms (gap 1000 ms)
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 2000);
  TEST_ASSERT_EQUAL_UINT32(1000, s_diag.live_gap_last);
  TEST_ASSERT_EQUAL_UINT32(1000, s_diag.live_gap_min);
  TEST_ASSERT_EQUAL_UINT32(1000, s_diag.live_gap_max);

  // Third line at 2900 ms (gap 900 ms -> min decreases)
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 2900);
  TEST_ASSERT_EQUAL_UINT32(900, s_diag.live_gap_last);
  TEST_ASSERT_EQUAL_UINT32(900, s_diag.live_gap_min);
  TEST_ASSERT_EQUAL_UINT32(1000, s_diag.live_gap_max);

  // Fourth line at 4100 ms (gap 1200 ms -> max increases)
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 4100);
  TEST_ASSERT_EQUAL_UINT32(1200, s_diag.live_gap_last);
  TEST_ASSERT_EQUAL_UINT32(900, s_diag.live_gap_min);
  TEST_ASSERT_EQUAL_UINT32(1200, s_diag.live_gap_max);
}

// Spec §3.2, §7, §11 P3A-17: "live_gap_over when gap > 1500 (1500 not counted, 1501 counted);
// live_gap_under when gap < 800 (800 not counted, 799 counted)"
void test_diag_live_gaps_under_and_over() {
  clear_and_set_valid_live(s_live);
  clear_and_set_valid_minute(s_minute);
  feed::diagReset(s_diag, 0, 0);

  // Base line at 1000 ms
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 1000);

  // Gap 1500 ms: at 2500 ms -> not counted in live_gap_over
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 2500);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.live_gap_over);

  // Gap 1501 ms: at 4001 ms -> counted in live_gap_over
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 4001);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.live_gap_over);

  // Gap 800 ms: at 4801 ms -> not counted in live_gap_under
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 4801);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.live_gap_under);

  // Gap 799 ms: at 5600 ms -> counted in live_gap_under
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 5600);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.live_gap_under);
}

// Spec §3.2, §7: "minute_gap_off counts gaps below 59000 or above 61000 (at 58999, 59000, 61000, 61001)"
void test_diag_minute_gaps_and_off() {
  clear_and_set_valid_live(s_live);
  clear_and_set_valid_minute(s_minute);
  feed::diagReset(s_diag, 0, 0);

  // First line at 1000 ms: 0 until two lines
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 1000);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.minute_gap_last);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.minute_gap_min);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.minute_gap_max);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.minute_gap_off);

  // Gap 58999: at 1000 + 58999 = 59999 ms -> off counted
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 59999);
  TEST_ASSERT_EQUAL_UINT32(58999, s_diag.minute_gap_last);
  TEST_ASSERT_EQUAL_UINT32(58999, s_diag.minute_gap_min);
  TEST_ASSERT_EQUAL_UINT32(58999, s_diag.minute_gap_max);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.minute_gap_off);

  // Gap 59000: at 59999 + 59000 = 118999 ms -> not off
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 118999);
  TEST_ASSERT_EQUAL_UINT32(59000, s_diag.minute_gap_last);
  TEST_ASSERT_EQUAL_UINT32(58999, s_diag.minute_gap_min);
  TEST_ASSERT_EQUAL_UINT32(59000, s_diag.minute_gap_max);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.minute_gap_off);

  // Gap 61000: at 118999 + 61000 = 179999 ms -> not off
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 179999);
  TEST_ASSERT_EQUAL_UINT32(61000, s_diag.minute_gap_last);
  TEST_ASSERT_EQUAL_UINT32(58999, s_diag.minute_gap_min);
  TEST_ASSERT_EQUAL_UINT32(61000, s_diag.minute_gap_max);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.minute_gap_off);

  // Gap 61001: at 179999 + 61001 = 241000 ms -> off counted
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 241000);
  TEST_ASSERT_EQUAL_UINT32(61001, s_diag.minute_gap_last);
  TEST_ASSERT_EQUAL_UINT32(58999, s_diag.minute_gap_min);
  TEST_ASSERT_EQUAL_UINT32(61001, s_diag.minute_gap_max);
  TEST_ASSERT_EQUAL_UINT32(2, s_diag.minute_gap_off);
}

// Spec §3.2, §7: "gap is nowMs - nowMs of the previous live line (unsigned)"
void test_diag_gap_millis_wrap() {
  clear_and_set_valid_live(s_live);
  clear_and_set_valid_minute(s_minute);
  feed::diagReset(s_diag, 0, 0);

  // Previous line near 0xFFFFFFFF
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 0xFFFFFF00U);

  // Next line wrapped to 100U -> gap is (uint32_t)(100 - 0xFFFFFF00) = 356 ms
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 100U);
  TEST_ASSERT_EQUAL_UINT32(356, s_diag.live_gap_last);
  TEST_ASSERT_EQUAL_UINT32(356, s_diag.live_gap_min);
  TEST_ASSERT_EQUAL_UINT32(356, s_diag.live_gap_max);
  // 356 ms is < 800 ms -> live_gap_under++
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.live_gap_under);
}

// ============================================================================
// 3. Lengths & Wire Length (§3.1, §3.2, §7, §11 P3A-12)
// ============================================================================

// Spec §3.1, §7, §11 P3A-12: "The stored length is wire length: len + 1 (the '\n').
// An LF line with len 511 has wire length 512, which is not over.
// len 512 is wire length 513, which is over."
void test_diag_wire_length_lf_511_512() {
  clear_and_set_valid_live(s_live);
  clear_and_set_valid_minute(s_minute);
  feed::diagReset(s_diag, 0, 0);

  // len 511 -> wire length 512 (not over 512)
  memset(s_raw_buf, 'x', 511);
  s_raw_buf[511] = '\0';
  feed::diagOnLine(s_diag, s_raw_buf, 511,
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 1000);
  TEST_ASSERT_EQUAL_UINT32(512, s_diag.live_len_last);
  TEST_ASSERT_EQUAL_UINT32(512, s_diag.live_len_max);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.live_over_512);

  // len 512 -> wire length 513 (over 512)
  memset(s_raw_buf, 'y', 512);
  s_raw_buf[512] = '\0';
  feed::diagOnLine(s_diag, s_raw_buf, 512,
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 2000);
  TEST_ASSERT_EQUAL_UINT32(513, s_diag.live_len_last);
  TEST_ASSERT_EQUAL_UINT32(513, s_diag.live_len_max);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.live_over_512);
}

// Spec §3.1, §7, §11 P3A-12: "A CRLF line with len 512 (511 bytes + '\r') is wire length 513, which is over."
void test_diag_wire_length_crlf_512() {
  clear_and_set_valid_live(s_live);
  clear_and_set_valid_minute(s_minute);
  feed::diagReset(s_diag, 0, 0);

  memset(s_raw_buf, 'z', 511);
  s_raw_buf[511] = '\r';
  s_raw_buf[512] = '\0';
  feed::diagOnLine(s_diag, s_raw_buf, 512,
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 1000);
  TEST_ASSERT_EQUAL_UINT32(513, s_diag.live_len_last);
  TEST_ASSERT_EQUAL_UINT32(513, s_diag.live_len_max);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.live_over_512);
}

// Spec §3.2, §7: "Set live_len_last, raise live_len_max; the max is kept.
// Minute: minute_len_last, minute_len_max."
void test_diag_lengths_max_retention() {
  clear_and_set_valid_live(s_live);
  clear_and_set_valid_minute(s_minute);
  feed::diagReset(s_diag, 0, 0);

  // Live wire length 400 (len 399)
  memset(s_raw_buf, 'x', 399);
  s_raw_buf[399] = '\0';
  feed::diagOnLine(s_diag, s_raw_buf, strlen(s_raw_buf),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 1000);
  TEST_ASSERT_EQUAL_UINT32(400, s_diag.live_len_last);
  TEST_ASSERT_EQUAL_UINT32(400, s_diag.live_len_max);

  // Shorter live line: wire length 200 (len 199) -> max stays 400
  s_raw_buf[199] = '\0';
  feed::diagOnLine(s_diag, s_raw_buf, strlen(s_raw_buf),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 2000);
  TEST_ASSERT_EQUAL_UINT32(200, s_diag.live_len_last);
  TEST_ASSERT_EQUAL_UINT32(400, s_diag.live_len_max);

  // Minute line: wire length 3000 (len 2999)
  memset(s_minute_raw_buf, 'y', 2999);
  s_minute_raw_buf[2999] = '\0';
  feed::diagOnLine(s_diag, s_minute_raw_buf, strlen(s_minute_raw_buf),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 3000);
  TEST_ASSERT_EQUAL_UINT32(3000, s_diag.minute_len_last);
  TEST_ASSERT_EQUAL_UINT32(3000, s_diag.minute_len_max);

  // Shorter minute line: wire length 1500 (len 1499) -> max stays 3000
  s_minute_raw_buf[1499] = '\0';
  feed::diagOnLine(s_diag, s_minute_raw_buf, strlen(s_minute_raw_buf),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 63000);
  TEST_ASSERT_EQUAL_UINT32(1500, s_diag.minute_len_last);
  TEST_ASSERT_EQUAL_UINT32(3000, s_diag.minute_len_max);
}

// ============================================================================
// 4. Raw Copy (§3.2, §3.6, §7)
// ============================================================================

// Spec §3.2, §7: "live_raw_last has no '\r', is cut at 512 bytes for a 600-byte line,
// NUL-terminated, and is reset to """."
void test_diag_live_raw_copy() {
  clear_and_set_valid_live(s_live);
  clear_and_set_valid_minute(s_minute);
  feed::diagReset(s_diag, 0, 0);

  // 1. Line ending with '\r' -> '\r' stripped
  const char* short_cr = "{\"k\":\"live\",\"v\":2}\r";
  feed::diagOnLine(s_diag, short_cr, strlen(short_cr),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 1000);
  TEST_ASSERT_EQUAL_STRING("{\"k\":\"live\",\"v\":2}", s_diag.live_raw_last);

  // 2. 600-byte line cut at 512 bytes
  for (size_t i = 0; i < 599; ++i) {
    s_raw_buf[i] = 'A' + (i % 26);
  }
  s_raw_buf[599] = '\r';
  s_raw_buf[600] = '\0';
  feed::diagOnLine(s_diag, s_raw_buf, 600,
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 2000);
  TEST_ASSERT_EQUAL_UINT32(512, strlen(s_diag.live_raw_last));
  TEST_ASSERT_EQUAL_UINT8('\0', s_diag.live_raw_last[512]);
  TEST_ASSERT_EQUAL_UINT8('A', s_diag.live_raw_last[0]);
  TEST_ASSERT_EQUAL_UINT8((char)('A' + (511 % 26)), s_diag.live_raw_last[511]);

  // 3. diagReset clears live_raw_last to ""
  feed::diagReset(s_diag, 3000, 0);
  TEST_ASSERT_EQUAL_STRING("", s_diag.live_raw_last);
}

// ============================================================================
// 5. Order and Time Match (§3.3, §7, §11 P3A-10)
// ============================================================================

// Spec §3.3, §7: "order_ok++ when the previous line counted by diagOnLine was a Live line
// received at most 1000 ms before this minute line. Otherwise order_bad++.
// Live then minute after 0 ms and after 1000 ms -> ok; after 1001 ms -> bad;
// minute with no earlier live -> bad."
void test_diag_order_live_then_minute_timing() {
  clear_and_set_valid_live(s_live);
  clear_and_set_valid_minute(s_minute);

  // 1. Minute with no earlier live line -> bad
  feed::diagReset(s_diag, 0, 0);
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 1000);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.order_ok);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.order_bad);

  // 2. Live then Minute at 0 ms gap -> ok
  feed::diagReset(s_diag, 0, 0);
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 2000);
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 2000);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.order_ok);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.order_bad);

  // 3. Live then Minute at 1000 ms gap -> ok
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 3000);
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 4000);
  TEST_ASSERT_EQUAL_UINT32(2, s_diag.order_ok);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.order_bad);

  // 4. Live then Minute at 1001 ms gap -> bad
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 5000);
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 6001);
  TEST_ASSERT_EQUAL_UINT32(2, s_diag.order_ok);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.order_bad);
}

// Spec §3.3, §7: "Empty, Error and Ignored lines in between count as 'previous line'."
void test_diag_order_no_earlier_live_and_intervening_lines() {
  clear_and_set_valid_live(s_live);
  clear_and_set_valid_minute(s_minute);

  // Live, then Error, then Minute -> bad
  feed::diagReset(s_diag, 0, 0);
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 1000);
  feed::diagOnLine(s_diag, "{", strlen("{"),
                  feed::Result{feed::Kind::Error, "bad_json"}, s_live, s_minute, 1500);
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 1600);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.order_ok);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.order_bad);

  // Live, then Empty, then Minute -> bad
  feed::diagReset(s_diag, 0, 0);
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 1000);
  feed::diagOnLine(s_diag, "", 0,
                  feed::Result{feed::Kind::Empty, nullptr}, s_live, s_minute, 1500);
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 1600);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.order_ok);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.order_bad);

  // Live, then Ignored, then Minute -> bad
  feed::diagReset(s_diag, 0, 0);
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 1000);
  feed::diagOnLine(s_diag, "{\"k\":\"other\"}", strlen("{\"k\":\"other\"}"),
                  feed::Result{feed::Kind::Ignored, nullptr}, s_live, s_minute, 1500);
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 1600);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.order_ok);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.order_bad);
}

// Spec §3.3, §7: "Compare the most recent live line's t with minute.t (strcmp, both non-empty).
// Equal -> t_match++. Different -> t_differ++. Either one empty -> count neither."
void test_diag_time_match_and_differ() {
  clear_and_set_valid_live(s_live);
  clear_and_set_valid_minute(s_minute);
  feed::diagReset(s_diag, 0, 0);

  // 1. Equal -> t_match++
  strncpy(s_live.t, "2026-11-25T12:00:00", sizeof(s_live.t));
  strncpy(s_minute.t, "2026-11-25T12:00:00", sizeof(s_minute.t));
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 1000);
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 1000);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.t_match);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.t_differ);

  // 2. Different -> t_differ++
  strncpy(s_live.t, "2026-11-25T12:00:01", sizeof(s_live.t));
  strncpy(s_minute.t, "2026-11-25T12:00:02", sizeof(s_minute.t));
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 2000);
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 2000);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.t_match);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.t_differ);

  // 3. Live t empty -> neither counted
  s_live.t[0] = '\0';
  strncpy(s_minute.t, "2026-11-25T12:00:03", sizeof(s_minute.t));
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 3000);
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 3000);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.t_match);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.t_differ);

  // 4. Minute t empty -> neither counted
  strncpy(s_live.t, "2026-11-25T12:00:04", sizeof(s_live.t));
  s_minute.t[0] = '\0';
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 4000);
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 4000);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.t_match);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.t_differ);
}

// Spec §3.3, §11 P3A-10: "Compare the most recent live line's t (whatever lines came in between)"
void test_diag_time_match_most_recent_live() {
  clear_and_set_valid_live(s_live);
  clear_and_set_valid_minute(s_minute);

  // 1. Two live lines with different non-empty t, non-live line, then minute matching only SECOND live line -> t_match
  feed::diagReset(s_diag, 0, 0);

  strncpy(s_live.t, "2026-11-25T12:00:01", sizeof(s_live.t));
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 1000);

  strncpy(s_live.t, "2026-11-25T12:00:02", sizeof(s_live.t));
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 2000);

  feed::diagOnLine(s_diag, "{\"k\":\"other\"}", strlen("{\"k\":\"other\"}"),
                  feed::Result{feed::Kind::Ignored, nullptr}, s_live, s_minute, 2100);

  strncpy(s_minute.t, "2026-11-25T12:00:02", sizeof(s_minute.t));
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 2200);

  TEST_ASSERT_EQUAL_UINT32(1, s_diag.t_match);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.t_differ);

  // 2. Reverse: minute matching only the FIRST live line -> t_differ
  feed::diagReset(s_diag, 0, 0);

  strncpy(s_live.t, "2026-11-25T12:00:01", sizeof(s_live.t));
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 1000);

  strncpy(s_live.t, "2026-11-25T12:00:02", sizeof(s_live.t));
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 2000);

  feed::diagOnLine(s_diag, "{\"k\":\"other\"}", strlen("{\"k\":\"other\"}"),
                  feed::Result{feed::Kind::Ignored, nullptr}, s_live, s_minute, 2100);

  strncpy(s_minute.t, "2026-11-25T12:00:01", sizeof(s_minute.t));
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 2200);

  TEST_ASSERT_EQUAL_UINT32(0, s_diag.t_match);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.t_differ);
}

// ============================================================================
// 6. Field Names and Masks (§2, §3.4, §7)
// ============================================================================

// Spec §3.4: Bit order and field names table
void test_diag_field_names() {
  TEST_ASSERT_EQUAL_INT(18, feed::FIELD_COUNT);
  TEST_ASSERT_EQUAL_STRING("t", feed::fieldName(0));
  TEST_ASSERT_EQUAL_STRING("uptime_s", feed::fieldName(1));
  TEST_ASSERT_EQUAL_STRING("cpu", feed::fieldName(2));
  TEST_ASSERT_EQUAL_STRING("cpu_temp", feed::fieldName(3));
  TEST_ASSERT_EQUAL_STRING("cpu_clock_ghz", feed::fieldName(4));
  TEST_ASSERT_EQUAL_STRING("cpu_name", feed::fieldName(5));
  TEST_ASSERT_EQUAL_STRING("gpu", feed::fieldName(6));
  TEST_ASSERT_EQUAL_STRING("gpu_temp", feed::fieldName(7));
  TEST_ASSERT_EQUAL_STRING("gpu_power_w", feed::fieldName(8));
  TEST_ASSERT_EQUAL_STRING("gpu_name", feed::fieldName(9));
  TEST_ASSERT_EQUAL_STRING("vram_used_gb", feed::fieldName(10));
  TEST_ASSERT_EQUAL_STRING("vram_total_gb", feed::fieldName(11));
  TEST_ASSERT_EQUAL_STRING("ram_used_gb", feed::fieldName(12));
  TEST_ASSERT_EQUAL_STRING("ram_total_gb", feed::fieldName(13));
  TEST_ASSERT_EQUAL_STRING("net_down", feed::fieldName(14));
  TEST_ASSERT_EQUAL_STRING("net_up", feed::fieldName(15));
  TEST_ASSERT_EQUAL_STRING("disk_read", feed::fieldName(16));
  TEST_ASSERT_EQUAL_STRING("disk_write", feed::fieldName(17));
}

// Spec §3.4, §7: "every bit of noval separately"
// "a bit is set when that field has no value after parsing. Ints: NO_INT, Floats: NaN, Strings: \"\", t: empty."
void test_diag_masks_noval_all_bits_individually() {
  clear_and_set_valid_minute(s_minute);

  for (int bit = 0; bit < 18; ++bit) {
    clear_and_set_valid_live(s_live);
    feed::diagReset(s_diag, 0, 0);

    switch (bit) {
      case 0: s_live.t[0] = '\0'; break;
      case 1: s_live.uptime_s = feed::NO_INT; break;
      case 2: s_live.cpu = feed::NO_INT; break;
      case 3: s_live.cpu_temp = feed::NO_INT; break;
      case 4: s_live.cpu_clock_ghz = NAN; break;
      case 5: s_live.cpu_name[0] = '\0'; break;
      case 6: s_live.gpu = feed::NO_INT; break;
      case 7: s_live.gpu_temp = feed::NO_INT; break;
      case 8: s_live.gpu_power_w = NAN; break;
      case 9: s_live.gpu_name[0] = '\0'; break;
      case 10: s_live.vram_used_gb = NAN; break;
      case 11: s_live.vram_total_gb = NAN; break;
      case 12: s_live.ram_used_gb = NAN; break;
      case 13: s_live.ram_total_gb = NAN; break;
      case 14: s_live.net_down = NAN; break;
      case 15: s_live.net_up = NAN; break;
      case 16: s_live.disk_read = NAN; break;
      case 17: s_live.disk_write = NAN; break;
    }

    feed::diagOnLine(s_diag, "{}", strlen("{}"),
                    feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 1000);
    TEST_ASSERT_EQUAL_HEX32(1UL << bit, s_diag.noval_mask_last);
  }
}

// Spec §3.4, §7: "every bit of zero separately"
// "a bit is set when an int is exactly 0 or a float is exactly 0.0. Strings never set a bit."
void test_diag_masks_zero_all_bits_individually() {
  clear_and_set_valid_minute(s_minute);

  for (int bit = 0; bit < 18; ++bit) {
    clear_and_set_valid_live(s_live);
    feed::diagReset(s_diag, 0, 0);

    bool is_string_bit = (bit == 0 || bit == 5 || bit == 9);

    switch (bit) {
      case 0: s_live.t[0] = '\0'; break;
      case 1: s_live.uptime_s = 0; break;
      case 2: s_live.cpu = 0; break;
      case 3: s_live.cpu_temp = 0; break;
      case 4: s_live.cpu_clock_ghz = 0.0f; break;
      case 5: s_live.cpu_name[0] = '\0'; break;
      case 6: s_live.gpu = 0; break;
      case 7: s_live.gpu_temp = 0; break;
      case 8: s_live.gpu_power_w = 0.0f; break;
      case 9: s_live.gpu_name[0] = '\0'; break;
      case 10: s_live.vram_used_gb = 0.0f; break;
      case 11: s_live.vram_total_gb = 0.0f; break;
      case 12: s_live.ram_used_gb = 0.0f; break;
      case 13: s_live.ram_total_gb = 0.0f; break;
      case 14: s_live.net_down = 0.0f; break;
      case 15: s_live.net_up = 0.0f; break;
      case 16: s_live.disk_read = 0.0f; break;
      case 17: s_live.disk_write = 0.0f; break;
    }

    feed::diagOnLine(s_diag, "{}", strlen("{}"),
                    feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 1000);

    if (is_string_bit) {
      TEST_ASSERT_EQUAL_HEX32(0, s_diag.zero_mask_last);
    } else {
      TEST_ASSERT_EQUAL_HEX32(1UL << bit, s_diag.zero_mask_last);
    }
  }
}

// Spec §3.4, §7: "noval_mask_any: OR every live line's noval_mask into it."
void test_diag_masks_noval_any_accumulation() {
  clear_and_set_valid_live(s_live);
  clear_and_set_valid_minute(s_minute);
  feed::diagReset(s_diag, 0, 0);

  // Line 1: bit 1 noval
  s_live.uptime_s = feed::NO_INT;
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 1000);
  TEST_ASSERT_EQUAL_HEX32(1UL << 1, s_diag.noval_mask_last);
  TEST_ASSERT_EQUAL_HEX32(1UL << 1, s_diag.noval_mask_any);

  // Line 2: bit 3 noval (uptime_s valid)
  clear_and_set_valid_live(s_live);
  s_live.cpu_temp = feed::NO_INT;
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 2000);
  TEST_ASSERT_EQUAL_HEX32(1UL << 3, s_diag.noval_mask_last);
  TEST_ASSERT_EQUAL_HEX32((1UL << 1) | (1UL << 3), s_diag.noval_mask_any);

  // Line 3: all valid -> noval_mask_last is 0, noval_mask_any retains accumulated bits
  clear_and_set_valid_live(s_live);
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 3000);
  TEST_ASSERT_EQUAL_HEX32(0, s_diag.noval_mask_last);
  TEST_ASSERT_EQUAL_HEX32((1UL << 1) | (1UL << 3), s_diag.noval_mask_any);
}

// Spec §3.4, §7: "the fans copy with 0 and 3 fans, unused slots NO_INT."
void test_diag_fans_copying() {
  clear_and_set_valid_live(s_live);
  clear_and_set_valid_minute(s_minute);

  // 1. 0 fans
  feed::diagReset(s_diag, 0, 0);
  s_live.fan_count = 0;
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 1000);
  TEST_ASSERT_EQUAL_UINT8(0, s_diag.fan_count_last);
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_diag.fan_rpm_last[0]);
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_diag.fan_rpm_last[1]);
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_diag.fan_rpm_last[2]);

  // 2. 3 fans
  feed::diagReset(s_diag, 0, 0);
  s_live.fan_count = 3;
  s_live.fans[0].rpm = 1000;
  s_live.fans[1].rpm = 1500;
  s_live.fans[2].rpm = 2000;
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 2000);
  TEST_ASSERT_EQUAL_UINT8(3, s_diag.fan_count_last);
  TEST_ASSERT_EQUAL_INT32(1000, s_diag.fan_rpm_last[0]);
  TEST_ASSERT_EQUAL_INT32(1500, s_diag.fan_rpm_last[1]);
  TEST_ASSERT_EQUAL_INT32(2000, s_diag.fan_rpm_last[2]);

  // 3. Followed, without reset, by a 1-fan line: slots 1 and 2 become NO_INT and fan_count_last is 1
  s_live.fan_count = 1;
  s_live.fans[0].rpm = 800;
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 3000);
  TEST_ASSERT_EQUAL_UINT8(1, s_diag.fan_count_last);
  TEST_ASSERT_EQUAL_INT32(800, s_diag.fan_rpm_last[0]);
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_diag.fan_rpm_last[1]);
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_diag.fan_rpm_last[2]);
}

// ============================================================================
// 7. Version & Shape Counters (§3.2, §7, §11 P3A-5, P3A-6, P3A-13)
// ============================================================================

// Spec §3.2, §7: "live_v_bad with v 1, v 2 and a missing v (NO_INT)"
void test_diag_live_v_bad() {
  clear_and_set_valid_live(s_live);
  clear_and_set_valid_minute(s_minute);
  feed::diagReset(s_diag, 0, 0);

  // v = 2: not bad
  s_live.v = 2;
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 1000);
  TEST_ASSERT_EQUAL_INT32(2, s_diag.live_v_last);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.live_v_bad);

  // v = 1: bad
  s_live.v = 1;
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 2000);
  TEST_ASSERT_EQUAL_INT32(1, s_diag.live_v_last);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.live_v_bad);

  // v = NO_INT: bad
  s_live.v = feed::NO_INT;
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 3000);
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_diag.live_v_last);
  TEST_ASSERT_EQUAL_UINT32(2, s_diag.live_v_bad);
}

// Spec §3.2, §7: "minute_v_bad with v 1, v 2 and a missing v (NO_INT)"
void test_diag_minute_v_bad() {
  clear_and_set_valid_live(s_live);
  clear_and_set_valid_minute(s_minute);
  feed::diagReset(s_diag, 0, 0);

  // v = 2: not bad
  s_minute.v = 2;
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 1000);
  TEST_ASSERT_EQUAL_INT32(2, s_diag.minute_v_last);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.minute_v_bad);

  // v = 1: bad
  s_minute.v = 1;
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 61000);
  TEST_ASSERT_EQUAL_INT32(1, s_diag.minute_v_last);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.minute_v_bad);

  // v = NO_INT: bad
  s_minute.v = feed::NO_INT;
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 121000);
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_diag.minute_v_last);
  TEST_ASSERT_EQUAL_UINT32(2, s_diag.minute_v_bad);
}

// Spec §3.2, §7: "minute_shape_bad for points 59, interval 2 and arrays_full false"
void test_diag_minute_shape_bad() {
  clear_and_set_valid_live(s_live);
  clear_and_set_valid_minute(s_minute);
  feed::diagReset(s_diag, 0, 0);

  // points = 59
  s_minute.points = 59;
  s_minute.interval_s = 1;
  s_minute.arrays_full = true;
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 1000);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.minute_shape_bad);
  TEST_ASSERT_EQUAL_INT32(59, s_diag.minute_points_last);

  // interval_s = 2
  s_minute.points = 60;
  s_minute.interval_s = 2;
  s_minute.arrays_full = true;
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 61000);
  TEST_ASSERT_EQUAL_UINT32(2, s_diag.minute_shape_bad);
  TEST_ASSERT_EQUAL_INT32(2, s_diag.minute_interval_last);

  // arrays_full = false
  s_minute.points = 60;
  s_minute.interval_s = 1;
  s_minute.arrays_full = false;
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 121000);
  TEST_ASSERT_EQUAL_UINT32(3, s_diag.minute_shape_bad);
  TEST_ASSERT_FALSE(s_diag.minute_full_last);

  // valid minute: does not increment
  s_minute.points = 60;
  s_minute.interval_s = 1;
  s_minute.arrays_full = true;
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 181000);
  TEST_ASSERT_EQUAL_UINT32(3, s_diag.minute_shape_bad);
  TEST_ASSERT_TRUE(s_diag.minute_full_last);
}

// Spec §3.2, §7, §11 P3A-13: "minute_shape_partial when minute.disk_total > minute.disk_count.
// Shape partial: disk_total 9 with disk_count 8 -> minute_shape_partial 1."
void test_diag_minute_shape_partial() {
  clear_and_set_valid_live(s_live);
  clear_and_set_valid_minute(s_minute);
  feed::diagReset(s_diag, 0, 0);

  // disk_total 8 with disk_count 8: not partial
  s_minute.disk_count = 8;
  s_minute.disk_total = 8;
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 1000);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.minute_shape_partial);
  TEST_ASSERT_EQUAL_UINT8(8, s_diag.minute_disk_count_last);
  TEST_ASSERT_EQUAL_UINT8(8, s_diag.minute_disk_total_last);

  // disk_total 9 with disk_count 8 -> minute_shape_partial++
  s_minute.disk_count = 8;
  s_minute.disk_total = 9;
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 61000);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.minute_shape_partial);
  TEST_ASSERT_EQUAL_UINT8(8, s_diag.minute_disk_count_last);
  TEST_ASSERT_EQUAL_UINT8(9, s_diag.minute_disk_total_last);
}

// ============================================================================
// 8. Verdicts (§3.5, §7, §11 P3A-13)
// ============================================================================

// Spec §3.5: "verdictLive: NotEnough when live_n < 60;
// Ok when live_gap_over == 0, live_gap_under == 0, live_over_512 == 0 and live_v_bad == 0;
// Otherwise Fail"
void test_diag_verdict_live() {
  feed::diagReset(s_diag, 0, 0);

  // Boundary check: 59 vs 60
  s_diag.live_n = 59;
  TEST_ASSERT_TRUE(feed::verdictLive(s_diag) == feed::Verdict::NotEnough);

  s_diag.live_n = 60;
  TEST_ASSERT_TRUE(feed::verdictLive(s_diag) == feed::Verdict::Ok);

  // Fail conditions
  s_diag.live_gap_over = 1;
  TEST_ASSERT_TRUE(feed::verdictLive(s_diag) == feed::Verdict::Fail);
  s_diag.live_gap_over = 0;

  s_diag.live_gap_under = 1;
  TEST_ASSERT_TRUE(feed::verdictLive(s_diag) == feed::Verdict::Fail);
  s_diag.live_gap_under = 0;

  s_diag.live_over_512 = 1;
  TEST_ASSERT_TRUE(feed::verdictLive(s_diag) == feed::Verdict::Fail);
  s_diag.live_over_512 = 0;

  s_diag.live_v_bad = 1;
  TEST_ASSERT_TRUE(feed::verdictLive(s_diag) == feed::Verdict::Fail);
}

// Spec §3.5, §7, §11 P3A-13: "verdictMinute: NotEnough when minute_n < 2, or every other Ok condition
// holds but minute_shape_partial > 0. Ok when minute_gap_off == 0, minute_v_bad == 0,
// minute_shape_bad == 0 and minute_shape_partial == 0. Otherwise Fail."
void test_diag_verdict_minute() {
  feed::diagReset(s_diag, 0, 0);

  // minute_n < 2 -> NotEnough
  s_diag.minute_n = 0;
  TEST_ASSERT_TRUE(feed::verdictMinute(s_diag) == feed::Verdict::NotEnough);

  s_diag.minute_n = 1;
  TEST_ASSERT_TRUE(feed::verdictMinute(s_diag) == feed::Verdict::NotEnough);

  // minute_n = 2, all ok -> Ok
  s_diag.minute_n = 2;
  TEST_ASSERT_TRUE(feed::verdictMinute(s_diag) == feed::Verdict::Ok);

  // minute_shape_partial > 0 with every other Ok condition -> NotEnough (§3.5, §7, §11 P3A-13)
  s_diag.minute_shape_partial = 1;
  TEST_ASSERT_TRUE(feed::verdictMinute(s_diag) == feed::Verdict::NotEnough);
  s_diag.minute_shape_partial = 0;

  // Fail conditions
  s_diag.minute_gap_off = 1;
  TEST_ASSERT_TRUE(feed::verdictMinute(s_diag) == feed::Verdict::Fail);
  s_diag.minute_gap_off = 0;

  s_diag.minute_v_bad = 1;
  TEST_ASSERT_TRUE(feed::verdictMinute(s_diag) == feed::Verdict::Fail);
  s_diag.minute_v_bad = 0;

  s_diag.minute_shape_bad = 1;
  TEST_ASSERT_TRUE(feed::verdictMinute(s_diag) == feed::Verdict::Fail);

  // Both shape_bad and shape_partial -> Fail (not NotEnough, since not all other Ok conditions hold)
  s_diag.minute_shape_partial = 1;
  TEST_ASSERT_TRUE(feed::verdictMinute(s_diag) == feed::Verdict::Fail);
}

// Spec §3.5: "verdictOrder: NotEnough when minute_n < 1; Ok when order_bad == 0; Otherwise Fail"
void test_diag_verdict_order() {
  feed::diagReset(s_diag, 0, 0);

  s_diag.minute_n = 0;
  TEST_ASSERT_TRUE(feed::verdictOrder(s_diag) == feed::Verdict::NotEnough);

  s_diag.minute_n = 1;
  s_diag.order_bad = 0;
  TEST_ASSERT_TRUE(feed::verdictOrder(s_diag) == feed::Verdict::Ok);

  s_diag.order_bad = 1;
  TEST_ASSERT_TRUE(feed::verdictOrder(s_diag) == feed::Verdict::Fail);
}

// Spec §3.5: "verdictErrors: NotEnough when live_n + minute_n == 0;
// Ok when all three error counters and overflow_n are 0; Otherwise Fail"
void test_diag_verdict_errors() {
  feed::diagReset(s_diag, 0, 0);

  s_diag.live_n = 0;
  s_diag.minute_n = 0;
  TEST_ASSERT_TRUE(feed::verdictErrors(s_diag) == feed::Verdict::NotEnough);

  // Ok with live_n = 1
  s_diag.live_n = 1;
  TEST_ASSERT_TRUE(feed::verdictErrors(s_diag) == feed::Verdict::Ok);

  // Fail on errors or overflow
  s_diag.err_not_json = 1;
  TEST_ASSERT_TRUE(feed::verdictErrors(s_diag) == feed::Verdict::Fail);
  s_diag.err_not_json = 0;

  s_diag.err_bad_json = 1;
  TEST_ASSERT_TRUE(feed::verdictErrors(s_diag) == feed::Verdict::Fail);
  s_diag.err_bad_json = 0;

  s_diag.err_no_kind = 1;
  TEST_ASSERT_TRUE(feed::verdictErrors(s_diag) == feed::Verdict::Fail);
  s_diag.err_no_kind = 0;

  s_diag.overflow_n = 1;
  TEST_ASSERT_TRUE(feed::verdictErrors(s_diag) == feed::Verdict::Fail);
}

// ============================================================================
// 9. Reset and Overflow Base (§3.6, §7, §11 P3A-2)
// ============================================================================

// Spec §3.6: "diagReset(d, nowMs, overflowsNow): sets every counter to 0;
// sets every *_last int that can be 'no value' to NO_INT; sets every mask to 0 and minute_full_last to false;
// clears the bookkeeping; sets live_raw_last to ""; records nowMs and overflowsNow"
void test_diag_reset_clears_all_state() {
  clear_and_set_valid_live(s_live);
  clear_and_set_valid_minute(s_minute);

  // Pre-reset state: populate state including live line, t, and non-zero minute_v_bad
  feed::diagReset(s_diag, 0, 0);
  strncpy(s_live.t, "2026-11-25T12:00:00", sizeof(s_live.t));
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Live, nullptr}, s_live, s_minute, 1000);
  s_diag.minute_v_bad = 5;

  feed::diagReset(s_diag, 5000, 10);

  TEST_ASSERT_EQUAL_UINT32(0, s_diag.live_n);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.minute_n);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.other_n);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.empty_n);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.err_not_json);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.err_bad_json);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.err_no_kind);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.overflow_n);

  TEST_ASSERT_EQUAL_UINT32(0, s_diag.live_gap_last);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.live_gap_min);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.live_gap_max);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.live_gap_over);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.live_gap_under);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.live_v_bad);

  TEST_ASSERT_EQUAL_UINT32(0, s_diag.minute_v_bad);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.minute_shape_bad);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.minute_shape_partial);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.minute_gap_last);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.minute_gap_min);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.minute_gap_max);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.minute_gap_off);

  TEST_ASSERT_EQUAL_UINT32(0, s_diag.live_len_last);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.live_len_max);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.live_over_512);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.minute_len_last);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.minute_len_max);

  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_diag.live_v_last);
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_diag.minute_v_last);
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_diag.minute_points_last);
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_diag.minute_interval_last);

  TEST_ASSERT_EQUAL_UINT8(0, s_diag.minute_disk_count_last);
  TEST_ASSERT_EQUAL_UINT8(0, s_diag.minute_disk_total_last);
  TEST_ASSERT_FALSE(s_diag.minute_full_last);

  TEST_ASSERT_EQUAL_UINT32(0, s_diag.order_ok);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.order_bad);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.t_match);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.t_differ);

  TEST_ASSERT_EQUAL_UINT32(0, s_diag.noval_mask_last);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.zero_mask_last);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.noval_mask_any);

  TEST_ASSERT_EQUAL_UINT8(0, s_diag.fan_count_last);
  for (int i = 0; i < feed::MAX_FANS; ++i) {
    TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_diag.fan_rpm_last[i]);
  }

  TEST_ASSERT_EQUAL_STRING("", s_diag.live_raw_last);

  // After reset, a minute line with no new live line increments order_bad and neither t_match nor t_differ
  strncpy(s_minute.t, "2026-11-25T12:00:00", sizeof(s_minute.t));
  feed::diagOnLine(s_diag, "{}", strlen("{}"),
                  feed::Result{feed::Kind::Minute, nullptr}, s_live, s_minute, 6000);
  TEST_ASSERT_EQUAL_UINT32(1, s_diag.order_bad);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.order_ok);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.t_match);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.t_differ);
}

// Spec §3.6, §7, §11 P3A-2: "overflows 5 at reset and 7 later -> overflow_n 2"
void test_diag_overflow_base() {
  feed::diagReset(s_diag, 1000, 5);
  TEST_ASSERT_EQUAL_UINT32(0, s_diag.overflow_n);

  feed::diagSetOverflows(s_diag, 7);
  TEST_ASSERT_EQUAL_UINT32(2, s_diag.overflow_n);

  feed::diagSetOverflows(s_diag, 15);
  TEST_ASSERT_EQUAL_UINT32(10, s_diag.overflow_n);
}

// ============================================================================
// 10. Report Formatting (§4, §7, §11 P3A-3)
// ============================================================================

// Spec §4, §7: "the exact full string for one built-up Diag (spec-derived literal, no whitespace)"
void test_diag_report_exact_full_string() {
  feed::diagReset(s_diag, 1000, 0);

  s_diag.live_n = 60;
  s_diag.live_gap_last = 1000;
  s_diag.live_gap_min = 950;
  s_diag.live_gap_max = 1050;
  s_diag.live_gap_over = 0;
  s_diag.live_gap_under = 0;
  s_diag.live_len_last = 250;
  s_diag.live_len_max = 300;
  s_diag.live_over_512 = 0;
  s_diag.live_v_last = 2;
  s_diag.live_v_bad = 0;

  s_diag.minute_n = 2;
  s_diag.minute_gap_last = 60000;
  s_diag.minute_gap_min = 60000;
  s_diag.minute_gap_max = 60000;
  s_diag.minute_gap_off = 0;
  s_diag.minute_len_last = 4000;
  s_diag.minute_len_max = 4100;
  s_diag.minute_v_last = 2;
  s_diag.minute_v_bad = 0;
  s_diag.minute_shape_bad = 0;
  s_diag.minute_shape_partial = 0;
  s_diag.minute_points_last = 60;
  s_diag.minute_interval_last = 1;
  s_diag.minute_disk_count_last = 2;
  s_diag.minute_disk_total_last = 2;
  s_diag.minute_full_last = true;

  s_diag.order_ok = 2;
  s_diag.order_bad = 0;
  s_diag.t_match = 2;
  s_diag.t_differ = 0;

  s_diag.err_not_json = 0;
  s_diag.err_bad_json = 0;
  s_diag.err_no_kind = 0;
  s_diag.overflow_n = 0;

  s_diag.other_n = 1;
  s_diag.empty_n = 2;

  // Bits 0 (t) and 3 (cpu_temp)
  s_diag.noval_mask_last = (1UL << 0) | (1UL << 3);
  // Bits 0 (t), 3 (cpu_temp), 6 (gpu)
  s_diag.noval_mask_any = (1UL << 0) | (1UL << 3) | (1UL << 6);
  // Bit 2 (cpu)
  s_diag.zero_mask_last = (1UL << 2);

  s_diag.fan_count_last = 2;
  s_diag.fan_rpm_last[0] = 1200;
  s_diag.fan_rpm_last[1] = 1350;
  s_diag.fan_rpm_last[2] = feed::NO_INT;

  // nowMs = 6000 -> age_s = (6000 - 1000) / 1000 = 5
  size_t written = feed::diagReport(s_diag, 6000, s_report_buf, sizeof(s_report_buf));

  const char* expected =
      "{\"k\":\"diag\",\"age_s\":5,"
      "\"live\":{\"n\":60,\"gap_last\":1000,\"gap_min\":950,\"gap_max\":1050,\"gap_over\":0,\"gap_under\":0,\"len_last\":250,\"len_max\":300,\"over_512\":0,\"v\":2,\"v_bad\":0},"
      "\"minute\":{\"n\":2,\"gap_last\":60000,\"gap_min\":60000,\"gap_max\":60000,\"gap_off\":0,\"len_last\":4000,\"len_max\":4100,\"v\":2,\"v_bad\":0,\"shape_bad\":0,\"shape_partial\":0,\"points\":60,\"interval_s\":1,\"disks\":2,\"disk_total\":2,\"full\":true},"
      "\"order\":{\"ok\":2,\"bad\":0,\"t_match\":2,\"t_differ\":0},"
      "\"errors\":{\"not_json\":0,\"bad_json\":0,\"no_kind\":0,\"overflow\":0},"
      "\"other\":1,\"empty\":2,"
      "\"noval\":[\"t\",\"cpu_temp\"],"
      "\"noval_any\":[\"t\",\"cpu_temp\",\"gpu\"],"
      "\"zero\":[\"cpu\"],"
      "\"fans\":[1200,1350],"
      "\"verdict\":{\"live\":\"ok\",\"minute\":\"ok\",\"order\":\"ok\",\"errors\":\"ok\"}}";

  TEST_ASSERT_EQUAL_STRING(expected, s_report_buf);
  TEST_ASSERT_EQUAL_UINT32(strlen(expected), written);
}

// Spec §4, §7: "null for NO_INT; empty arrays []; '-' for NotEnough verdicts"
void test_diag_report_null_for_no_int_and_empty_arrays() {
  feed::diagReset(s_diag, 1000, 0);

  size_t written = feed::diagReport(s_diag, 2000, s_report_buf, sizeof(s_report_buf));

  const char* expected =
      "{\"k\":\"diag\",\"age_s\":1,"
      "\"live\":{\"n\":0,\"gap_last\":0,\"gap_min\":0,\"gap_max\":0,\"gap_over\":0,\"gap_under\":0,\"len_last\":0,\"len_max\":0,\"over_512\":0,\"v\":null,\"v_bad\":0},"
      "\"minute\":{\"n\":0,\"gap_last\":0,\"gap_min\":0,\"gap_max\":0,\"gap_off\":0,\"len_last\":0,\"len_max\":0,\"v\":null,\"v_bad\":0,\"shape_bad\":0,\"shape_partial\":0,\"points\":null,\"interval_s\":null,\"disks\":0,\"disk_total\":0,\"full\":false},"
      "\"order\":{\"ok\":0,\"bad\":0,\"t_match\":0,\"t_differ\":0},"
      "\"errors\":{\"not_json\":0,\"bad_json\":0,\"no_kind\":0,\"overflow\":0},"
      "\"other\":0,\"empty\":0,"
      "\"noval\":[],"
      "\"noval_any\":[],"
      "\"zero\":[],"
      "\"fans\":[],"
      "\"verdict\":{\"live\":\"-\",\"minute\":\"-\",\"order\":\"-\",\"errors\":\"-\"}}";

  TEST_ASSERT_EQUAL_STRING(expected, s_report_buf);
  TEST_ASSERT_EQUAL_UINT32(strlen(expected), written);
}

// Spec §4, §7: "truncation with a small cap, and cap 0.
// With cap too small, write nothing past cap - 1, NUL-terminate, and return the bytes written."
void test_diag_report_cap_truncation_and_zero() {
  feed::diagReset(s_diag, 1000, 0);

  // cap == 0: writes nothing, returns 0
  s_report_buf[0] = 'X';
  size_t w0 = feed::diagReport(s_diag, 2000, s_report_buf, 0);
  TEST_ASSERT_EQUAL_UINT32(0, w0);
  TEST_ASSERT_EQUAL_UINT8('X', s_report_buf[0]);

  // cap == 1: writes only '\0', returns 0
  size_t w1 = feed::diagReport(s_diag, 2000, s_report_buf, 1);
  TEST_ASSERT_EQUAL_UINT32(0, w1);
  TEST_ASSERT_EQUAL_UINT8('\0', s_report_buf[0]);

  // cap == 15: writes 14 chars + '\0', returns 14
  s_report_buf[15] = 'S';
  size_t w15 = feed::diagReport(s_diag, 2000, s_report_buf, 15);
  TEST_ASSERT_EQUAL_UINT32(14, w15);
  TEST_ASSERT_EQUAL_UINT8('\0', s_report_buf[14]);
  TEST_ASSERT_EQUAL_UINT8('S', s_report_buf[15]);
  TEST_ASSERT_EQUAL_UINT32(14, strlen(s_report_buf));
  TEST_ASSERT_EQUAL_STRING_LEN("{\"k\":\"diag\",\"a", s_report_buf, 14);
}

// Spec §4, §7, §11 P3A-3: "Maximal report: fits in 2048 bytes (worst case under 2000 bytes)"
void test_diag_report_maximal_size_under_2048() {
  feed::diagReset(s_diag, 0, 0);

  s_diag.live_n = 4294967295U;
  s_diag.live_gap_last = 4294967295U;
  s_diag.live_gap_min = 4294967295U;
  s_diag.live_gap_max = 4294967295U;
  s_diag.live_gap_over = 4294967295U;
  s_diag.live_gap_under = 4294967295U;
  s_diag.live_len_last = 4294967295U;
  s_diag.live_len_max = 4294967295U;
  s_diag.live_over_512 = 4294967295U;
  s_diag.live_v_last = -2147483647;
  s_diag.live_v_bad = 4294967295U;

  s_diag.minute_n = 4294967295U;
  s_diag.minute_gap_last = 4294967295U;
  s_diag.minute_gap_min = 4294967295U;
  s_diag.minute_gap_max = 4294967295U;
  s_diag.minute_gap_off = 4294967295U;
  s_diag.minute_len_last = 4294967295U;
  s_diag.minute_len_max = 4294967295U;
  s_diag.minute_v_last = -2147483647;
  s_diag.minute_v_bad = 4294967295U;
  s_diag.minute_shape_bad = 4294967295U;
  s_diag.minute_shape_partial = 4294967295U;
  s_diag.minute_points_last = -2147483647;
  s_diag.minute_interval_last = -2147483647;
  s_diag.minute_disk_count_last = 255;
  s_diag.minute_disk_total_last = 255;
  s_diag.minute_full_last = true;

  s_diag.order_ok = 4294967295U;
  s_diag.order_bad = 4294967295U;
  s_diag.t_match = 4294967295U;
  s_diag.t_differ = 4294967295U;

  s_diag.err_not_json = 4294967295U;
  s_diag.err_bad_json = 4294967295U;
  s_diag.err_no_kind = 4294967295U;
  s_diag.overflow_n = 4294967295U;

  s_diag.other_n = 4294967295U;
  s_diag.empty_n = 4294967295U;

  s_diag.noval_mask_last = 0x3FFFFUL;
  s_diag.noval_mask_any = 0x3FFFFUL;
  s_diag.zero_mask_last = 0x3FFFFUL;

  s_diag.fan_count_last = 3;
  s_diag.fan_rpm_last[0] = -2147483647;
  s_diag.fan_rpm_last[1] = -2147483647;
  s_diag.fan_rpm_last[2] = -2147483647;

  size_t written = feed::diagReport(s_diag, 4294967295U, s_report_buf, sizeof(s_report_buf));

  TEST_ASSERT_TRUE(written < 2048);
  TEST_ASSERT_TRUE(written < 2000);
  TEST_ASSERT_EQUAL_UINT8('\0', s_report_buf[written]);
  TEST_ASSERT_EQUAL_UINT32(written, strlen(s_report_buf));
}

// ============================================================================
// Unity Test Runner Setup
// ============================================================================

static int runAllTests() {
  UNITY_BEGIN();

  // 1. Counts
  RUN_TEST(test_diag_counts_kinds);
  RUN_TEST(test_diag_counts_errors);

  // 2. Gaps
  RUN_TEST(test_diag_live_gaps_tracking);
  RUN_TEST(test_diag_live_gaps_under_and_over);
  RUN_TEST(test_diag_minute_gaps_and_off);
  RUN_TEST(test_diag_gap_millis_wrap);

  // 3. Lengths & Wire length
  RUN_TEST(test_diag_wire_length_lf_511_512);
  RUN_TEST(test_diag_wire_length_crlf_512);
  RUN_TEST(test_diag_lengths_max_retention);

  // 4. Raw copy
  RUN_TEST(test_diag_live_raw_copy);

  // 5. Order and Time Match
  RUN_TEST(test_diag_order_live_then_minute_timing);
  RUN_TEST(test_diag_order_no_earlier_live_and_intervening_lines);
  RUN_TEST(test_diag_time_match_and_differ);
  RUN_TEST(test_diag_time_match_most_recent_live);

  // 6. Field Names and Masks
  RUN_TEST(test_diag_field_names);
  RUN_TEST(test_diag_masks_noval_all_bits_individually);
  RUN_TEST(test_diag_masks_zero_all_bits_individually);
  RUN_TEST(test_diag_masks_noval_any_accumulation);
  RUN_TEST(test_diag_fans_copying);

  // 7. Version & Shape Counters
  RUN_TEST(test_diag_live_v_bad);
  RUN_TEST(test_diag_minute_v_bad);
  RUN_TEST(test_diag_minute_shape_bad);
  RUN_TEST(test_diag_minute_shape_partial);

  // 8. Verdicts
  RUN_TEST(test_diag_verdict_live);
  RUN_TEST(test_diag_verdict_minute);
  RUN_TEST(test_diag_verdict_order);
  RUN_TEST(test_diag_verdict_errors);

  // 9. Reset and Overflow Base
  RUN_TEST(test_diag_reset_clears_all_state);
  RUN_TEST(test_diag_overflow_base);

  // 10. Report Formatting
  RUN_TEST(test_diag_report_exact_full_string);
  RUN_TEST(test_diag_report_null_for_no_int_and_empty_arrays);
  RUN_TEST(test_diag_report_cap_truncation_and_zero);
  RUN_TEST(test_diag_report_maximal_size_under_2048);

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
