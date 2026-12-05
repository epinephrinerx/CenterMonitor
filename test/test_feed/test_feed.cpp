// test/test_feed/test_feed.cpp
// Unity tests for feed::parseLine and T-MEM (spec R-ESP-001 phase 1, §3 and §10)
// Author: Test Author

#ifdef ARDUINO
#include <Arduino.h>
#endif
#include <unity.h>
#include <cstdio>
#include <math.h>
#include <string.h>
#ifdef ARDUINO
#include <TFT_eSPI.h>
#endif
#include "feed.h"

// File-scope shared test fixtures to avoid stack allocation (§3.4, §13 T-2)
// and prevent DRAM exhaustion in BSS.
static feed::Live s_live;
static feed::Live s_live_backup;
static feed::Minute s_minute;
static feed::Minute s_minute_backup;

void setUp() {}
void tearDown() {}

// ============================================================================
// §3.0 clear(Live&) and clear(Minute&) tests
// ============================================================================

// Spec §3: "clear(Live& l); // every field to "no value", strings "", fan_count 0, v NO_INT"
void test_feed_clear_live() {
  // Fill with dummy dirty bytes
  memset(&s_live, 0xAA, sizeof(s_live));

  feed::clear(s_live);

  // Source: §3: v is NO_INT
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_live.v);
  // Source: §3: strings are ""
  TEST_ASSERT_EQUAL_STRING("", s_live.t);
  TEST_ASSERT_EQUAL_STRING("", s_live.cpu_name);
  TEST_ASSERT_EQUAL_STRING("", s_live.gpu_name);
  // Source: §3: int fields are NO_INT
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_live.uptime_s);
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_live.cpu);
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_live.cpu_temp);
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_live.gpu);
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_live.gpu_temp);
  // Source: §3: float fields are NAN
  TEST_ASSERT_TRUE(isnan(s_live.cpu_clock_ghz));
  TEST_ASSERT_TRUE(isnan(s_live.gpu_power_w));
  TEST_ASSERT_TRUE(isnan(s_live.vram_used_gb));
  TEST_ASSERT_TRUE(isnan(s_live.vram_total_gb));
  TEST_ASSERT_TRUE(isnan(s_live.ram_used_gb));
  TEST_ASSERT_TRUE(isnan(s_live.ram_total_gb));
  TEST_ASSERT_TRUE(isnan(s_live.net_down));
  TEST_ASSERT_TRUE(isnan(s_live.net_up));
  TEST_ASSERT_TRUE(isnan(s_live.disk_read));
  TEST_ASSERT_TRUE(isnan(s_live.disk_write));
  // Source: §3: fan_count is 0
  TEST_ASSERT_EQUAL_UINT8(0, s_live.fan_count);
}

// Spec §3: "clear(Minute& m); // same; arrays_full false; disk_count/disk_total 0"
void test_feed_clear_minute() {
  memset(&s_minute, 0x55, sizeof(s_minute));

  feed::clear(s_minute);

  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_minute.v);
  TEST_ASSERT_EQUAL_STRING("", s_minute.t);
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_minute.interval_s);
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_minute.points);
  TEST_ASSERT_FALSE(s_minute.arrays_full);
  TEST_ASSERT_EQUAL_UINT8(0, s_minute.disk_count);
  TEST_ASSERT_EQUAL_UINT8(0, s_minute.disk_total);
  TEST_ASSERT_TRUE(isnan(s_minute.ram_used_gb));
  TEST_ASSERT_TRUE(isnan(s_minute.ram_total_gb));

  // Verify all 60 points are cleared to "no value"
  for (int i = 0; i < feed::POINTS; ++i) {
    TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_minute.cpu[i]);
    TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_minute.cpu_temp[i]);
    TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_minute.ram[i]);
    TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_minute.gpu[i]);
    TEST_ASSERT_TRUE(isnan(s_minute.net_down[i]));
    TEST_ASSERT_TRUE(isnan(s_minute.net_up[i]));
  }
}

// ============================================================================
// §3.1 Line classification order tests
// ============================================================================

// Spec §3.1 Step 1: "Strip leading spaces/tabs and trailing \r, spaces, tabs. Nothing left -> Empty."
void test_feed_classify_empty() {
  feed::clear(s_live);
  feed::clear(s_minute);

  const char* lines[] = {"", "   ", "\t\t", "  \t \r ", "\r"};
  for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); ++i) {
    feed::Result res = feed::parseLine(lines[i], strlen(lines[i]), s_live, s_minute);
    // Source: §3.1 Step 1: Empty line gives Kind::Empty, error is nullptr
    TEST_ASSERT_TRUE(res.kind == feed::Kind::Empty);
    TEST_ASSERT_NULL(res.error);
  }
}

// Spec §3.1 Step 2: "The stripped line contains a \0 byte -> Error 'bad_json'."
void test_feed_classify_embedded_nul() {
  feed::clear(s_live);
  feed::clear(s_minute);

  // Line with embedded NUL: "{\"k\":\"live\"}\0extra"
  char line[32];
  memcpy(line, "{\"k\":\"live\"}\0extra", 18);

  feed::Result res = feed::parseLine(line, 18, s_live, s_minute);
  // Source: §3.1 Step 2: embedded \0 -> Error "bad_json"
  TEST_ASSERT_TRUE(res.kind == feed::Kind::Error);
  TEST_ASSERT_NOT_NULL(res.error);
  TEST_ASSERT_EQUAL_STRING("bad_json", res.error);
}

// Spec §3.1 Step 3: "First byte is not { -> Error 'not_json'."
void test_feed_classify_not_json() {
  feed::clear(s_live);
  feed::clear(s_minute);

  const char* lines[] = {"hello", "  [1, 2, 3]", "\"string\"", "12345"};
  for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); ++i) {
    feed::Result res = feed::parseLine(lines[i], strlen(lines[i]), s_live, s_minute);
    // Source: §3.1 Step 3: first byte not '{' -> Error "not_json"
    TEST_ASSERT_TRUE(res.kind == feed::Kind::Error);
    TEST_ASSERT_NOT_NULL(res.error);
    TEST_ASSERT_EQUAL_STRING("not_json", res.error);
  }
}

