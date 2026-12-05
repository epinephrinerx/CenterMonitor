// test/test_controls_p2/test_main.cpp
// Test Author — เฟส 2 R-003, docs/specs/PHASE2.md §1 (§1.1 รูปแบบ, §1.2 แถบ, §1.3 นับถอยหลัง)
// Oracle ทุกค่าคำนวณมือจาก spec เท่านั้น (ไม่ได้อ่าน controls.cpp)
// ใช้ controls.h เฉพาะจับคู่ชื่อ/signature
#include <unity.h>
#include <stdio.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include "controls.h"

void setUp(void) {}
void tearDown(void) {}

// ============================ §1.1 ============================

static void test_style_constants(void) {
    TEST_ASSERT_EQUAL_UINT8(0, STYLE_GAUGE);
    TEST_ASSERT_EQUAL_UINT8(1, STYLE_BAR);
    TEST_ASSERT_EQUAL_UINT8(255, STYLE_KEEP);
    TEST_ASSERT_EQUAL_INT(7, BAR_ROWS_MAX);
}

static void test_styleFromField_present_false_ignores_value(void) {
    TEST_ASSERT_EQUAL_UINT8(STYLE_KEEP, styleFromField(false, nullptr));
    TEST_ASSERT_EQUAL_UINT8(STYLE_KEEP, styleFromField(false, "bar"));
    TEST_ASSERT_EQUAL_UINT8(STYLE_KEEP, styleFromField(false, "gauge"));
    TEST_ASSERT_EQUAL_UINT8(STYLE_KEEP, styleFromField(false, "x"));
    TEST_ASSERT_EQUAL_UINT8(STYLE_KEEP, styleFromField(false, ""));
}

static void test_styleFromField_present_nullptr_is_gauge(void) {
    TEST_ASSERT_EQUAL_UINT8(STYLE_GAUGE, styleFromField(true, nullptr));
}

static void test_styleFromField_exact_values(void) {
    TEST_ASSERT_EQUAL_UINT8(STYLE_GAUGE, styleFromField(true, "gauge"));
    TEST_ASSERT_EQUAL_UINT8(STYLE_BAR, styleFromField(true, "bar"));
}

static void test_styleFromField_other_strings_are_gauge(void) {
    const char* others[] = {"", "Bar", "BAR", "bar ", " bar", "x", "bars", "ba", "Gauge", "1", "bar\n"};
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); ++i) {
        char msg[40];
        snprintf(msg, sizeof msg, "value index %u", (unsigned)i);
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(STYLE_GAUGE, styleFromField(true, others[i]), msg);
    }
}

static void test_sanitizeStyle_all_bytes(void) {
    TEST_ASSERT_EQUAL_UINT8(0, sanitizeStyle(0));
    TEST_ASSERT_EQUAL_UINT8(1, sanitizeStyle(1));
    TEST_ASSERT_EQUAL_UINT8(STYLE_GAUGE, sanitizeStyle(2));
    TEST_ASSERT_EQUAL_UINT8(STYLE_GAUGE, sanitizeStyle(254));
    TEST_ASSERT_EQUAL_UINT8(STYLE_GAUGE, sanitizeStyle(255));
    for (int v = 2; v <= 255; ++v) {
        TEST_ASSERT_EQUAL_UINT8(STYLE_GAUGE, sanitizeStyle((uint8_t)v));
    }
}

// ============================ §1.2 barRows ============================

static void expectRows(int n, int bodyH, int rows, int rowH, bool cd, bool tb, bool single) {
    BarRows b = barRows(n, bodyH);
    char msg[64];
    snprintf(msg, sizeof msg, "n=%d bodyH=%d", n, bodyH);
    TEST_ASSERT_EQUAL_INT_MESSAGE(rows, b.rows, msg);
    TEST_ASSERT_EQUAL_INT_MESSAGE(rowH, b.rowH, msg);
    TEST_ASSERT_EQUAL_INT_MESSAGE(cd ? 1 : 0, b.showCountdown ? 1 : 0, msg);
    TEST_ASSERT_EQUAL_INT_MESSAGE(tb ? 1 : 0, b.showTimeBar ? 1 : 0, msg);
    TEST_ASSERT_EQUAL_INT_MESSAGE(single ? 1 : 0, b.singleLine ? 1 : 0, msg);
}

