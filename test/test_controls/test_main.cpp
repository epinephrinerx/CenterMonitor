// test/test_controls/test_main.cpp
// Test Author (opencode · qwen3.8-flash) — เฟส 1 R-001/R-002 (AI_WORKFLOW.md §5.6)
//
// Oracle ทุกค่าเขียนจาก docs/specs/PHASE1.md §1.1, §1.2, §1.3 เท่านั้น
// (ไม่ได้เปิดอ่าน src/controls.h, src/controls.cpp — เขียนขนานกับ Writing Owner)
// วิธีรัน (spec §5): pio test -e native  (ต้องมี [env:native] ใน platformio.ini
// และ gcc ใน PATH — ดู AGENTS/คำสั่งที่ Session หลักส่งมา)
//
// ค่าที่คำนวณมือจากสูตร §1.2 (g = BTN_GAP/2 = 3, s = BTN_HIT_SLACK = 10):
//   W = 320 : r = 320-6-36-6-28 = 244, t = 244-6-28 = 210, p = 210-6-28 = 176
//             → PAUSE 173–206 · THEME 207–240 · ROTATE 241–282
//   W = 240 : r = 240-6-36-6-28 = 164, t = 164-6-28 = 130, p = 130-6-28 = 96
//             → PAUSE 93–126 · THEME 127–160 · ROTATE 161–202
//   Phase 10 (PHASE10.md §5.2, §11 ข้อ 18): ช่องที่ 4 wifiBtnX = p - 6 - 28
//             W = 320 : 142 → WIFI 132–172 · W = 240 : 62 → WIFI 52–92
//             ขอบซ้ายของ PAUSE ย้ายจาก p - s เป็น p - g
//   ขอบ y:  y < 0 หรือ y > HEADER_H + BTN_HIT_BELOW = 29 → HIT_NONE ทุกปุ่ม (y 0–29 เท่านั้น)

#include <unity.h>
#include <stdio.h>
#include <stdint.h>

#include "controls.h"

void setUp(void) {}
void tearDown(void) {}

// ---------------------------------------------------------------------------
// ค่าคงที่ §1.1–§1.3 (spec ระบุตัวเลขไว้ชัด: BODY_Y = HEADER_H+2 = 30,
// BTN_Y = (28-22)/2 = 3, ขอบล่างเขตกด = 29, PAGE_ROTATE_MS = 10000)
// ---------------------------------------------------------------------------

static void test_constants_match_spec(void) {
    TEST_ASSERT_EQUAL_UINT8(3, ROTATION_LANDSCAPE_DEFAULT);  // §1.1 MADCTL 0xE8 เดิม
    TEST_ASSERT_EQUAL_INT(28, HEADER_H);                     // §1.2
    TEST_ASSERT_EQUAL_INT(36, CLOCK_W);                      // §1.2
    TEST_ASSERT_EQUAL_INT(28, BTN_W);                        // §1.2
    TEST_ASSERT_EQUAL_INT(22, BTN_H);                        // §1.2 (ตรวจตรง ๆ — BTN_H=21 ยังให้ BTN_Y=3)
    TEST_ASSERT_EQUAL_INT(6, BTN_GAP);                       // §1.2
    TEST_ASSERT_EQUAL_INT(10, BTN_HIT_SLACK);                // §1.2 s
    TEST_ASSERT_EQUAL_INT(30, BODY_Y);                       // §1.2 HEADER_H + 2
    TEST_ASSERT_EQUAL_INT(3, BTN_Y);                         // §1.2 (HEADER_H - BTN_H) / 2
    TEST_ASSERT_EQUAL_INT(1, BTN_HIT_BELOW);                 // §1.2 กดเลยขอบล่างได้ถึง y 29
    TEST_ASSERT_EQUAL_UINT32(10000u, PAGE_ROTATE_MS);        // §1.3
    // §1.2: enum HeaderHit : uint8_t → ขนาดต้องเป็น 1 byte พอดี
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, (int)sizeof(HeaderHit), "sizeof(HeaderHit) == 1 (spec §1.2)");
}