// Spec §3.1 Step 4: "ArduinoJson deserialization fails, or the root is not an object -> Error 'bad_json'."
// Note: Per spec §13 T-1, ArduinoJson accepts non-strict syntax like unquoted keys, so inputs that
// ArduinoJson accepts must not be tested as bad_json.
void test_feed_classify_bad_json_syntax() {
  feed::clear(s_live);
  feed::clear(s_minute);

  const char* lines[] = {"{", "{\"k\": \"live\"", "{\"k\": }"};
  for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); ++i) {
    feed::Result res = feed::parseLine(lines[i], strlen(lines[i]), s_live, s_minute);
    // Source: §3.1 Step 4: deserialization fails -> Error "bad_json"
    TEST_ASSERT_TRUE(res.kind == feed::Kind::Error);
    TEST_ASSERT_NOT_NULL(res.error);
    TEST_ASSERT_EQUAL_STRING("bad_json", res.error);
  }
}

// Spec §3.1 Step 5: "Any byte other than space or tab remains after the end of the root object -> Error 'bad_json'.
// Examples: {\"k\":\"live\"}xyz -> bad_json, {\"k\":\"live\"}{} -> bad_json, and {\"k\":\"live\"}   -> Live."
void test_feed_classify_bad_json_trailing_chars() {
  feed::clear(s_live);
  feed::clear(s_minute);

  // Example from spec: {"k":"live"}xyz -> bad_json
  const char* line1 = "{\"k\":\"live\"}xyz";
  feed::Result res1 = feed::parseLine(line1, strlen(line1), s_live, s_minute);
  TEST_ASSERT_TRUE(res1.kind == feed::Kind::Error);
  TEST_ASSERT_EQUAL_STRING("bad_json", res1.error);

  // Example from spec: {"k":"live"}{} -> bad_json
  const char* line2 = "{\"k\":\"live\"}{}";
  feed::Result res2 = feed::parseLine(line2, strlen(line2), s_live, s_minute);
  TEST_ASSERT_TRUE(res2.kind == feed::Kind::Error);
  TEST_ASSERT_EQUAL_STRING("bad_json", res2.error);

  // Example from spec: {"k":"live"}   -> Live (trailing whitespace accepted)
  const char* line3 = "{\"k\":\"live\"}  \t\r";
  feed::Result res3 = feed::parseLine(line3, strlen(line3), s_live, s_minute);
  TEST_ASSERT_TRUE(res3.kind == feed::Kind::Live);
  TEST_ASSERT_NULL(res3.error);
}

// Spec §3.1 Step 6: "k missing or not a string -> Error 'no_kind'."
void test_feed_classify_no_kind() {
  feed::clear(s_live);
  feed::clear(s_minute);

  const char* lines[] = {"{}", "{\"v\":1}", "{\"k\":123}", "{\"k\":true}", "{\"k\":null}", "{\"k\":[\"live\"]}"};
  for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); ++i) {
    feed::Result res = feed::parseLine(lines[i], strlen(lines[i]), s_live, s_minute);
    // Source: §3.1 Step 6: k missing or non-string -> Error "no_kind"
    TEST_ASSERT_TRUE(res.kind == feed::Kind::Error);
    TEST_ASSERT_NOT_NULL(res.error);
    TEST_ASSERT_EQUAL_STRING("no_kind", res.error);
  }
}

// Spec §3.1 Step 7: "k == 'live' -> Live. k == 'minute' -> Minute. Any other string -> Ignored."
void test_feed_classify_ignored_kind() {
  feed::clear(s_live);
  feed::clear(s_minute);

  const char* lines[] = {"{\"k\":\"hourly\"}", "{\"k\":\"event\"}", "{\"k\":\"unknown\"}"};
  for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); ++i) {
    feed::Result res = feed::parseLine(lines[i], strlen(lines[i]), s_live, s_minute);
    // Source: §3.1 Step 7: unknown kind -> Kind::Ignored, error nullptr
    TEST_ASSERT_TRUE(res.kind == feed::Kind::Ignored);
    TEST_ASSERT_NULL(res.error);
  }
}

// Spec §3: "live is written only when the result is Kind::Live, minute only when Kind::Minute.
// On any other result both are left byte-for-byte as they were."
void test_feed_preservation_on_non_match() {
  memset(&s_live, 0x12, sizeof(s_live));
  memset(&s_minute, 0x34, sizeof(s_minute));
  memcpy(&s_live_backup, &s_live, sizeof(s_live));
  memcpy(&s_minute_backup, &s_minute, sizeof(s_minute));

  // Non-matching lines (Empty, Error, Ignored)
  const char* non_matches[] = {"", "not json", "{\"k\":\"unknown\"}", "{\"k\":123}"};
  for (size_t i = 0; i < sizeof(non_matches) / sizeof(non_matches[0]); ++i) {
    feed::parseLine(non_matches[i], strlen(non_matches[i]), s_live, s_minute);
    // Source: §3: left byte-for-byte as they were
    TEST_ASSERT_EQUAL_INT(0, memcmp(&s_live, &s_live_backup, sizeof(s_live)));
    TEST_ASSERT_EQUAL_INT(0, memcmp(&s_minute, &s_minute_backup, sizeof(s_minute)));
  }
}

// ============================================================================
// §3.2 Live parsing and field conversion tests
// ============================================================================