static void test_barRows_degenerate(void) {
    expectRows(0, 210, 0, 0, false, false, false);
    expectRows(-1, 210, 0, 0, false, false, false);
    expectRows(-100, 210, 0, 0, false, false, false);
    expectRows(3, 0, 0, 0, false, false, false);
    expectRows(3, -1, 0, 0, false, false, false);
    expectRows(3, -210, 0, 0, false, false, false);
    expectRows(0, 0, 0, 0, false, false, false);
}

static void test_barRows_body210_table(void) {
    //                n  bodyH rows rowH cd     tb     single
    expectRows(1, 210, 1, 80, true,  true,  false);
    expectRows(2, 210, 2, 80, true,  true,  false);
    expectRows(3, 210, 3, 70, true,  true,  false);
    expectRows(4, 210, 4, 52, false, false, false);
    expectRows(5, 210, 5, 42, false, false, true);
    expectRows(6, 210, 6, 35, false, false, true);
    expectRows(7, 210, 7, 30, false, false, true);
    expectRows(8, 210, 7, 30, false, false, true);
    expectRows(9, 210, 7, 30, false, false, true);
    expectRows(1000, 210, 7, 30, false, false, true);
}

static void test_barRows_threshold_edges(void) {
    // n=1 → rowH = bodyH (ไม่เกิน 80)
    expectRows(1, 47, 1, 47, false, false, true);   // < 48 บรรทัดเดียว
    expectRows(1, 48, 1, 48, false, false, false);  // 48 ไม่ใช่บรรทัดเดียว
    expectRows(1, 64, 1, 64, false, false, false);  // < 65 ไม่มี countdown
    expectRows(1, 65, 1, 65, true,  false, false);  // 65 มี countdown
    expectRows(1, 69, 1, 69, true,  false, false);  // < 70 ไม่มี time bar
    expectRows(1, 70, 1, 70, true,  true,  false);  // 70 มี time bar
}

static void test_barRows_cap_at_80(void) {
    expectRows(1, 79, 1, 79, true, true, false);
    expectRows(1, 80, 1, 80, true, true, false);
    expectRows(1, 81, 1, 80, true, true, false);
    expectRows(1, 1000, 1, 80, true, true, false);
    expectRows(2, 160, 2, 80, true, true, false);
    expectRows(2, 161, 2, 80, true, true, false);  // 161/2=80
    expectRows(2, 200, 2, 80, true, true, false);  // 100 → 80
}

static void test_barRows_floor_division_and_row_cap(void) {
    expectRows(3, 209, 3, 69, true, false, false);   // 209/3=69 ปัดลง
    expectRows(3, 211, 3, 70, true, true, false);    // 211/3=70
    expectRows(7, 6, 7, 0, false, false, true);      // 6/7=0
    expectRows(7, 210, 7, 30, false, false, true);
    expectRows(8, 210, 7, 30, false, false, true);   // rows ถูกจำกัด 7 แล้วหารด้วย 7 (ไม่ใช่ 8)
    expectRows(8, 70, 7, 10, false, false, true);    // 70/7=10; ถ้าหารด้วย n=8 จะได้ 8
}

// ============================ §1.2 barFillWidth ============================

static void test_barFillWidth_zero_cases(void) {
    TEST_ASSERT_EQUAL_INT(0, barFillWidth(200, false, 50.0f, 0));
    TEST_ASSERT_EQUAL_INT(0, barFillWidth(200, false, 100.0f, 10));
    TEST_ASSERT_EQUAL_INT(0, barFillWidth(0, true, 50.0f, 0));
    TEST_ASSERT_EQUAL_INT(0, barFillWidth(0, true, 50.0f, 10));
    TEST_ASSERT_EQUAL_INT(0, barFillWidth(-5, true, 50.0f, 10));
    TEST_ASSERT_EQUAL_INT(0, barFillWidth(-5, true, 100.0f, 0));
}

static void test_barFillWidth_negative_pct_clamped_to_zero(void) {
    TEST_ASSERT_EQUAL_INT(0, barFillWidth(200, true, -10.0f, 10));  // p=0 → minW ไม่ทำงาน
    TEST_ASSERT_EQUAL_INT(0, barFillWidth(200, true, -0.5f, 8));
    TEST_ASSERT_EQUAL_INT(0, barFillWidth(200, true, 0.0f, 10));
}

static void test_barFillWidth_pct_over_100_clamped(void) {
    TEST_ASSERT_EQUAL_INT(200, barFillWidth(200, true, 150.0f, 10));
    TEST_ASSERT_EQUAL_INT(200, barFillWidth(200, true, 100.0f, 10));
    TEST_ASSERT_EQUAL_INT(200, barFillWidth(200, true, 1000.0f, 0));
}