// ---------------------------------------------------------------------------
// §1.1 landscapeRotation — ตาราง: 1→1 · 3→3 · 0,2,4–255 → 3
// ---------------------------------------------------------------------------

static void test_landscapeRotation_table_rows(void) {
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(1, landscapeRotation(1), "row: 1 -> 1");
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(3, landscapeRotation(3), "row: 3 -> 3");
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(3, landscapeRotation(0), "row: 0 -> 3");
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(3, landscapeRotation(2), "row: 2 -> 3");
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(3, landscapeRotation(4), "row: 4 -> 3 (เริ่มค่าอื่น)");
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(3, landscapeRotation(128), "row: 128 -> 3");
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(3, landscapeRotation(255), "row: 255 -> 3 (สุดขอบ)");
}

static void test_landscapeRotation_all_bytes(void) {
    // ครบ "ค่าอื่นทุกค่า (4–255)" — ไล่ uint8_t ทั้ง 256 ค่า
    for (int v = 0; v <= 255; ++v) {
        uint8_t want = (v == 1) ? 1 : 3;  // §1.1 มี 1 เท่านั้นที่ให้ 1; ที่เหลือทั้งหมดให้ 3
        char msg[48];
        snprintf(msg, sizeof(msg), "landscapeRotation(%d)", v);
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(want, landscapeRotation((uint8_t)v), msg);
    }
}

// ---------------------------------------------------------------------------
// §1.1 flipRotation — ตาราง: 1→3 · 3→1 · ค่าอื่น → flipRotation(landscapeRotation(x)) = 1
// (landscapeRotation ของค่าอื่น = 3 → flipRotation(3) = 1)
// ---------------------------------------------------------------------------

static void test_flipRotation_table_rows(void) {
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(3, flipRotation(1), "row: 1 -> 3");
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(1, flipRotation(3), "row: 3 -> 1");
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(1, flipRotation(0), "row: other -> 1");
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(1, flipRotation(2), "row: other -> 1");
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(1, flipRotation(4), "row: other -> 1 (เริ่มค่าอื่น)");
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(1, flipRotation(255), "row: other -> 1 (สุดขอบ)");
}

static void test_flipRotation_all_bytes(void) {
    for (int v = 0; v <= 255; ++v) {
        uint8_t want = (v == 1) ? 3 : 1;  // §1.1: 1→3 · ที่เหลือ (รวม 3) → 1
        char msg[40];
        snprintf(msg, sizeof(msg), "flipRotation(%d)", v);
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(want, flipRotation((uint8_t)v), msg);
    }
}

// ---------------------------------------------------------------------------
// §1.2 พิกัดปุ่มจากสูตร (W=320 ตรงตามค่าที่ spec เขียน · W=240 คำนวณจากสูตร)
// ---------------------------------------------------------------------------

static void test_button_x_at_W320(void) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(244, rotateBtnX(320), "r = 320-6-36-6-28 (spec §1.2)");
    TEST_ASSERT_EQUAL_INT_MESSAGE(210, themeBtnX(320), "t = 244-6-28 (spec §1.2)");
    TEST_ASSERT_EQUAL_INT_MESSAGE(176, pauseBtnX(320), "p = 210-6-28 (spec §1.2)");
}

static void test_button_x_at_W240(void) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(164, rotateBtnX(240), "r = 240-6-36-6-28");
    TEST_ASSERT_EQUAL_INT_MESSAGE(130, themeBtnX(240), "t = 164-6-28");
    TEST_ASSERT_EQUAL_INT_MESSAGE(96, pauseBtnX(240), "p = 130-6-28");
}