// Parse complete standard live line
void test_feed_live_valid_complete() {
  feed::clear(s_live);
  feed::clear(s_minute);

  const char* json =
      "{\"v\":2,\"k\":\"live\",\"t\":\"2026-11-25T13:00:00\",\"uptime_s\":3600,"
      "\"cpu\":37,\"cpu_temp\":68,\"cpu_clock_ghz\":4.0,\"cpu_name\":\"AMD Ryzen 5 5500 6-Core Processo\","
      "\"gpu\":64,\"gpu_temp\":71,\"gpu_power_w\":152.0,\"gpu_name\":\"NVIDIA GeForce RTX 3060\","
      "\"vram_used_gb\":7.5,\"vram_total_gb\":12.0,\"ram_used_gb\":16.31,\"ram_total_gb\":32.0,"
      "\"fans\":[{\"label\":\"GPU 1\",\"rpm\":1650},{\"label\":\"GPU 2\",\"rpm\":1720}],"
      "\"net_down\":12.5,\"net_up\":3.2,\"disk_read\":45.0,\"disk_write\":12.0}";

  feed::Result res = feed::parseLine(json, strlen(json), s_live, s_minute);
  TEST_ASSERT_TRUE(res.kind == feed::Kind::Live);
  TEST_ASSERT_NULL(res.error);

  // Field assertions
  TEST_ASSERT_EQUAL_INT32(2, s_live.v);
  TEST_ASSERT_EQUAL_STRING("2026-11-25T13:00:00", s_live.t);
  TEST_ASSERT_EQUAL_INT32(3600, s_live.uptime_s);
  TEST_ASSERT_EQUAL_INT32(37, s_live.cpu);
  TEST_ASSERT_EQUAL_INT32(68, s_live.cpu_temp);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 4.0f, s_live.cpu_clock_ghz);
  TEST_ASSERT_EQUAL_STRING("AMD Ryzen 5 5500 6-Core Processo", s_live.cpu_name);
  TEST_ASSERT_EQUAL_INT32(64, s_live.gpu);
  TEST_ASSERT_EQUAL_INT32(71, s_live.gpu_temp);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 152.0f, s_live.gpu_power_w);
  TEST_ASSERT_EQUAL_STRING("NVIDIA GeForce RTX 3060", s_live.gpu_name);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 7.5f, s_live.vram_used_gb);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 12.0f, s_live.vram_total_gb);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 16.31f, s_live.ram_used_gb);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 32.0f, s_live.ram_total_gb);

  // Fans
  TEST_ASSERT_EQUAL_UINT8(2, s_live.fan_count);
  TEST_ASSERT_EQUAL_STRING("GPU 1", s_live.fans[0].label);
  TEST_ASSERT_EQUAL_INT32(1650, s_live.fans[0].rpm);
  TEST_ASSERT_EQUAL_STRING("GPU 2", s_live.fans[1].label);
  TEST_ASSERT_EQUAL_INT32(1720, s_live.fans[1].rpm);

  TEST_ASSERT_FLOAT_WITHIN(0.01f, 12.5f, s_live.net_down);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 3.2f, s_live.net_up);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 45.0f, s_live.disk_read);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 12.0f, s_live.disk_write);
}

// Spec §2 & §3.2: Nullable fields set to null -> "no value" (NO_INT or NAN or "")
void test_feed_live_nulls_scenario() {
  feed::clear(s_live);
  feed::clear(s_minute);

  const char* json =
      "{\"k\":\"live\",\"cpu\":15,\"ram_used_gb\":8.0,\"ram_total_gb\":16.0,\"net_down\":0.0,\"net_up\":0.0,"
      "\"uptime_s\":null,\"cpu_temp\":null,\"cpu_clock_ghz\":null,\"cpu_name\":null,"
      "\"gpu\":null,\"gpu_temp\":null,\"gpu_power_w\":null,\"gpu_name\":null,"
      "\"vram_used_gb\":null,\"vram_total_gb\":null,\"disk_read\":null,\"disk_write\":null,"
      "\"fans\":[]}";

  feed::Result res = feed::parseLine(json, strlen(json), s_live, s_minute);
  TEST_ASSERT_TRUE(res.kind == feed::Kind::Live);

  // Source: §3.2: null int -> NO_INT
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_live.uptime_s);
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_live.cpu_temp);
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_live.gpu);
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_live.gpu_temp);

  // Source: §3.2: null float -> NAN
  TEST_ASSERT_TRUE(isnan(s_live.cpu_clock_ghz));
  TEST_ASSERT_TRUE(isnan(s_live.gpu_power_w));
  TEST_ASSERT_TRUE(isnan(s_live.vram_used_gb));
  TEST_ASSERT_TRUE(isnan(s_live.vram_total_gb));
  TEST_ASSERT_TRUE(isnan(s_live.disk_read));
  TEST_ASSERT_TRUE(isnan(s_live.disk_write));

  // Source: §3.2: null string -> ""
  TEST_ASSERT_EQUAL_STRING("", s_live.cpu_name);
  TEST_ASSERT_EQUAL_STRING("", s_live.gpu_name);

  // Fans empty array -> fan_count = 0
  TEST_ASSERT_EQUAL_UINT8(0, s_live.fan_count);
}

// Spec §3.1: "v is never checked. It follows the int rule. v:1, v:2, v:7 and a missing v are all accepted."
void test_feed_live_v_handling() {
  feed::clear(s_live);
  feed::clear(s_minute);

  // v: 1
  const char* line_v1 = "{\"k\":\"live\",\"v\":1}";
  feed::parseLine(line_v1, strlen(line_v1), s_live, s_minute);
  TEST_ASSERT_EQUAL_INT32(1, s_live.v);

  // v: 7
  const char* line_v7 = "{\"k\":\"live\",\"v\":7}";
  feed::parseLine(line_v7, strlen(line_v7), s_live, s_minute);
  TEST_ASSERT_EQUAL_INT32(7, s_live.v);

  // missing v -> NO_INT
  const char* line_no_v = "{\"k\":\"live\"}";
  feed::parseLine(line_no_v, strlen(line_no_v), s_live, s_minute);
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_live.v);
}

// Spec §3.2: Int and float conversion rules
void test_feed_field_conversions() {
  feed::clear(s_live);
  feed::clear(s_minute);

  // Int rule: float with finite lround result in range
  // 37.4 rounded -> 37; 37.6 rounded -> 38
  const char* json1 = "{\"k\":\"live\",\"cpu\":37.4,\"cpu_temp\":37.6}";
  feed::parseLine(json1, strlen(json1), s_live, s_minute);
  TEST_ASSERT_EQUAL_INT32(37, s_live.cpu);
  TEST_ASSERT_EQUAL_INT32(38, s_live.cpu_temp);

  // Int rule: out of range (> INT32_MAX or == INT32_MIN) -> NO_INT
  const char* json2 = "{\"k\":\"live\",\"cpu\":3000000000,\"cpu_temp\":-2147483648}";
  feed::parseLine(json2, strlen(json2), s_live, s_minute);
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_live.cpu);
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_live.cpu_temp);

  // Int rule: string or bool -> NO_INT
  const char* json3 = "{\"k\":\"live\",\"cpu\":\"50\",\"cpu_temp\":true}";
  feed::parseLine(json3, strlen(json3), s_live, s_minute);
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_live.cpu);
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_live.cpu_temp);

  // Float rule: JSON integer converted to float
  const char* json4 = "{\"k\":\"live\",\"ram_used_gb\":16}";
  feed::parseLine(json4, strlen(json4), s_live, s_minute);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 16.0f, s_live.ram_used_gb);

  // Float rule: string or bool -> NAN
  const char* json5 = "{\"k\":\"live\",\"ram_used_gb\":\"16.0\",\"ram_total_gb\":false}";
  feed::parseLine(json5, strlen(json5), s_live, s_minute);
  TEST_ASSERT_TRUE(isnan(s_live.ram_used_gb));
  TEST_ASSERT_TRUE(isnan(s_live.ram_total_gb));
}