static void test_barFillWidth_rounding(void) {
    TEST_ASSERT_EQUAL_INT(100, barFillWidth(200, true, 50.0f, 0));
    TEST_ASSERT_EQUAL_INT(67, barFillWidth(200, true, 33.3f, 0));   // 66.6+.5 → 67
    TEST_ASSERT_EQUAL_INT(66, barFillWidth(200, true, 32.9f, 0));   // 65.8+.5 = 66.3 → 66
    TEST_ASSERT_EQUAL_INT(3, barFillWidth(10, true, 25.0f, 0));     // 2.5+.5 = 3.0 → 3 (ปัดขึ้นที่ .5)
    TEST_ASSERT_EQUAL_INT(51, barFillWidth(101, true, 50.0f, 0));   // 50.5+.5 = 51
    TEST_ASSERT_EQUAL_INT(2, barFillWidth(10, true, 24.0f, 0));     // 2.4+.5 = 2.9 → 2
    TEST_ASSERT_EQUAL_INT(0, barFillWidth(200, true, 0.2f, 0));     // 0.4+.5 = 0.9 → 0
    TEST_ASSERT_EQUAL_INT(1, barFillWidth(200, true, 0.3f, 0));     // 0.6+.5 = 1.1 → 1
}

static void test_barFillWidth_minW_only_when_positive(void) {
    TEST_ASSERT_EQUAL_INT(10, barFillWidth(200, true, 0.2f, 10));   // w=0 <10, p>0 → 10
    TEST_ASSERT_EQUAL_INT(8, barFillWidth(200, true, 0.01f, 8));
    TEST_ASSERT_EQUAL_INT(10, barFillWidth(200, true, 4.0f, 10));   // 8 → 10
    TEST_ASSERT_EQUAL_INT(10, barFillWidth(200, true, 5.0f, 10));   // 10 พอดี
    TEST_ASSERT_EQUAL_INT(12, barFillWidth(200, true, 6.0f, 10));   // 12 ≥ minW ไม่เปลี่ยน
    TEST_ASSERT_EQUAL_INT(100, barFillWidth(200, true, 50.0f, 10));
    TEST_ASSERT_EQUAL_INT(0, barFillWidth(200, true, 0.0f, 10));    // p=0 → 0
}

static void test_barFillWidth_never_exceeds_trackW(void) {
    TEST_ASSERT_EQUAL_INT(5, barFillWidth(5, true, 1.0f, 10));      // minW > trackW → trackW
    TEST_ASSERT_EQUAL_INT(5, barFillWidth(5, true, 100.0f, 10));
    TEST_ASSERT_EQUAL_INT(3, barFillWidth(3, true, 0.1f, 8));
    for (int t = 1; t <= 120; ++t) {
        for (int pi = -20; pi <= 140; pi += 7) {
            for (int mw = 0; mw <= 12; mw += 4) {
                int w = barFillWidth(t, true, (float)pi, mw);
                TEST_ASSERT_TRUE(w >= 0);
                TEST_ASSERT_TRUE(w <= t);
            }
        }
    }
}

// ============================ §1.3 countdownText ============================

static const char FILL = 'X';

static void clearBufs(char* a, char* b, size_t n) {
    memset(a, FILL, n);
    memset(b, FILL, n);
}

static void expectCd(uint32_t reset, uint32_t now, bool session, const char* unit, const char* compact) {
    char u[64], c[64];
    clearBufs(u, c, sizeof u);
    char msg[64];
    snprintf(msg, sizeof msg, "reset=%lu now=%lu session=%d", (unsigned long)reset, (unsigned long)now, (int)session);
    TEST_ASSERT_TRUE_MESSAGE(countdownText(reset, now, session, u, c, sizeof u), msg);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(unit, u, msg);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(compact, c, msg);
}

static void expectNoCd(uint32_t reset, uint32_t now, bool session) {
    char u[16], c[16];
    clearBufs(u, c, sizeof u);
    TEST_ASSERT_FALSE(countdownText(reset, now, session, u, c, sizeof u));
    for (size_t i = 0; i < sizeof u; ++i) {
        TEST_ASSERT_EQUAL_CHAR(FILL, u[i]);
        TEST_ASSERT_EQUAL_CHAR(FILL, c[i]);
    }
}