// ---------------------------------------------------------------------------
// §1.2 headerHit ที่ W = 320 (เขต: WIFI 132–172 · PAUSE 173–206 · THEME 207–240 ·
// ROTATE 241–282 · y 0–29 เท่านั้น)
// ---------------------------------------------------------------------------

// y ต่ำ/สูงเกินขอบ → HIT_NONE ทุกปุ่ม ; y 0 และ 29 = ขอบในยังกดได้
static void test_headerHit_y_bounds_at_W320(void) {
    const int xs[3] = {244, 210, 176};  // จุดกึ่งกลาง-ish ของ ROTATE/THEME/PAUSE
    const HeaderHit want[3] = {HIT_ROTATE, HIT_THEME, HIT_PAUSE};
    const char* names[3] = {"ROTATE", "THEME", "PAUSE"};
    for (int i = 0; i < 3; ++i) {
        char msg[64];
        snprintf(msg, sizeof(msg), "%s y=-1 -> NONE (y < 0)", names[i]);
        TEST_ASSERT_EQUAL_INT_MESSAGE(HIT_NONE, headerHit(xs[i], -1, 320), msg);
        snprintf(msg, sizeof(msg), "%s y=0 in (ขอบบน)", names[i]);
        TEST_ASSERT_EQUAL_INT_MESSAGE(want[i], headerHit(xs[i], 0, 320), msg);
        snprintf(msg, sizeof(msg), "%s y=29 in (= HEADER_H+BTN_HIT_BELOW)", names[i]);
        TEST_ASSERT_EQUAL_INT_MESSAGE(want[i], headerHit(xs[i], 29, 320), msg);
        snprintf(msg, sizeof(msg), "%s y=30 -> NONE (= BODY_Y เนื้อหา)", names[i]);
        TEST_ASSERT_EQUAL_INT_MESSAGE(HIT_NONE, headerHit(xs[i], 30, 320), msg);
        snprintf(msg, sizeof(msg), "%s y=38 -> NONE (เขตเดิมที่ spec ตัดออก)", names[i]);
        TEST_ASSERT_EQUAL_INT_MESSAGE(HIT_NONE, headerHit(xs[i], 38, 320), msg);
    }
}

// ขอบ x ของทุกปุ่ม: ค่าในขอบ + นอกขอบ 1 px ที่ y กลางแถว (y=10 ซึ่ง 0 <= 10 <= 29)
static void test_headerHit_x_boundaries_at_W320(void) {
    const int y = 10;
    // ROTATE 241–282
    TEST_ASSERT_EQUAL_INT(HIT_THEME, headerHit(240, y, 320));  // นอกขอบซ้าย 1 px → THEME
    TEST_ASSERT_EQUAL_INT(HIT_ROTATE, headerHit(241, y, 320)); // r - g
    TEST_ASSERT_EQUAL_INT(HIT_ROTATE, headerHit(282, y, 320)); // r + BTN_W + s
    TEST_ASSERT_EQUAL_INT(HIT_NONE, headerHit(283, y, 320));   // นอกขอบขวา 1 px
    // THEME 207–240
    TEST_ASSERT_EQUAL_INT(HIT_PAUSE, headerHit(206, y, 320));  // นอกขอบซ้าย 1 px → PAUSE
    TEST_ASSERT_EQUAL_INT(HIT_THEME, headerHit(207, y, 320));  // t - g
    TEST_ASSERT_EQUAL_INT(HIT_THEME, headerHit(240, y, 320));  // ขอบบน (x < r-g)
    TEST_ASSERT_EQUAL_INT(HIT_ROTATE, headerHit(241, y, 320)); // นอกขอบขวา 1 px → ROTATE
    // PAUSE 173–206
    TEST_ASSERT_EQUAL_INT(HIT_WIFI, headerHit(172, y, 320));   // นอกขอบซ้าย 1 px → WIFI
    TEST_ASSERT_EQUAL_INT(HIT_PAUSE, headerHit(173, y, 320));  // p - g
    TEST_ASSERT_EQUAL_INT(HIT_PAUSE, headerHit(206, y, 320));  // ขอบล่าง (x < t-g)
    TEST_ASSERT_EQUAL_INT(HIT_THEME, headerHit(207, y, 320));  // นอกขอบขวา 1 px → THEME
    // WIFI 132–172
    TEST_ASSERT_EQUAL_INT(HIT_NONE, headerHit(131, y, 320));
    TEST_ASSERT_EQUAL_INT(HIT_WIFI, headerHit(132, y, 320));
    // พื้นที่ว่างห่างปุ่ม (x 0–131 และเลย 282) → HIT_NONE
    TEST_ASSERT_EQUAL_INT(HIT_NONE, headerHit(0, y, 320));     // ขอบซ้ายจอ
    TEST_ASSERT_EQUAL_INT(HIT_NONE, headerHit(319, y, 320));   // ขอบขวาจอ (> 282)
}