// Spec §3.2: String truncation and UTF-8 split handling
// "If cutting at the limit would split a UTF-8 multi-byte sequence (lead byte 11xxxxxx
// whose continuation bytes do not all fit), cut before that lead byte."
void test_feed_string_truncation_utf8() {
  feed::clear(s_live);
  feed::clear(s_minute);

  // NAME_LEN is 33 bytes (max 32 bytes + NUL).
  // Construct 31 ASCII bytes ('A') + 2-byte UTF-8 character "\xC3\xA9" ('é')
  // Total string length 33 bytes.
  // Cutting at 32 bytes would leave lead byte '\xC3' without '\xA9'.
  // Spec rule requires cutting BEFORE '\xC3', resulting in 31 'A's.
  char long_name[64];
  memset(long_name, 'A', 31);
  long_name[31] = '\xC3';
  long_name[32] = '\xA9';
  long_name[33] = '\0';

  char json[128];
  snprintf(json, sizeof(json), "{\"k\":\"live\",\"cpu_name\":\"%s\"}", long_name);

  feed::parseLine(json, strlen(json), s_live, s_minute);
  // Hand calc: 31 'A' characters + NUL = 31 bytes
  TEST_ASSERT_EQUAL_UINT32(31, (uint32_t)strlen(s_live.cpu_name));
  TEST_ASSERT_EQUAL_INT8('\0', s_live.cpu_name[31]);
}

// Spec §3.2: fans array rules
void test_feed_live_fans_rules() {
  feed::clear(s_live);
  feed::clear(s_minute);

  // Not an array -> fan_count = 0
  const char* json1 = "{\"k\":\"live\",\"fans\":null}";
  feed::parseLine(json1, strlen(json1), s_live, s_minute);
  TEST_ASSERT_EQUAL_UINT8(0, s_live.fan_count);

  // Skip non-object elements and negative / NO_INT rpm
  // Fan 1: non-object (123) -> skip
  // Fan 2: valid (1000) -> keep
  // Fan 3: negative rpm (-50) -> skip
  // Fan 4: missing label -> keep with label ""
  // Fan 5: valid (2000) -> keep (3rd kept)
  // Fan 6: valid (3000) -> dropped (> MAX_FANS = 3)
  const char* json2 =
      "{\"k\":\"live\",\"fans\":["
      "123,"
      "{\"label\":\"F1\",\"rpm\":1000},"
      "{\"label\":\"F2\",\"rpm\":-50},"
      "{\"rpm\":1500},"
      "{\"label\":\"F4\",\"rpm\":2000},"
      "{\"label\":\"F5\",\"rpm\":3000}"
      "]}";
  feed::parseLine(json2, strlen(json2), s_live, s_minute);
  // Source: §3.2: at most MAX_FANS (3) kept
  TEST_ASSERT_EQUAL_UINT8(3, s_live.fan_count);

  TEST_ASSERT_EQUAL_STRING("F1", s_live.fans[0].label);
  TEST_ASSERT_EQUAL_INT32(1000, s_live.fans[0].rpm);

  // Missing label gives ""
  TEST_ASSERT_EQUAL_STRING("", s_live.fans[1].label);
  TEST_ASSERT_EQUAL_INT32(1500, s_live.fans[1].rpm);

  TEST_ASSERT_EQUAL_STRING("F4", s_live.fans[2].label);
  TEST_ASSERT_EQUAL_INT32(2000, s_live.fans[2].rpm);
}

// ============================================================================
// §3.3 Minute arrays and arrays_full tests
// ============================================================================

// Helper to format a 60-point array into a JSON buffer
static void append_int_array(char*& p, const char* key, int value, int count) {
  p += sprintf(p, "\"%s\":[", key);
  for (int i = 0; i < count; ++i) {
    p += sprintf(p, "%s%d", (i > 0 ? "," : ""), value);
  }
  p += sprintf(p, "],");
}

static void append_distinct_int_array(char*& p, const char* key, int base, int v0, int v5, int v59, int count) {
  p += sprintf(p, "\"%s\":[", key);
  for (int i = 0; i < count; ++i) {
    int val = (i == 0) ? v0 : ((i == 5) ? v5 : ((i == 59) ? v59 : base));
    p += sprintf(p, "%s%d", (i > 0 ? "," : ""), val);
  }
  p += sprintf(p, "],");
}

static void append_float_array(char*& p, const char* key, float value, int count, int prec = 1) {
  p += sprintf(p, "\"%s\":[", key);
  for (int i = 0; i < count; ++i) {
    p += sprintf(p, "%s%.*f", (i > 0 ? "," : ""), prec, value);
  }
  p += sprintf(p, "],");
}

static void append_distinct_float_array(char*& p, const char* key, float base, float v0, float v5, float v59, int count, int prec = 1) {
  p += sprintf(p, "\"%s\":[", key);
  for (int i = 0; i < count; ++i) {
    float val = (i == 0) ? v0 : ((i == 5) ? v5 : ((i == 59) ? v59 : base));
    p += sprintf(p, "%s%.*f", (i > 0 ? "," : ""), prec, val);
  }
  p += sprintf(p, "],");
}