static void test_countdown_null_and_zero_n(void) {
    char u[16], c[16];
    TEST_ASSERT_FALSE(countdownText(2000, 1000, true, nullptr, c, sizeof c));
    TEST_ASSERT_FALSE(countdownText(2000, 1000, false, nullptr, c, sizeof c));
    TEST_ASSERT_FALSE(countdownText(2000, 1000, true, u, nullptr, sizeof u));
    TEST_ASSERT_FALSE(countdownText(2000, 1000, false, u, nullptr, sizeof u));
    TEST_ASSERT_FALSE(countdownText(2000, 1000, true, nullptr, nullptr, 16));
    clearBufs(u, c, sizeof u);
    TEST_ASSERT_FALSE(countdownText(2000, 1000, true, u, c, 0));
    TEST_ASSERT_FALSE(countdownText(2000, 1000, false, u, c, 0));
    for (size_t i = 0; i < sizeof u; ++i) {
        TEST_ASSERT_EQUAL_CHAR(FILL, u[i]);
        TEST_ASSERT_EQUAL_CHAR(FILL, c[i]);
    }
}

static void test_countdown_zero_reset_or_now(void) {
    expectNoCd(0, 1000, true);
    expectNoCd(0, 1000, false);
    expectNoCd(2000, 0, true);
    expectNoCd(2000, 0, false);
    expectNoCd(0, 0, true);
    expectNoCd(0, 0, false);
}

static void test_countdown_session(void) {
    expectCd(1000 + 3725, 1000, true, "1h 02m 05s", "1h 02m 05s");
    expectCd(1000 + 59, 1000, true, "0h 00m 59s", "0h 00m 59s");
    expectCd(1000 + 60, 1000, true, "0h 01m 00s", "0h 01m 00s");
    expectCd(1000 + 3600, 1000, true, "1h 00m 00s", "1h 00m 00s");
    expectCd(1000 + 100u * 3600u, 1000, true, "100h 00m 00s", "100h 00m 00s");  // ไม่ทบเป็นวัน
    expectCd(1000 + 18000u, 1000, true, "5h 00m 00s", "5h 00m 00s");
    expectCd(1000 + 86399u, 1000, true, "23h 59m 59s", "23h 59m 59s");
    expectCd(1000 + 90061u, 1000, true, "25h 01m 01s", "25h 01m 01s");
}

static void test_countdown_session_past_or_equal_reset(void) {
    expectCd(500, 1000, true, "0h 00m 00s", "0h 00m 00s");
    expectCd(1000, 1000, true, "0h 00m 00s", "0h 00m 00s");
    expectCd(1, 4000000000u, true, "0h 00m 00s", "0h 00m 00s");
}

static void test_countdown_nonsession_reset_now(void) {
    expectCd(500, 1000, false, "reset now", "now");
    expectCd(1000, 1000, false, "reset now", "now");
    expectCd(1, 4000000000u, false, "reset now", "now");
}

static void test_countdown_nonsession_days(void) {
    expectCd(1000 + 183845u, 1000, false, "2d 03h 04m", "2d 03:04");   // 2d 3h 4m 5s
    expectCd(1000 + 86400u, 1000, false, "1d 00h 00m", "1d 00:00");
    expectCd(1000 + 86459u, 1000, false, "1d 00h 00m", "1d 00:00");    // วินาทีไม่แสดง
    expectCd(1000 + 86400u + 3600u + 60u, 1000, false, "1d 01h 01m", "1d 01:01");
    expectCd(1000 + 10u * 86400u + 23u * 3600u + 59u * 60u, 1000, false, "10d 23h 59m", "10d 23:59");
}

static void test_countdown_nonsession_hours(void) {
    expectCd(1000 + 11045u, 1000, false, "3h 04m 05s", "3:04:05");     // 3h 4m 5s
    expectCd(1000 + 3600u, 1000, false, "1h 00m 00s", "1:00:00");
    expectCd(1000 + 86399u, 1000, false, "23h 59m 59s", "23:59:59");
    expectCd(1000 + 36000u, 1000, false, "10h 00m 00s", "10:00:00");
}

static void test_countdown_nonsession_minutes(void) {
    expectCd(1000 + 245u, 1000, false, "4m 05s", "4:05");
    expectCd(1000 + 59u, 1000, false, "0m 59s", "0:59");
    expectCd(1000 + 1u, 1000, false, "0m 01s", "0:01");
    expectCd(1000 + 60u, 1000, false, "1m 00s", "1:00");
    expectCd(1000 + 3599u, 1000, false, "59m 59s", "59:59");
}