// ปัดกวาด x ทั้งช่วง (รวมค่าติดลบและนอกจอ) เทียบเขต §1.2 — จับ mutation ที่
// ขยับขอบแบบไม่ตรงจุดที่ทดสอบไว้ได้
static void test_headerHit_x_sweep_at_W320(void) {
    const int y = 10;
    for (int x = -20; x <= 340; ++x) {
        HeaderHit want;
        if (x < 132) want = HIT_NONE;        // wifi - s = 142 - 10
        else if (x < 173) want = HIT_WIFI;   // x < p - g = 173
        else if (x <= 206) want = HIT_PAUSE; // x < t - g = 207
        else if (x <= 240) want = HIT_THEME; // x < r - g = 241
        else if (x <= 282) want = HIT_ROTATE; // x <= r + BTN_W + s
        else want = HIT_NONE;
        char msg[40];
        snprintf(msg, sizeof(msg), "headerHit(%d, 10, 320)", x);
        TEST_ASSERT_EQUAL_INT_MESSAGE(want, headerHit(x, y, 320), msg);
    }
}

// ---------------------------------------------------------------------------
// §1.2 headerHit ที่ W = 240 (คำนวณจากสูตร: r=164 t=130 p=96 →
// WIFI 52–92 · PAUSE 93–126 · THEME 127–160 · ROTATE 161–202 · ขอบ y เดิม)
// ---------------------------------------------------------------------------

static void test_headerHit_w240_boundaries(void) {
    const int y = 10;
    TEST_ASSERT_EQUAL_INT(HIT_NONE, headerHit(51, y, 240));   // wifi - s - 1 = 52 - 1
    TEST_ASSERT_EQUAL_INT(HIT_WIFI, headerHit(52, y, 240));   // wifi - s
    TEST_ASSERT_EQUAL_INT(HIT_WIFI, headerHit(92, y, 240));   // p - g - 1
    TEST_ASSERT_EQUAL_INT(HIT_PAUSE, headerHit(93, y, 240));  // p - g
    TEST_ASSERT_EQUAL_INT(HIT_PAUSE, headerHit(126, y, 240)); // t - g - 1
    TEST_ASSERT_EQUAL_INT(HIT_THEME, headerHit(127, y, 240)); // t - g
    TEST_ASSERT_EQUAL_INT(HIT_THEME, headerHit(160, y, 240)); // r - g - 1
    TEST_ASSERT_EQUAL_INT(HIT_ROTATE, headerHit(161, y, 240)); // r - g
    TEST_ASSERT_EQUAL_INT(HIT_ROTATE, headerHit(202, y, 240)); // r + BTN_W + s
    TEST_ASSERT_EQUAL_INT(HIT_NONE, headerHit(203, y, 240));  // นอกขอบขวา 1 px
    // ขอบ y ที่ W=240 (สูตรเขต y ไม่ขึ้นกับ W — §1.2)
    TEST_ASSERT_EQUAL_INT(HIT_NONE, headerHit(164, -1, 240));
    TEST_ASSERT_EQUAL_INT(HIT_ROTATE, headerHit(164, 0, 240));
    TEST_ASSERT_EQUAL_INT(HIT_ROTATE, headerHit(161, 29, 240)); // ขอบ ROTATE ล่าง/ใน (r - g) ที่ y=29
    TEST_ASSERT_EQUAL_INT(HIT_NONE, headerHit(96, 30, 240));
}