// Spec §3.3: arrays_full true conditions & distinct values at indices 0, 5, 59
void test_feed_minute_valid_and_arrays_full() {
  feed::clear(s_live);
  feed::clear(s_minute);

  // Build a valid minute JSON with 60 points in each array and 2 disks.
  // Uses distinct values at indices 0, 5, and 59 for each array per Inspector B requirement.
  static char json[4096];
  char* p = json;
  p += sprintf(p, "{\"v\":2,\"k\":\"minute\",\"t\":\"2026-11-25T13:00:00\",\"interval_s\":60,\"points\":60,");
  append_distinct_int_array(p, "cpu", 12, 10, 15, 20, 60);
  append_distinct_int_array(p, "cpu_temp", 32, 30, 35, 40, 60);
  append_distinct_int_array(p, "ram", 52, 50, 55, 60, 60);
  append_distinct_int_array(p, "gpu", 72, 70, 75, 80, 60);
  append_distinct_float_array(p, "net_down", 10.2f, 10.1f, 10.5f, 10.9f, 60);
  append_distinct_float_array(p, "net_up", 20.2f, 20.1f, 20.5f, 20.9f, 60);
  p += sprintf(p, "\"ram_used_gb\":16.0,\"ram_total_gb\":32.0,\"disks\":[");
  // Disk 1
  p += sprintf(p, "{\"n\":0,\"free_gb\":500.5,");
  append_distinct_float_array(p, "read", 100.2f, 100.1f, 100.5f, 100.9f, 60);
  append_distinct_float_array(p, "write", 200.2f, 200.1f, 200.5f, 200.9f, 60);
  if (*(p - 1) == ',') --p; // remove trailing comma
  p += sprintf(p, "},");
  // Disk 2
  p += sprintf(p, "{\"n\":1,\"free_gb\":250.5,");
  append_distinct_float_array(p, "read", 110.2f, 110.1f, 110.5f, 110.9f, 60);
  append_distinct_float_array(p, "write", 210.2f, 210.1f, 210.5f, 210.9f, 60);
  if (*(p - 1) == ',') --p;
  p += sprintf(p, "}]}");

  feed::Result res = feed::parseLine(json, strlen(json), s_live, s_minute);
  TEST_ASSERT_TRUE(res.kind == feed::Kind::Minute);
  TEST_ASSERT_NULL(res.error);

  // Source: §3.3: arrays_full holds all 3 conditions -> true
  TEST_ASSERT_TRUE(s_minute.arrays_full);
  TEST_ASSERT_EQUAL_UINT8(2, s_minute.disk_count);
  TEST_ASSERT_EQUAL_UINT8(2, s_minute.disk_total);

  // Spec §3.3: Verify distinct values at indices 0, 5, 59 for every minute array
  TEST_ASSERT_EQUAL_INT32(10, s_minute.cpu[0]);
  TEST_ASSERT_EQUAL_INT32(15, s_minute.cpu[5]);
  TEST_ASSERT_EQUAL_INT32(20, s_minute.cpu[59]);

  TEST_ASSERT_EQUAL_INT32(30, s_minute.cpu_temp[0]);
  TEST_ASSERT_EQUAL_INT32(35, s_minute.cpu_temp[5]);
  TEST_ASSERT_EQUAL_INT32(40, s_minute.cpu_temp[59]);

  TEST_ASSERT_EQUAL_INT32(50, s_minute.ram[0]);
  TEST_ASSERT_EQUAL_INT32(55, s_minute.ram[5]);
  TEST_ASSERT_EQUAL_INT32(60, s_minute.ram[59]);

  TEST_ASSERT_EQUAL_INT32(70, s_minute.gpu[0]);
  TEST_ASSERT_EQUAL_INT32(75, s_minute.gpu[5]);
  TEST_ASSERT_EQUAL_INT32(80, s_minute.gpu[59]);

  TEST_ASSERT_FLOAT_WITHIN(0.01f, 10.1f, s_minute.net_down[0]);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 10.5f, s_minute.net_down[5]);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 10.9f, s_minute.net_down[59]);

  TEST_ASSERT_FLOAT_WITHIN(0.01f, 20.1f, s_minute.net_up[0]);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 20.5f, s_minute.net_up[5]);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 20.9f, s_minute.net_up[59]);

  // Disk n, free_gb, read, write distinct values at indices 0, 5, 59
  TEST_ASSERT_EQUAL_INT32(0, s_minute.disks[0].n);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 500.5f, s_minute.disks[0].free_gb);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 100.1f, s_minute.disks[0].read[0]);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 100.5f, s_minute.disks[0].read[5]);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 100.9f, s_minute.disks[0].read[59]);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 200.1f, s_minute.disks[0].write[0]);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 200.5f, s_minute.disks[0].write[5]);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 200.9f, s_minute.disks[0].write[59]);

  TEST_ASSERT_EQUAL_INT32(1, s_minute.disks[1].n);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 250.5f, s_minute.disks[1].free_gb);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 110.1f, s_minute.disks[1].read[0]);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 110.5f, s_minute.disks[1].read[5]);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 110.9f, s_minute.disks[1].read[59]);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 210.1f, s_minute.disks[1].write[0]);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 210.5f, s_minute.disks[1].write[5]);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 210.9f, s_minute.disks[1].write[59]);
}