static void test_countdown_truncation(void) {
    char u[16], c[16];
    // session "1h 02m 05s" (10 ตัวอักษร) ตัดเหลือ n-1
    memset(u, FILL, sizeof u); memset(c, FILL, sizeof c);
    TEST_ASSERT_TRUE(countdownText(1000 + 3725, 1000, true, u, c, 5));
    TEST_ASSERT_EQUAL_STRING("1h 0", u);
    TEST_ASSERT_EQUAL_STRING("1h 0", c);
    TEST_ASSERT_EQUAL_CHAR(FILL, u[5]);  // ไม่เขียนเกิน n
    TEST_ASSERT_EQUAL_CHAR(FILL, c[5]);

    memset(u, FILL, sizeof u); memset(c, FILL, sizeof c);
    TEST_ASSERT_TRUE(countdownText(1000 + 3725, 1000, true, u, c, 1));
    TEST_ASSERT_EQUAL_STRING("", u);
    TEST_ASSERT_EQUAL_STRING("", c);
    TEST_ASSERT_EQUAL_CHAR(FILL, u[1]);

    memset(u, FILL, sizeof u); memset(c, FILL, sizeof c);
    TEST_ASSERT_TRUE(countdownText(500, 1000, false, u, c, 6));
    TEST_ASSERT_EQUAL_STRING("reset", u);   // "reset now" ตัดเหลือ 5
    TEST_ASSERT_EQUAL_STRING("now", c);     // พอดี ไม่ตัด
    memset(u, FILL, sizeof u); memset(c, FILL, sizeof c);
    TEST_ASSERT_TRUE(countdownText(500, 1000, false, u, c, 3));
    TEST_ASSERT_EQUAL_STRING("re", u);
    TEST_ASSERT_EQUAL_STRING("no", c);

    memset(u, FILL, sizeof u); memset(c, FILL, sizeof c);
    TEST_ASSERT_TRUE(countdownText(1000 + 183845u, 1000, false, u, c, 8));
    TEST_ASSERT_EQUAL_STRING("2d 03h ", u);  // "2d 03h 04m" → 7 ตัว
    TEST_ASSERT_EQUAL_STRING("2d 03:0", c);  // "2d 03:04" → 7 ตัว

    // บัฟเฟอร์พอดี (n = len+1) ไม่ตัด
    memset(u, FILL, sizeof u); memset(c, FILL, sizeof c);
    TEST_ASSERT_TRUE(countdownText(1000 + 3725, 1000, true, u, c, 11));
    TEST_ASSERT_EQUAL_STRING("1h 02m 05s", u);
    TEST_ASSERT_EQUAL_STRING("1h 02m 05s", c);
}

static void expectUntouched(const char* b, size_t n) {
    for (size_t i = 0; i < n; ++i) TEST_ASSERT_EQUAL_CHAR(FILL, b[i]);
}

static void test_countdown_null_buffer_writes_nothing(void) {
    for (int s = 0; s < 2; ++s) {
        bool session = (s == 1);
        char buf[16];
        memset(buf, FILL, sizeof buf);
        TEST_ASSERT_FALSE(countdownText(2000, 1000, session, nullptr, buf, sizeof buf));
        expectUntouched(buf, sizeof buf);
        memset(buf, FILL, sizeof buf);
        TEST_ASSERT_FALSE(countdownText(2000, 1000, session, buf, nullptr, sizeof buf));
        expectUntouched(buf, sizeof buf);
        // n==0 และ reset/now==0 ก็ไม่เขียนอะไรทั้งสองบัฟเฟอร์
        char c[16];
        memset(buf, FILL, sizeof buf); memset(c, FILL, sizeof c);
        TEST_ASSERT_FALSE(countdownText(2000, 1000, session, buf, c, 0));
        expectUntouched(buf, sizeof buf); expectUntouched(c, sizeof c);
        TEST_ASSERT_FALSE(countdownText(0, 1000, session, buf, c, sizeof buf));
        TEST_ASSERT_FALSE(countdownText(2000, 0, session, buf, c, sizeof buf));
        expectUntouched(buf, sizeof buf); expectUntouched(c, sizeof c);
    }
}

static void expectTrunc(uint32_t reset, uint32_t now, bool session, size_t n,
                        const char* unitFull, const char* compactFull) {
    char u[40], c[40];
    memset(u, FILL, sizeof u); memset(c, FILL, sizeof c);
    TEST_ASSERT_TRUE(countdownText(reset, now, session, u, c, n));
    char eu[40], ec[40];
    snprintf(eu, sizeof eu, "%.*s", (int)(n - 1), unitFull);
    snprintf(ec, sizeof ec, "%.*s", (int)(n - 1), compactFull);
    TEST_ASSERT_EQUAL_STRING(eu, u);
    TEST_ASSERT_EQUAL_STRING(ec, c);
    TEST_ASSERT_EQUAL_CHAR(FILL, u[n]);  // guard byte
    TEST_ASSERT_EQUAL_CHAR(FILL, c[n]);
}