static void test_headerHit_x_sweep_at_W240(void) {
    const int y = 10;
    for (int x = -20; x <= 260; ++x) {
        HeaderHit want;
        if (x < 52) want = HIT_NONE;         // wifi - s = 62 - 10
        else if (x < 93) want = HIT_WIFI;    // x < p - g = 93
        else if (x <= 126) want = HIT_PAUSE; // x < t - g = 127
        else if (x <= 160) want = HIT_THEME; // x < r - g = 161
        else if (x <= 202) want = HIT_ROTATE; // x <= r + BTN_W + s
        else want = HIT_NONE;
        char msg[40];
        snprintf(msg, sizeof(msg), "headerHit(%d, 10, 240)", x);
        TEST_ASSERT_EQUAL_INT_MESSAGE(want, headerHit(x, y, 240), msg);
    }
}

// Inspector ขั้น B ข้อ 3: ขอบ x ของ PAUSE/THEME เคยตรวจที่ y=10 เท่านั้น
// → เพิ่มจุดมุม (ขอบซ้าย/ขวาของแต่ละปุ่ม + นอกขอบ 1 px) ที่ y=0 และ y=29
// ค่าเขต: W=320 → PAUSE 173–206 · THEME 207–240 (นอกขวา 241 → ROTATE)
//         W=240 → PAUSE 93–126 · THEME 127–160 (นอกขวา 161 → ROTATE)
//         นอกซ้ายของ PAUSE (172 / 92) → HIT_WIFI (PHASE10 §5.2)
static void test_headerHit_pause_theme_x_corners_at_y_edges(void) {
    struct Case { int w; int pauseL, pauseR, themeL, themeR, outerL, outerR; };
    const Case cases[2] = {
        {320, 173, 206, 207, 240, 172, 241},  // PHASE10 §5.2
        {240,  93, 126, 127, 160,  92, 161},  // คำนวณจากสูตร (p=96, t=130, r=164)
    };
    const int ys[2] = {0, 29};  // ขอบในของเขต y (HEADER_H + BTN_HIT_BELOW = 29)
    for (int c = 0; c < 2; ++c) {
        for (int i = 0; i < 2; ++i) {
            const int y = ys[i];
            const Case& k = cases[c];
            char msg[64];
            snprintf(msg, sizeof(msg), "W=%d PAUSE ขอบซ้าย x=%d y=%d", k.w, k.pauseL, y);
            TEST_ASSERT_EQUAL_INT_MESSAGE(HIT_PAUSE, headerHit(k.pauseL, y, k.w), msg);
            snprintf(msg, sizeof(msg), "W=%d PAUSE นอกซ้าย x=%d y=%d", k.w, k.outerL, y);
            TEST_ASSERT_EQUAL_INT_MESSAGE(HIT_WIFI, headerHit(k.outerL, y, k.w), msg);
            snprintf(msg, sizeof(msg), "W=%d PAUSE ขอบขวา x=%d y=%d", k.w, k.pauseR, y);
            TEST_ASSERT_EQUAL_INT_MESSAGE(HIT_PAUSE, headerHit(k.pauseR, y, k.w), msg);
            snprintf(msg, sizeof(msg), "W=%d THEME ขอบซ้าย x=%d y=%d", k.w, k.themeL, y);
            TEST_ASSERT_EQUAL_INT_MESSAGE(HIT_THEME, headerHit(k.themeL, y, k.w), msg);
            snprintf(msg, sizeof(msg), "W=%d THEME ขอบขวา x=%d y=%d", k.w, k.themeR, y);
            TEST_ASSERT_EQUAL_INT_MESSAGE(HIT_THEME, headerHit(k.themeR, y, k.w), msg);
            snprintf(msg, sizeof(msg), "W=%d THEME นอกขวา x=%d y=%d", k.w, k.outerR, y);
            TEST_ASSERT_EQUAL_INT_MESSAGE(HIT_ROTATE, headerHit(k.outerR, y, k.w), msg);
        }
    }
}