// Spec §3.3: arrays_full is false when conditions are not met
void test_feed_minute_arrays_full_false() {
  feed::clear(s_live);
  feed::clear(s_minute);

  // Condition 1 fail: cpu has 59 elements (< 60)
  static char json1[3072];
  char* p1 = json1;
  p1 += sprintf(p1, "{\"k\":\"minute\",");
  append_int_array(p1, "cpu", 20, 59); // 59 elements!
  append_int_array(p1, "cpu_temp", 50, 60);
  append_int_array(p1, "ram", 40, 60);
  append_int_array(p1, "gpu", 30, 60);
  append_float_array(p1, "net_down", 1.0f, 60);
  append_float_array(p1, "net_up", 1.0f, 60);
  p1 += sprintf(p1, "\"disks\":[]}");

  feed::parseLine(json1, strlen(json1), s_live, s_minute);
  // Source: §3.3: cpu does not have exactly 60 elements -> arrays_full false
  TEST_ASSERT_FALSE(s_minute.arrays_full);

  // Condition 2: disks is an empty array -> allowed!
  // If 6 main arrays have 60 elements and disks: [] -> arrays_full true
  static char json2[3072];
  char* p2 = json2;
  p2 += sprintf(p2, "{\"k\":\"minute\",");
  append_int_array(p2, "cpu", 20, 60);
  append_int_array(p2, "cpu_temp", 50, 60);
  append_int_array(p2, "ram", 40, 60);
  append_int_array(p2, "gpu", 30, 60);
  append_float_array(p2, "net_down", 1.0f, 60);
  append_float_array(p2, "net_up", 1.0f, 60);
  p2 += sprintf(p2, "\"disks\":[]}");

  feed::parseLine(json2, strlen(json2), s_live, s_minute);
  // Source: §3.3: "disks is an array. An empty array is allowed." -> arrays_full true
  TEST_ASSERT_TRUE(s_minute.arrays_full);

  // Condition 2 fail: disks is NOT an array (e.g. null) -> arrays_full false
  static char json3[3072];
  char* p3 = json3;
  p3 += sprintf(p3, "{\"k\":\"minute\",");
  append_int_array(p3, "cpu", 20, 60);
  append_int_array(p3, "cpu_temp", 50, 60);
  append_int_array(p3, "ram", 40, 60);
  append_int_array(p3, "gpu", 30, 60);
  append_float_array(p3, "net_down", 1.0f, 60);
  append_float_array(p3, "net_up", 1.0f, 60);
  p3 += sprintf(p3, "\"disks\":null}");

  feed::parseLine(json3, strlen(json3), s_live, s_minute);
  // Source: §3.3: disks not array -> arrays_full false
  TEST_ASSERT_FALSE(s_minute.arrays_full);

  // Condition 3 fail (read 59 elements): six full main arrays + one disk whose read has 59 elements
  // Source: §3.3 condition 3 & Inspector B item a
  static char json4[4096];
  char* p4 = json4;
  p4 += sprintf(p4, "{\"k\":\"minute\",");
  append_int_array(p4, "cpu", 20, 60);
  append_int_array(p4, "cpu_temp", 50, 60);
  append_int_array(p4, "ram", 40, 60);
  append_int_array(p4, "gpu", 30, 60);
  append_float_array(p4, "net_down", 1.0f, 60);
  append_float_array(p4, "net_up", 1.0f, 60);
  p4 += sprintf(p4, "\"disks\":[{\"n\":0,\"free_gb\":100.0,");
  append_float_array(p4, "read", 1.0f, 59); // 59 elements!
  append_float_array(p4, "write", 2.0f, 60); // 60 elements
  if (*(p4 - 1) == ',') --p4;
  p4 += sprintf(p4, "}]}");

  feed::parseLine(json4, strlen(json4), s_live, s_minute);
  // Source: §3.3: disk read has 59 elements != 60 -> arrays_full false
  TEST_ASSERT_FALSE(s_minute.arrays_full);

  // Condition 3 fail (write 59 elements): six full main arrays + one disk whose write has 59 elements
  // Source: §3.3 condition 3 & Inspector B item a
  static char json5[4096];
  char* p5 = json5;
  p5 += sprintf(p5, "{\"k\":\"minute\",");
  append_int_array(p5, "cpu", 20, 60);
  append_int_array(p5, "cpu_temp", 50, 60);
  append_int_array(p5, "ram", 40, 60);
  append_int_array(p5, "gpu", 30, 60);
  append_float_array(p5, "net_down", 1.0f, 60);
  append_float_array(p5, "net_up", 1.0f, 60);
  p5 += sprintf(p5, "\"disks\":[{\"n\":0,\"free_gb\":100.0,");
  append_float_array(p5, "read", 1.0f, 60); // 60 elements
  append_float_array(p5, "write", 2.0f, 59); // 59 elements!
  if (*(p5 - 1) == ',') --p5;
  p5 += sprintf(p5, "}]}");

  feed::parseLine(json5, strlen(json5), s_live, s_minute);
  // Source: §3.3: disk write has 59 elements != 60 -> arrays_full false
  TEST_ASSERT_FALSE(s_minute.arrays_full);
}

// Spec §3.3: 59-element missing slot & 61-element array dropping beyond POINTS
void test_feed_minute_missing_slot_and_61_elements() {
  feed::clear(s_live);
  feed::clear(s_minute);

  // 1. 59-element array missing slot
  // Source: §3.3: "Element i goes into slot i for i < POINTS. Slots that have no element get 'no value'."
  static char json1[3072];
  char* p1 = json1;
  p1 += sprintf(p1, "{\"k\":\"minute\",");
  append_distinct_int_array(p1, "cpu", 12, 10, 15, 999, 59); // 59 elements; index 59 missing!
  append_int_array(p1, "cpu_temp", 50, 60);
  append_int_array(p1, "ram", 40, 60);
  append_int_array(p1, "gpu", 30, 60);
  append_float_array(p1, "net_down", 1.0f, 60);
  append_float_array(p1, "net_up", 1.0f, 60);
  p1 += sprintf(p1, "\"disks\":[]}");

  feed::parseLine(json1, strlen(json1), s_live, s_minute);
  TEST_ASSERT_EQUAL_INT32(10, s_minute.cpu[0]);
  TEST_ASSERT_EQUAL_INT32(15, s_minute.cpu[5]);
  // Source: §3.3: Slot 59 has no element -> NO_INT
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_minute.cpu[59]);
  TEST_ASSERT_FALSE(s_minute.arrays_full);

  // 2. 61-element main array
  // Source: §3.3: "Elements beyond POINTS are dropped." & condition 1: "exactly POINTS elements"
  static char json2[3072];
  char* p2 = json2;
  p2 += sprintf(p2, "{\"k\":\"minute\",");
  append_distinct_int_array(p2, "cpu", 12, 10, 15, 20, 61); // 61 elements!
  append_int_array(p2, "cpu_temp", 50, 60);
  append_int_array(p2, "ram", 40, 60);
  append_int_array(p2, "gpu", 30, 60);
  append_float_array(p2, "net_down", 1.0f, 60);
  append_float_array(p2, "net_up", 1.0f, 60);
  p2 += sprintf(p2, "\"disks\":[]}");

  feed::parseLine(json2, strlen(json2), s_live, s_minute);
  TEST_ASSERT_EQUAL_INT32(10, s_minute.cpu[0]);
  TEST_ASSERT_EQUAL_INT32(15, s_minute.cpu[5]);
  TEST_ASSERT_EQUAL_INT32(20, s_minute.cpu[59]);
  // Source: §3.3: 61 elements != 60 -> arrays_full false
  TEST_ASSERT_FALSE(s_minute.arrays_full);
}