static void test_countdown_truncation_nonsession_branches(void) {
    // h>0: 3h 4m 5s
    expectTrunc(1000 + 11045u, 1000, false, 1, "3h 04m 05s", "3:04:05");
    expectTrunc(1000 + 11045u, 1000, false, 2, "3h 04m 05s", "3:04:05");
    expectTrunc(1000 + 11045u, 1000, false, 5, "3h 04m 05s", "3:04:05");
    expectTrunc(1000 + 11045u, 1000, false, 8, "3h 04m 05s", "3:04:05");
    expectTrunc(1000 + 11045u, 1000, false, 11, "3h 04m 05s", "3:04:05");
    // d>0
    expectTrunc(1000 + 183845u, 1000, false, 1, "2d 03h 04m", "2d 03:04");
    expectTrunc(1000 + 183845u, 1000, false, 4, "2d 03h 04m", "2d 03:04");
    // < 1 ชั่วโมง: 4m 5s
    expectTrunc(1000 + 245u, 1000, false, 1, "4m 05s", "4:05");
    expectTrunc(1000 + 245u, 1000, false, 3, "4m 05s", "4:05");
    expectTrunc(1000 + 245u, 1000, false, 4, "4m 05s", "4:05");
    expectTrunc(1000 + 245u, 1000, false, 7, "4m 05s", "4:05");
    // reset now
    expectTrunc(500, 1000, false, 1, "reset now", "now");
    expectTrunc(500, 1000, false, 4, "reset now", "now");
    // session
    expectTrunc(1000 + 3725u, 1000, true, 3, "1h 02m 05s", "1h 02m 05s");
}

static void test_countdown_large_reset_over_2_31(void) {
    // t = 2999999999 = 833333h 19m 59s = 34722d 05h 19m 59s
    expectCd(3000000000u, 1u, true, "833333h 19m 59s", "833333h 19m 59s");
    expectCd(3000000000u, 1u, false, "34722d 05h 19m", "34722d 05:19");
    // reset < now โดย now ใหญ่
    expectCd(1u, 3000000000u, true, "0h 00m 00s", "0h 00m 00s");
    expectCd(1u, 3000000000u, false, "reset now", "now");
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    UNITY_BEGIN();
    RUN_TEST(test_style_constants);
    RUN_TEST(test_styleFromField_present_false_ignores_value);
    RUN_TEST(test_styleFromField_present_nullptr_is_gauge);
    RUN_TEST(test_styleFromField_exact_values);
    RUN_TEST(test_styleFromField_other_strings_are_gauge);
    RUN_TEST(test_sanitizeStyle_all_bytes);
    RUN_TEST(test_barRows_degenerate);
    RUN_TEST(test_barRows_body210_table);
    RUN_TEST(test_barRows_threshold_edges);
    RUN_TEST(test_barRows_cap_at_80);
    RUN_TEST(test_barRows_floor_division_and_row_cap);
    RUN_TEST(test_barFillWidth_zero_cases);
    RUN_TEST(test_barFillWidth_negative_pct_clamped_to_zero);
    RUN_TEST(test_barFillWidth_pct_over_100_clamped);
    RUN_TEST(test_barFillWidth_rounding);
    RUN_TEST(test_barFillWidth_minW_only_when_positive);
    RUN_TEST(test_barFillWidth_never_exceeds_trackW);
    RUN_TEST(test_countdown_null_and_zero_n);
    RUN_TEST(test_countdown_zero_reset_or_now);
    RUN_TEST(test_countdown_session);
    RUN_TEST(test_countdown_session_past_or_equal_reset);
    RUN_TEST(test_countdown_nonsession_reset_now);
    RUN_TEST(test_countdown_nonsession_days);
    RUN_TEST(test_countdown_nonsession_hours);
    RUN_TEST(test_countdown_nonsession_minutes);
    RUN_TEST(test_countdown_truncation);
    RUN_TEST(test_countdown_null_buffer_writes_nothing);
    RUN_TEST(test_countdown_truncation_nonsession_branches);
    RUN_TEST(test_countdown_large_reset_over_2_31);
    return UNITY_END();
}