// ---------------------------------------------------------------------------
// PHASE10.md §5.2 ช่องปุ่มที่ 4 WiFi
// ---------------------------------------------------------------------------

static void test_wifiBtnX_values_and_formula(void) {
    TEST_ASSERT_EQUAL_INT(142, wifiBtnX(320));
    TEST_ASSERT_EQUAL_INT(62, wifiBtnX(240));
    for (int w = 200; w <= 480; w += 8) {
        TEST_ASSERT_EQUAL_INT(pauseBtnX(w) - BTN_GAP - BTN_W, wifiBtnX(w));
    }
}

// §5.2: HIT_WIFI ต่อท้าย enum ค่าเดิมไม่เปลี่ยน
static void test_headerHit_enum_values(void) {
    TEST_ASSERT_EQUAL_INT(0, HIT_NONE);
    TEST_ASSERT_EQUAL_INT(1, HIT_PAUSE);
    TEST_ASSERT_EQUAL_INT(2, HIT_THEME);
    TEST_ASSERT_EQUAL_INT(3, HIT_ROTATE);
    TEST_ASSERT_EQUAL_INT(4, HIT_WIFI);
    TEST_ASSERT_EQUAL_INT(1, (int)sizeof(HeaderHit));
}

static void test_headerHit_wifi_corners(void) {
    const struct { int w, l, r; } cases[2] = {{320, 132, 172}, {240, 52, 92}};
    for (const auto& k : cases) {
        const int ys[2] = {0, 29};
        for (int y : ys) {
            TEST_ASSERT_EQUAL_INT(HIT_NONE, headerHit(k.l - 1, y, k.w));
            TEST_ASSERT_EQUAL_INT(HIT_WIFI, headerHit(k.l, y, k.w));
            TEST_ASSERT_EQUAL_INT(HIT_WIFI, headerHit(k.r, y, k.w));
            TEST_ASSERT_EQUAL_INT(HIT_PAUSE, headerHit(k.r + 1, y, k.w));
        }
        const int outside[3] = {-1, 30, 38};
        for (int y : outside) {
            TEST_ASSERT_EQUAL_INT(HIT_NONE, headerHit(k.l, y, k.w));
            TEST_ASSERT_EQUAL_INT(HIT_NONE, headerHit(k.r, y, k.w));
        }
    }
}

// ---------------------------------------------------------------------------
// §1.3 shouldAutoTurn = !paused && pageCount > 1 && msSinceLastTurn >= 10000
// ---------------------------------------------------------------------------