// Spec §3.3: "An element that fails its rule (null, string, …) still counts toward the array's length.
// Its slot gets 'no value'."
void test_feed_minute_bad_element_counts_toward_length() {
  feed::clear(s_live);
  feed::clear(s_minute);

  // Build cpu array with 60 elements where element 5 is null
  static char json[3072];
  char* p = json;
  p += sprintf(p, "{\"k\":\"minute\",\"cpu\":[");
  for (int i = 0; i < 60; ++i) {
    if (i == 5) {
      p += sprintf(p, "%snull", (i > 0 ? "," : ""));
    } else {
      p += sprintf(p, "%s50", (i > 0 ? "," : ""));
    }
  }
  p += sprintf(p, "],");
  append_int_array(p, "cpu_temp", 50, 60);
  append_int_array(p, "ram", 40, 60);
  append_int_array(p, "gpu", 30, 60);
  append_float_array(p, "net_down", 1.0f, 60);
  append_float_array(p, "net_up", 1.0f, 60);
  p += sprintf(p, "\"disks\":[]}");

  feed::parseLine(json, strlen(json), s_live, s_minute);

  // Source: §3.3: Element 5 gets NO_INT
  TEST_ASSERT_EQUAL_INT32(feed::NO_INT, s_minute.cpu[5]);
  TEST_ASSERT_EQUAL_INT32(50, s_minute.cpu[0]);
  // Source: §3.3: Element still counts toward length of 60 -> arrays_full true
  TEST_ASSERT_TRUE(s_minute.arrays_full);
}

// Spec §3.3: disks limits (MAX_DISKS = 8) and disk_total
void test_feed_minute_disks_limits() {
  feed::clear(s_live);
  feed::clear(s_minute);

  // 10 disk objects in disks array
  static char json[2048];
  char* p = json;
  p += sprintf(p, "{\"k\":\"minute\",\"disks\":[");
  for (int i = 0; i < 10; ++i) {
    p += sprintf(p, "%s{\"n\":%d,\"free_gb\":100.0,\"read\":[],\"write\":[]}", (i > 0 ? "," : ""), i);
  }
  p += sprintf(p, "]}");

  feed::parseLine(json, strlen(json), s_live, s_minute);
  // Source: §3.3: MAX_DISKS (8) kept
  TEST_ASSERT_EQUAL_UINT8(feed::MAX_DISKS, s_minute.disk_count);
  // Source: §3.3: disk_total counts all 10 objects
  TEST_ASSERT_EQUAL_UINT8(10, s_minute.disk_total);
}

// Spec §3.3 & Inspector B item c:
// - Mix scalar elements with disk objects; assert kept order, disk_count, and that disk_total counts objects only.
// - Saturation of disk_total at 255 using minimal disk objects that fit within a static buffer (~801 bytes).
void test_feed_minute_disks_mixed_and_saturation() {
  feed::clear(s_live);
  feed::clear(s_minute);

  // 1. Mix scalar elements with disk objects
  // Elements:
  // [0] 123 (scalar int -> skipped)
  // [1] {"n":0,...} (object -> kept as disk 0)
  // [2] "skipped_str" (scalar str -> skipped)
  // [3] null (scalar null -> skipped)
  // [4] true (scalar bool -> skipped)
  // [5] {"n":1,...} (object -> kept as disk 1)
  // [6] [1, 2] (array -> skipped)
  // [7] {"n":2,...} (object -> kept as disk 2)
  const char* json_mixed =
      "{\"k\":\"minute\",\"disks\":["
      "123,"
      "{\"n\":0,\"free_gb\":10.0,\"read\":[],\"write\":[]},"
      "\"skipped_str\","
      "null,"
      "true,"
      "{\"n\":1,\"free_gb\":20.0,\"read\":[],\"write\":[]},"
      "[1,2],"
      "{\"n\":2,\"free_gb\":30.0,\"read\":[],\"write\":[]}"
      "]}";

  feed::parseLine(json_mixed, strlen(json_mixed), s_live, s_minute);
  // Kept count: 3 objects kept
  TEST_ASSERT_EQUAL_UINT8(3, s_minute.disk_count);
  // Total objects: 3 (scalars are not counted in disk_total)
  TEST_ASSERT_EQUAL_UINT8(3, s_minute.disk_total);
  // Kept order: disk 0 (n=0), disk 1 (n=1), disk 2 (n=2)
  TEST_ASSERT_EQUAL_INT32(0, s_minute.disks[0].n);
  TEST_ASSERT_EQUAL_INT32(1, s_minute.disks[1].n);
  TEST_ASSERT_EQUAL_INT32(2, s_minute.disks[2].n);

  // 2. Saturation of disk_total at 255
  // 260 minimal object elements "{}" fit in an 801-byte static buffer (20 prefix + 260*2 + 259 + 2 suffix).
  // Note: Conforming full disks (with 60-point read/write arrays ~1.5 KB each) would require ~380 KB and exceed
  // both ESP32 RAM and the 8191-byte LineBuffer limit. Minimal objects test parser saturation safely.
  static char s_saturation_json[1024];
  char* p_sat = s_saturation_json;
  p_sat += sprintf(p_sat, "{\"k\":\"minute\",\"disks\":[");
  for (int i = 0; i < 260; ++i) {
    p_sat += sprintf(p_sat, "%s{}", (i > 0 ? "," : ""));
  }
  p_sat += sprintf(p_sat, "]}");

  feed::clear(s_minute);
  feed::parseLine(s_saturation_json, strlen(s_saturation_json), s_live, s_minute);
  // At most MAX_DISKS (8) kept
  TEST_ASSERT_EQUAL_UINT8(feed::MAX_DISKS, s_minute.disk_count);
  // Source: §3.3: "disk_total counts every object element, clamped to 255."
  // 260 objects clamped to 255
  TEST_ASSERT_EQUAL_UINT8(255, s_minute.disk_total);
}

// ============================================================================
// §10 T-MEM verification test
// ============================================================================

// Helper to generate a 6 KB minute line with 4 disks and 60 points each
static size_t generate_6k_minute_line(char* buf, size_t cap) {
  char* p = buf;
  p += snprintf(p, cap - (p - buf),
                "{\"v\":2,\"k\":\"minute\",\"t\":\"2026-11-25T13:00:00\",\"interval_s\":60,\"points\":60,");

  // 6 main arrays (60 points each)
  append_int_array(p, "cpu", 35, 60);
  append_int_array(p, "cpu_temp", 65, 60);
  append_int_array(p, "ram", 50, 60);
  append_int_array(p, "gpu", 45, 60);
  append_float_array(p, "net_down", 125.250f, 60, 3);
  append_float_array(p, "net_up", 145.750f, 60, 3);

  p += snprintf(p, cap - (p - buf), "\"ram_used_gb\":16.31,\"ram_total_gb\":32.0,\"disks\":[");

  // 4 disks with 60 points of read and write each
  for (int d = 0; d < 4; ++d) {
    p += snprintf(p, cap - (p - buf), "%s{\"n\":%d,\"free_gb\":512.0,", (d > 0 ? "," : ""), d);
    append_float_array(p, "read", 125.500f, 60, 3);
    append_float_array(p, "write", 110.200f, 60, 3);
    if (*(p - 1) == ',') --p; // remove trailing comma
    p += snprintf(p, cap - (p - buf), "}");
  }
  p += snprintf(p, cap - (p - buf), "]}");

  return (size_t)(p - buf);
}