static void test_shouldAutoTurn_truth_table(void) {
    // เงื่อนไข paused: paused=true เป็น false ทุกกรณีอื่น
    TEST_ASSERT_FALSE(shouldAutoTurn(true, 2, 0));
    TEST_ASSERT_FALSE(shouldAutoTurn(true, 2, 9999));
    TEST_ASSERT_FALSE(shouldAutoTurn(true, 2, 10000));  // ข้ามเวลาแล้วแต่ pause อยู่
    TEST_ASSERT_FALSE(shouldAutoTurn(true, 2, 10001));
    TEST_ASSERT_FALSE(shouldAutoTurn(true, 0, 10000));
    TEST_ASSERT_FALSE(shouldAutoTurn(true, 99, 4294967295u));

    // เงื่อนไข pageCount: ต้อง > 1
    TEST_ASSERT_FALSE(shouldAutoTurn(false, 0, 10000));   // ไม่มีหน้า
    TEST_ASSERT_FALSE(shouldAutoTurn(false, 1, 10000));   // หน้าเดียวไม่หมุน (R-002 เดิม)
    TEST_ASSERT_FALSE(shouldAutoTurn(false, 1, 9999));
    TEST_ASSERT_FALSE(shouldAutoTurn(false, -1, 10000));  // int ติดลบ → ไม่ > 1
    TEST_ASSERT_TRUE(shouldAutoTurn(false, 2, 10000));    // pageCount 2
    TEST_ASSERT_TRUE(shouldAutoTurn(false, 3, 10000));    // pageCount 2 ขึ้นไป (3)

    // ขอบเวลา 9999/10000 ms — เกณฑ์ >= PAGE_ROTATE_MS (ไม่ใช่ >)
    TEST_ASSERT_FALSE(shouldAutoTurn(false, 2, 0));
    TEST_ASSERT_FALSE(shouldAutoTurn(false, 2, 1));
    TEST_ASSERT_FALSE(shouldAutoTurn(false, 2, 9998));
    TEST_ASSERT_FALSE(shouldAutoTurn(false, 2, 9999));   // อีก 1 ms จะครบ
    TEST_ASSERT_TRUE(shouldAutoTurn(false, 2, 10000));   // ครบพอดี → true
    TEST_ASSERT_TRUE(shouldAutoTurn(false, 2, 10001));
    TEST_ASSERT_TRUE(shouldAutoTurn(false, 2, 600000));
    TEST_ASSERT_TRUE(shouldAutoTurn(false, 2, 4294967295u));  // uint32 ค่าสูงสุด
}

// ---------------------------------------------------------------------------
// §1.3 pageIndexFor — คืน index แรกที่ pageCats[i] == cat;
// ไม่พบ / pageCount <= 0 / pageCats == nullptr → 0
// ---------------------------------------------------------------------------

static void test_pageIndexFor_found(void) {
    const uint8_t cats[3] = {0, 1, 2};  // Category ตาม §2: 0 Session, 1 Weekly, 2 Other
    TEST_ASSERT_EQUAL_INT(0, pageIndexFor(cats, 3, 0));
    TEST_ASSERT_EQUAL_INT(1, pageIndexFor(cats, 3, 1));
    TEST_ASSERT_EQUAL_INT(2, pageIndexFor(cats, 3, 2));  // เจอที่ index สุดท้าย
}

static void test_pageIndexFor_not_found(void) {
    const uint8_t cats[2] = {0, 1};
    TEST_ASSERT_EQUAL_INT(0, pageIndexFor(cats, 2, 2));  // cat ไม่มีในหน้า → 0
    const uint8_t one[1] = {1};                          // หน้า Weekly อย่างเดียว
    TEST_ASSERT_EQUAL_INT(0, pageIndexFor(one, 1, 0));   // หา Session ไม่พบ → 0
    TEST_ASSERT_EQUAL_INT(0, pageIndexFor(one, 1, 1));   // พบที่ index 0 → 0 (ค่าเดียวกับ "ไม่พบ" ตาม spec)
    TEST_ASSERT_EQUAL_INT(0, pageIndexFor(one, 1, 2));   // cat 2 ไม่พบ → 0
}

static void test_pageIndexFor_duplicates_return_first(void) {
    const uint8_t cats[4] = {2, 1, 2, 0};
    TEST_ASSERT_EQUAL_INT(0, pageIndexFor(cats, 4, 2));  // ซ้ำ → index แรก
    TEST_ASSERT_EQUAL_INT(1, pageIndexFor(cats, 4, 1));
    TEST_ASSERT_EQUAL_INT(3, pageIndexFor(cats, 4, 0));
    // Inspector ขั้น B ข้อ 2: เคสบนได้ 0 ซึ่งตรงกับ fallback "ไม่พบ" → เพิ่มเคส
    // ที่ index แรกไม่ใช่ 0 (ตาม §1.3 คืน index แรกที่ตรงในช่วง 0 <= i < pageCount)
    const uint8_t dup2[4] = {0, 2, 2, 1};
    TEST_ASSERT_EQUAL_INT(1, pageIndexFor(dup2, 4, 2));  // เจอ 2 ครั้งแรก ที่ index 1 (ไม่ใช่ 0)
    TEST_ASSERT_EQUAL_INT(0, pageIndexFor(dup2, 4, 0));  // ตรงที่ index 0
    TEST_ASSERT_EQUAL_INT(3, pageIndexFor(dup2, 4, 1));  // ตรงที่ index 3
}

static void test_pageIndexFor_empty_or_null(void) {
    const uint8_t cats[2] = {1, 1};
    TEST_ASSERT_EQUAL_INT(0, pageIndexFor(cats, 0, 1));    // pageCount 0 → 0 แม้ค่าแรกจะตรง
    TEST_ASSERT_EQUAL_INT(0, pageIndexFor(cats, -1, 1));   // pageCount ติดลบ → 0
    TEST_ASSERT_EQUAL_INT(0, pageIndexFor(nullptr, 3, 1)); // pageCats nullptr → 0
    TEST_ASSERT_EQUAL_INT(0, pageIndexFor(nullptr, 0, 0));
}

static void test_pageIndexFor_scan_stops_at_pageCount(void) {
    // ความหมาย §1.3: ค้นเฉพาะ `0 <= i < pageCount` — Coding Owner ยืนยันแล้ว
    // (บันทึกเป็นข้อตกลงเพิ่มใน spec §1.3 รอบแก้เฟส 1 ตรงกับที่ Test Author ตีความ)
    const uint8_t cats[3] = {0, 1, 2};
    TEST_ASSERT_EQUAL_INT(0, pageIndexFor(cats, 2, 2));  // ตรงที่ index 2 แต่ pageCount=2 → ไม่พบ → 0
}

// ---------------------------------------------------------------------------

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    UNITY_BEGIN();
    // §1.1 ทิศจอ (R-001)
    RUN_TEST(test_constants_match_spec);
    RUN_TEST(test_landscapeRotation_table_rows);
    RUN_TEST(test_landscapeRotation_all_bytes);
    RUN_TEST(test_flipRotation_table_rows);
    RUN_TEST(test_flipRotation_all_bytes);
    // §1.2 ปุ่มแถบบน
    RUN_TEST(test_button_x_at_W320);
    RUN_TEST(test_button_x_at_W240);
    RUN_TEST(test_headerHit_y_bounds_at_W320);
    RUN_TEST(test_headerHit_x_boundaries_at_W320);
    RUN_TEST(test_headerHit_x_sweep_at_W320);
    RUN_TEST(test_headerHit_w240_boundaries);
    RUN_TEST(test_headerHit_x_sweep_at_W240);
    RUN_TEST(test_headerHit_pause_theme_x_corners_at_y_edges);
    // PHASE10 §5.2
    RUN_TEST(test_wifiBtnX_values_and_formula);
    RUN_TEST(test_headerHit_enum_values);
    RUN_TEST(test_headerHit_wifi_corners);
    // §1.3 เปลี่ยนหน้า (R-002)
    RUN_TEST(test_shouldAutoTurn_truth_table);
    RUN_TEST(test_pageIndexFor_found);
    RUN_TEST(test_pageIndexFor_not_found);
    RUN_TEST(test_pageIndexFor_duplicates_return_first);
    RUN_TEST(test_pageIndexFor_empty_or_null);
    RUN_TEST(test_pageIndexFor_scan_stops_at_pageCount);
    return UNITY_END();
}