// Spec §10: T-MEM
// "Create the five real TFT_eSprite objects of §6 with the sizes and colour depths in the table,
// in the same order. Construct them on a TFT_eSPI instance; tft.init() is not needed just to allocate.
// Keep them alive until the end of the test.
// Then parse a 6 KB minute line with 4 disks and 60 points each.
// Expect Kind::Minute, arrays_full true and disk_count 4.
// Report ESP.getFreeHeap() and ESP.getMaxAllocHeap() at that point with TEST_MESSAGE."
void test_mem_sprite_allocation_and_parse() {
#ifdef ARDUINO  // sprites need the real board; native runs only the parse part
  TFT_eSPI tft;

  // Spec §6 table:
  // 1. Pet: 160×140, depth 16 (44 800 bytes)
  TFT_eSprite sprPet(&tft);
  sprPet.setColorDepth(16);
  void* ptrPet = sprPet.createSprite(160, 140);
  TEST_ASSERT_NOT_NULL_MESSAGE(ptrPet, "Pet sprite allocation failed");

  // 2. Status: 158×140, depth 8 (22 120 bytes)
  TFT_eSprite sprStatus(&tft);
  sprStatus.setColorDepth(8);
  void* ptrStatus = sprStatus.createSprite(158, 140);
  TEST_ASSERT_NOT_NULL_MESSAGE(ptrStatus, "Status sprite allocation failed");

  // 3. Message box: 320×52, depth 8 (16 640 bytes)
  TFT_eSprite sprMsg(&tft);
  sprMsg.setColorDepth(8);
  void* ptrMsg = sprMsg.createSprite(320, 52);
  TEST_ASSERT_NOT_NULL_MESSAGE(ptrMsg, "Message box sprite allocation failed");

  // 4. Header: 320×24, depth 16 (15 360 bytes)
  TFT_eSprite sprHeader(&tft);
  sprHeader.setColorDepth(16);
  void* ptrHeader = sprHeader.createSprite(320, 24);
  TEST_ASSERT_NOT_NULL_MESSAGE(ptrHeader, "Header sprite allocation failed");

  // 5. Footer: 320×14, depth 8 (4 480 bytes)
  TFT_eSprite sprFooter(&tft);
  sprFooter.setColorDepth(8);
  void* ptrFooter = sprFooter.createSprite(320, 14);
  TEST_ASSERT_NOT_NULL_MESSAGE(ptrFooter, "Footer sprite allocation failed");

#endif  // ARDUINO

  // Allocate 6.5 KB buffer for the 6 KB minute JSON string
  static char minute_line[7000];
  size_t len = generate_6k_minute_line(minute_line, sizeof(minute_line));
  char len_msg[64];
  snprintf(len_msg, sizeof(len_msg), "Generated minute line length: %u bytes", (unsigned)len);
  TEST_MESSAGE(len_msg);
  // Verify line is around 6 KB
  TEST_ASSERT_TRUE_MESSAGE(len >= 5500 && len <= 6800, "Generated minute line size not ~6 KB");

  // Reset file-scope Live and Minute objects
  // Source: §3.4, §13 T-2: Minute is large (~5.6 KB), do not put on stack
  feed::clear(s_live);
  feed::clear(s_minute);

  // Parse the 6 KB line with sprites alive in heap
  feed::Result res = feed::parseLine(minute_line, len, s_live, s_minute);

  // Spec §10 assertions:
  // Source: §10: Expect Kind::Minute
  TEST_ASSERT_TRUE(res.kind == feed::Kind::Minute);
  TEST_ASSERT_NULL(res.error);
  // Source: §10: arrays_full true
  TEST_ASSERT_TRUE(s_minute.arrays_full);
  // Source: §10: disk_count 4
  TEST_ASSERT_EQUAL_UINT8(4, s_minute.disk_count);

#ifdef ARDUINO
  // Source: §10: Report ESP.getFreeHeap() and ESP.getMaxAllocHeap() with TEST_MESSAGE
  char heap_msg[80];
  snprintf(heap_msg, sizeof(heap_msg), "T-MEM heap free=%u max=%u",
           (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
  TEST_MESSAGE(heap_msg);

#endif
#ifdef ARDUINO
  // Cleanup sprites
  sprPet.deleteSprite();
  sprStatus.deleteSprite();
  sprMsg.deleteSprite();
  sprHeader.deleteSprite();
  sprFooter.deleteSprite();
#endif
}

static int runAllTests() {
  UNITY_BEGIN();
  RUN_TEST(test_feed_clear_live);
  RUN_TEST(test_feed_clear_minute);
  RUN_TEST(test_feed_classify_empty);
  RUN_TEST(test_feed_classify_embedded_nul);
  RUN_TEST(test_feed_classify_not_json);
  RUN_TEST(test_feed_classify_bad_json_syntax);
  RUN_TEST(test_feed_classify_bad_json_trailing_chars);
  RUN_TEST(test_feed_classify_no_kind);
  RUN_TEST(test_feed_classify_ignored_kind);
  RUN_TEST(test_feed_preservation_on_non_match);
  RUN_TEST(test_feed_live_valid_complete);
  RUN_TEST(test_feed_live_nulls_scenario);
  RUN_TEST(test_feed_live_v_handling);
  RUN_TEST(test_feed_field_conversions);
  RUN_TEST(test_feed_string_truncation_utf8);
  RUN_TEST(test_feed_live_fans_rules);
  RUN_TEST(test_feed_minute_valid_and_arrays_full);
  RUN_TEST(test_feed_minute_arrays_full_false);
  RUN_TEST(test_feed_minute_bad_element_counts_toward_length);
  RUN_TEST(test_feed_minute_missing_slot_and_61_elements);
  RUN_TEST(test_feed_minute_disks_limits);
  RUN_TEST(test_feed_minute_disks_mixed_and_saturation);
  RUN_TEST(test_mem_sprite_allocation_and_parse);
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
