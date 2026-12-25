// test/test_controls/test_main.cpp
// Test Author (opencode · qwen3.8-flash) — เฟส 1 R-001/R-002 (AI_WORKFLOW.md §5.6)
//
// Oracle ทุกค่าเขียนจาก docs/specs/PHASE1.md §1.1, §1.2, §1.3 เท่านั้น
// (ไม่ได้เปิดอ่าน src/controls.h, src/controls.cpp — เขียนขนานกับ Writing Owner)
// วิธีรัน (spec §5): pio test -e native  (ต้องมี [env:native] ใน platformio.ini
// และ gcc ใน PATH — ดู AGENTS/คำสั่งที่ Session หลักส่งมา)
//
// Phase 12 (R-CM-019, R-CM-021): docs/specs/PHASE12.md §2.1, §2.2, §4.1, §8 และ §11 ข้อ 4, 6, 19
// แทนเทสต์ headerHit / homeHit / themeBtnX / pauseBtnX / wifiBtnX เดิม
// (ไม่ได้อ่านโค้ด Phase 12 ของ lib/aictl — เขียนขนานกับ Writing Owner)
//   g = BTN_GAP/2 = 3, s = BTN_HIT_SLACK = 10, BTN_STEP = 34
//   W = 320 : ปุ่มขวาสุด x = 244 · W = 240 : ปุ่มขวาสุด x = 164
//   ขอบ y: y < 0 หรือ y > 29 → None

#include <unity.h>
#include <limits.h>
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
// PHASE12 §2.1, §11.19 ค่าคงที่และชนิด
// ---------------------------------------------------------------------------

static void test_hdr_constants(void) {
    TEST_ASSERT_EQUAL_INT(1, (int)sizeof(HdrBtn));
    TEST_ASSERT_EQUAL_INT(34, BTN_STEP);
    TEST_ASSERT_EQUAL_INT(BTN_W + BTN_GAP, BTN_STEP);
    // ลำดับค่าใน enum = ลำดับซ้าย→ขวา
    TEST_ASSERT_EQUAL_INT(0, (int)HdrBtn::None);
    TEST_ASSERT_EQUAL_INT(1, (int)HdrBtn::Home);
    TEST_ASSERT_EQUAL_INT(2, (int)HdrBtn::Wifi);
    TEST_ASSERT_EQUAL_INT(3, (int)HdrBtn::Pause);
    TEST_ASSERT_EQUAL_INT(4, (int)HdrBtn::Theme);
    TEST_ASSERT_EQUAL_INT(5, (int)HdrBtn::Rotate);
    TEST_ASSERT_EQUAL_INT(244, rotateBtnX(320));
    TEST_ASSERT_EQUAL_INT(164, rotateBtnX(240));
}

// PHASE12 §4.1
static void test_footer_constants(void) {
    TEST_ASSERT_EQUAL_INT(14, FOOT_H);
    TEST_ASSERT_EQUAL_INT(226, footY(240));
    TEST_ASSERT_EQUAL_INT(306, footY(320));
}

// ---------------------------------------------------------------------------
// §2.2 + §11.6 รายการปุ่มของแต่ละหน้า
// พิกัดและช่วงกดเขียนมือ: [lo, hi] ของแต่ละปุ่ม
// ---------------------------------------------------------------------------

struct BtnExp { HdrBtn b; int x, lo, hi; };
struct PageExp {
    const char* name;
    const HdrBtn* list;
    int listN;
    int w;
    int n;
    BtnExp btn[5];
};

#define H HdrBtn::Home
#define W_ HdrBtn::Wifi
#define P HdrBtn::Pause
#define T HdrBtn::Theme
#define R HdrBtn::Rotate
static const PageExp PAGES[] = {
    {"Center320", HDR_CENTER, (int)HDR_CENTER_N, 320, 3,
     {{W_, 176, 166, 206}, {T, 210, 207, 240}, {R, 244, 241, 282}}},
    {"Sys320", HDR_SYS, (int)HDR_SYS_N, 320, 4,
     {{H, 142, 132, 172}, {W_, 176, 173, 206}, {T, 210, 207, 240}, {R, 244, 241, 282}}},
    {"Diag320", HDR_DIAG, (int)HDR_DIAG_N, 320, 3,
     {{H, 176, 166, 206}, {T, 210, 207, 240}, {R, 244, 241, 282}}},
    {"Ai320", HDR_AI, (int)HDR_AI_N, 320, 5,
     {{H, 108, 98, 138}, {W_, 142, 139, 172}, {P, 176, 173, 206}, {T, 210, 207, 240}, {R, 244, 241, 282}}},
    {"Wifi320", HDR_WIFI, (int)HDR_WIFI_N, 320, 2,
     {{H, 210, 200, 240}, {R, 244, 241, 282}}},
    {"Center240", HDR_CENTER, (int)HDR_CENTER_N, 240, 3,
     {{W_, 96, 86, 126}, {T, 130, 127, 160}, {R, 164, 161, 202}}},
    {"Sys240", HDR_SYS, (int)HDR_SYS_N, 240, 4,
     {{H, 62, 52, 92}, {W_, 96, 93, 126}, {T, 130, 127, 160}, {R, 164, 161, 202}}},
    {"Diag240", HDR_DIAG, (int)HDR_DIAG_N, 240, 3,
     {{H, 96, 86, 126}, {T, 130, 127, 160}, {R, 164, 161, 202}}},
    {"Ai240", HDR_AI, (int)HDR_AI_N, 240, 5,
     {{H, 28, 18, 58}, {W_, 62, 59, 92}, {P, 96, 93, 126}, {T, 130, 127, 160}, {R, 164, 161, 202}}},
    {"Wifi240", HDR_WIFI, (int)HDR_WIFI_N, 240, 2,
     {{H, 130, 120, 160}, {R, 164, 161, 202}}},
};
#undef H
#undef W_
#undef P
#undef T
#undef R

static void expectHdr(HdrBtn want, int x, int y, int w, const HdrBtn* list, int n, const char* name) {
    HdrBtn got = hdrHit(x, y, w, list, n);
    char msg[96];
    snprintf(msg, sizeof msg, "%s hdrHit(%d,%d,%d) want %d got %d", name, x, y, w, (int)want, (int)got);
    TEST_ASSERT_TRUE_MESSAGE(got == want, msg);
}

static void test_hdr_lists_contents_and_order(void) {
    for (const PageExp& pg : PAGES) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(pg.n, pg.listN, pg.name);
        for (int i = 0; i < pg.n; ++i) {
            TEST_ASSERT_TRUE_MESSAGE(pg.list[i] == pg.btn[i].b, pg.name);
        }
        TEST_ASSERT_TRUE_MESSAGE(hdrOrderValid(pg.list, pg.listN), pg.name);
    }
}

static void test_hdrBtnX_every_page(void) {
    for (const PageExp& pg : PAGES) {
        for (int i = 0; i < pg.n; ++i) {
            TEST_ASSERT_EQUAL_INT_MESSAGE(pg.btn[i].x, hdrBtnX(pg.w, pg.n, i), pg.name);
        }
    }
}

static void test_hdrHit_boundaries_every_page(void) {
    const int ys[] = {0, 12, 29};
    for (const PageExp& pg : PAGES) {
        for (int y : ys) {
            for (int i = 0; i < pg.n; ++i) {
                const BtnExp& k = pg.btn[i];
                const HdrBtn before = i == 0 ? HdrBtn::None : pg.btn[i - 1].b;
                const HdrBtn after = i == pg.n - 1 ? HdrBtn::None : pg.btn[i + 1].b;
                expectHdr(before, k.lo - 1, y, pg.w, pg.list, pg.listN, pg.name);
                expectHdr(k.b, k.lo, y, pg.w, pg.list, pg.listN, pg.name);
                expectHdr(k.b, k.lo + 1, y, pg.w, pg.list, pg.listN, pg.name);
                expectHdr(k.b, k.hi - 1, y, pg.w, pg.list, pg.listN, pg.name);
                expectHdr(k.b, k.hi, y, pg.w, pg.list, pg.listN, pg.name);
                expectHdr(after, k.hi + 1, y, pg.w, pg.list, pg.listN, pg.name);
            }
        }
    }
}

static void test_hdrHit_x_sweep_and_y_bounds_every_page(void) {
    const int ys[] = {-100, -1, 0, 29, 30, 38, 200};
    for (const PageExp& pg : PAGES) {
        for (int y : ys) {
            for (int x = -20; x <= pg.w + 20; ++x) {
                HdrBtn want = HdrBtn::None;
                if (y >= 0 && y <= 29) {
                    for (int i = 0; i < pg.n; ++i) {
                        if (x >= pg.btn[i].lo && x <= pg.btn[i].hi) want = pg.btn[i].b;
                    }
                }
                expectHdr(want, x, y, pg.w, pg.list, pg.listN, pg.name);
            }
        }
    }
}

// §11.19: x < 0 → None แม้ช่วงของปุ่มซ้ายสุดจะเลยขอบจอ
// W = 200, AI: x0 = 124 - 4*34 = -12 → ช่วง Home [-22, 18]
static void test_hdrHit_offscreen_x(void) {
    TEST_ASSERT_EQUAL_INT(-12, hdrBtnX(200, 5, 0));
    expectHdr(HdrBtn::None, -22, 10, 200, HDR_AI, (int)HDR_AI_N, "w200");
    expectHdr(HdrBtn::None, -1, 10, 200, HDR_AI, (int)HDR_AI_N, "w200");
    expectHdr(HdrBtn::Home, 0, 10, 200, HDR_AI, (int)HDR_AI_N, "w200");
    expectHdr(HdrBtn::None, 320, 10, 320, HDR_AI, (int)HDR_AI_N, "w320");
    expectHdr(HdrBtn::None, 240, 10, 240, HDR_AI, (int)HDR_AI_N, "w240");
}

// §2.1: n = 1 → ช่วงเดียว [x0 - s, x0 + BTN_W + s]
static void test_hdrHit_single_button(void) {
    const HdrBtn one[] = {HdrBtn::Theme};
    TEST_ASSERT_EQUAL_INT(244, hdrBtnX(320, 1, 0));
    TEST_ASSERT_EQUAL_INT(164, hdrBtnX(240, 1, 0));
    expectHdr(HdrBtn::None, 233, 10, 320, one, 1, "n1");
    expectHdr(HdrBtn::Theme, 234, 0, 320, one, 1, "n1");
    expectHdr(HdrBtn::Theme, 282, 29, 320, one, 1, "n1");
    expectHdr(HdrBtn::None, 283, 10, 320, one, 1, "n1");
    expectHdr(HdrBtn::None, 153, 10, 240, one, 1, "n1");
    expectHdr(HdrBtn::Theme, 154, 10, 240, one, 1, "n1");
    expectHdr(HdrBtn::Theme, 202, 10, 240, one, 1, "n1");
    expectHdr(HdrBtn::None, 203, 10, 240, one, 1, "n1");
}

static void test_hdrOrderValid_valid_lists(void) {
    const HdrBtn all[] = {HdrBtn::Home, HdrBtn::Wifi, HdrBtn::Pause, HdrBtn::Theme, HdrBtn::Rotate};
    TEST_ASSERT_TRUE(hdrOrderValid(all, 5));
    for (int i = 0; i < 5; ++i) TEST_ASSERT_TRUE(hdrOrderValid(&all[i], 1));
    const HdrBtn gap[] = {HdrBtn::Home, HdrBtn::Rotate};
    TEST_ASSERT_TRUE(hdrOrderValid(gap, 2));
    // ตรวจแค่ n ตัวแรก
    const HdrBtn tail[] = {HdrBtn::Home, HdrBtn::Home};
    TEST_ASSERT_TRUE(hdrOrderValid(tail, 1));
}

struct BadList { const char* name; HdrBtn v[3]; int n; };
static const BadList BAD[] = {
    {"duplicate", {HdrBtn::Home, HdrBtn::Home, HdrBtn::Rotate}, 3},
    {"duplicate tail", {HdrBtn::Theme, HdrBtn::Rotate, HdrBtn::Rotate}, 3},
    {"swapped", {HdrBtn::Wifi, HdrBtn::Home, HdrBtn::Rotate}, 3},
    {"swapped tail", {HdrBtn::Home, HdrBtn::Rotate, HdrBtn::Theme}, 3},
    {"None first", {HdrBtn::None, HdrBtn::Theme, HdrBtn::Rotate}, 3},
    {"None middle", {HdrBtn::Home, HdrBtn::None, HdrBtn::Rotate}, 3},
    {"None alone", {HdrBtn::None, HdrBtn::None, HdrBtn::None}, 1},
    {"enum 6", {HdrBtn::Theme, HdrBtn::Rotate, static_cast<HdrBtn>(6)}, 3},
    {"enum 255", {static_cast<HdrBtn>(255), HdrBtn::None, HdrBtn::None}, 1},
    {"n = 0", {HdrBtn::Home, HdrBtn::Theme, HdrBtn::Rotate}, 0},
    {"n = -1", {HdrBtn::Home, HdrBtn::Theme, HdrBtn::Rotate}, -1},
};

static void test_hdrOrderValid_invalid_lists(void) {
    for (const BadList& k : BAD) TEST_ASSERT_FALSE_MESSAGE(hdrOrderValid(k.v, k.n), k.name);
    TEST_ASSERT_FALSE(hdrOrderValid(nullptr, 3));
    TEST_ASSERT_FALSE(hdrOrderValid(nullptr, 0));
    TEST_ASSERT_FALSE(hdrOrderValid(nullptr, -1));
}

static void test_hdrHit_invalid_list_is_none(void) {
    for (const BadList& k : BAD) {
        for (int x = -10; x <= 330; ++x) expectHdr(HdrBtn::None, x, 10, 320, k.v, k.n, k.name);
    }
    for (int x = -10; x <= 330; ++x) {
        expectHdr(HdrBtn::None, x, 10, 320, nullptr, 3, "nullptr");
        expectHdr(HdrBtn::None, x, 10, 320, nullptr, 0, "nullptr n0");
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
// PHASE12 §12.1, §12.3, §12.4 ข้อ 28, 30 (R-CM-022): gauge ไม่เกิน 3 ต่อหน้า
// ---------------------------------------------------------------------------

static void test_gaugePageCount_table(void) {
    TEST_ASSERT_EQUAL_INT(3, GAUGES_PER_PAGE);
    const struct { int n, pages; } k[] = {{-1, 1}, {0, 1}, {1, 1}, {2, 1}, {3, 1}, {4, 2},
                                          {5, 2},  {6, 2}, {7, 3}, {12, 4}};
    for (const auto& c : k) {
        char msg[24];
        snprintf(msg, sizeof msg, "n=%d", c.n);
        TEST_ASSERT_EQUAL_INT_MESSAGE(c.pages, gaugePageCount(c.n), msg);
    }
}

// ข้อ 28: 1 + (n - 1) / 3 ไม่ล้นแม้ n ใหญ่สุด
static void test_gaugePageCount_extremes(void) {
    TEST_ASSERT_EQUAL_INT(1 + (INT_MAX - 1) / 3, gaugePageCount(INT_MAX));
    TEST_ASSERT_EQUAL_INT(1, gaugePageCount(INT_MIN));
}

static void expectSlice(int n, int part, int start, int len) {
    int s = -777, l = -888;
    gaugePageSlice(n, part, s, l);
    char msg[40];
    snprintf(msg, sizeof msg, "n=%d part=%d", n, part);
    TEST_ASSERT_EQUAL_INT_MESSAGE(start, s, msg);
    TEST_ASSERT_EQUAL_INT_MESSAGE(len, l, msg);
}

static void test_gaugePageSlice_exact_n1_to_7(void) {
    expectSlice(1, 0, 0, 1);
    expectSlice(2, 0, 0, 2);
    expectSlice(3, 0, 0, 3);
    expectSlice(4, 0, 0, 2); expectSlice(4, 1, 2, 2);
    expectSlice(5, 0, 0, 3); expectSlice(5, 1, 3, 2);
    expectSlice(6, 0, 0, 3); expectSlice(6, 1, 3, 3);
    expectSlice(7, 0, 0, 3); expectSlice(7, 1, 3, 2); expectSlice(7, 2, 5, 2);
}

static void test_gaugePageSlice_invariants_to_12(void) {
    for (int n = 1; n <= 12; ++n) {
        const int parts = gaugePageCount(n);
        int next = 0, minLen = 99, maxLen = 0, prevLen = 99;
        for (int part = 0; part < parts; ++part) {
            int s = -777, l = -888;
            gaugePageSlice(n, part, s, l);
            char msg[40];
            snprintf(msg, sizeof msg, "n=%d part=%d", n, part);
            TEST_ASSERT_EQUAL_INT_MESSAGE(next, s, msg);                 // ต่อกันครบ ไม่ซ้อน
            TEST_ASSERT_TRUE_MESSAGE(l >= 1 && l <= 3, msg);
            TEST_ASSERT_TRUE_MESSAGE(l <= prevLen, msg);                 // ส่วนยาวกว่าอยู่ก่อน
            prevLen = l;
            minLen = l < minLen ? l : minLen;
            maxLen = l > maxLen ? l : maxLen;
            next += l;
        }
        TEST_ASSERT_EQUAL_INT(n, next);
        TEST_ASSERT_TRUE(maxLen - minLen <= 1);
    }
}

static void test_gaugePageSlice_invalid_zeroes_outputs(void) {
    const int ns[] = {0, -1};
    for (int n : ns) {
        expectSlice(n, 0, 0, 0);
        expectSlice(n, 1, 0, 0);
        expectSlice(n, -1, 0, 0);
    }
    for (int n = 1; n <= 12; ++n) {
        const int parts = gaugePageCount(n);
        expectSlice(n, -1, 0, 0);
        expectSlice(n, parts, 0, 0);
        expectSlice(n, parts + 1, 0, 0);
    }
}

// ข้อ 30: หน้า = (หมวด, ส่วน) — หมวด 0 มี 2 ส่วน, หมวด 1 มี 3 ส่วน, หมวด 2 มี 1 ส่วน
static const uint8_t KEEP_CATS[]  = {0, 0, 1, 1, 1, 2};
static const uint8_t KEEP_PARTS[] = {0, 1, 0, 1, 2, 0};

static int keep(uint8_t prevCat, uint8_t prevPart, uint8_t selCat) {
    return pageKeep(KEEP_CATS, KEEP_PARTS, 6, prevCat, prevPart, selCat);
}

static void test_pageKeep_keeps_same_cat_and_part(void) {
    for (int i = 0; i < 6; ++i) {
        TEST_ASSERT_EQUAL_INT(i, keep(KEEP_CATS[i], KEEP_PARTS[i], KEEP_CATS[i]));
    }
}

static void test_pageKeep_other_selCat_goes_to_first_part(void) {
    TEST_ASSERT_EQUAL_INT(2, keep(0, 1, 1));  // prevCat != selCat
    TEST_ASSERT_EQUAL_INT(0, keep(1, 2, 0));
    TEST_ASSERT_EQUAL_INT(5, keep(1, 1, 2));
    TEST_ASSERT_EQUAL_INT(2, keep(2, 0, 1));
}

static void test_pageKeep_part_gone_goes_to_first_part(void) {
    TEST_ASSERT_EQUAL_INT(0, keep(0, 2, 0));    // หมวด 0 เหลือแค่ 2 ส่วน
    TEST_ASSERT_EQUAL_INT(2, keep(1, 3, 1));
    TEST_ASSERT_EQUAL_INT(5, keep(2, 1, 2));
    TEST_ASSERT_EQUAL_INT(2, keep(1, 255, 1));
}

static void test_pageKeep_selCat_absent(void) {
    TEST_ASSERT_EQUAL_INT(pageIndexFor(KEEP_CATS, 6, 3), keep(3, 0, 3));
    TEST_ASSERT_EQUAL_INT(0, keep(3, 0, 3));
    TEST_ASSERT_EQUAL_INT(0, keep(1, 1, 3));
}

// ข้อ 31: parts == nullptr → pageIndexFor(cats, count, selCat) แม้ prevCat == selCat
static void test_pageKeep_null_parts_uses_pageIndexFor(void) {
    TEST_ASSERT_EQUAL_INT(2, pageKeep(KEEP_CATS, nullptr, 6, 1, 2, 1));  // ไม่ใช่ 4
    TEST_ASSERT_EQUAL_INT(0, pageKeep(KEEP_CATS, nullptr, 6, 0, 1, 0));
    TEST_ASSERT_EQUAL_INT(5, pageKeep(KEEP_CATS, nullptr, 6, 2, 0, 2));
    TEST_ASSERT_EQUAL_INT(2, pageKeep(KEEP_CATS, nullptr, 6, 0, 1, 1));
}

// ข้อ 31: cats == nullptr (parts ใช้ได้) → 0
static void test_pageKeep_null_cats_is_zero(void) {
    TEST_ASSERT_EQUAL_INT(0, pageKeep(nullptr, KEEP_PARTS, 6, 1, 2, 1));
    TEST_ASSERT_EQUAL_INT(0, pageKeep(nullptr, KEEP_PARTS, 6, 0, 1, 1));
}

static void test_pageKeep_empty_null_and_count_bound(void) {
    TEST_ASSERT_EQUAL_INT(0, pageKeep(KEEP_CATS, KEEP_PARTS, 0, 1, 1, 1));
    TEST_ASSERT_EQUAL_INT(0, pageKeep(KEEP_CATS, KEEP_PARTS, -1, 1, 1, 1));
    TEST_ASSERT_EQUAL_INT(0, pageKeep(nullptr, nullptr, 6, 1, 1, 1));
    TEST_ASSERT_EQUAL_INT(0, pageKeep(nullptr, nullptr, 0, 0, 0, 0));
    // (1,2) อยู่ที่ index 4 แต่ count = 4 → ส่วนหายไป → ส่วนแรกของหมวด
    TEST_ASSERT_EQUAL_INT(2, pageKeep(KEEP_CATS, KEEP_PARTS, 4, 1, 2, 1));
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
    // PHASE12 ปุ่มส่วนหัว + ฟุตเตอร์
    RUN_TEST(test_hdr_constants);
    RUN_TEST(test_footer_constants);
    RUN_TEST(test_hdr_lists_contents_and_order);
    RUN_TEST(test_hdrBtnX_every_page);
    RUN_TEST(test_hdrHit_boundaries_every_page);
    RUN_TEST(test_hdrHit_x_sweep_and_y_bounds_every_page);
    RUN_TEST(test_hdrHit_offscreen_x);
    RUN_TEST(test_hdrHit_single_button);
    RUN_TEST(test_hdrOrderValid_valid_lists);
    RUN_TEST(test_hdrOrderValid_invalid_lists);
    RUN_TEST(test_hdrHit_invalid_list_is_none);
    // §1.3 เปลี่ยนหน้า (R-002)
    RUN_TEST(test_shouldAutoTurn_truth_table);
    RUN_TEST(test_pageIndexFor_found);
    RUN_TEST(test_pageIndexFor_not_found);
    RUN_TEST(test_pageIndexFor_duplicates_return_first);
    RUN_TEST(test_pageIndexFor_empty_or_null);
    RUN_TEST(test_pageIndexFor_scan_stops_at_pageCount);
    // PHASE12 §12 (R-CM-022)
    RUN_TEST(test_gaugePageCount_table);
    RUN_TEST(test_gaugePageCount_extremes);
    RUN_TEST(test_gaugePageSlice_exact_n1_to_7);
    RUN_TEST(test_gaugePageSlice_invariants_to_12);
    RUN_TEST(test_gaugePageSlice_invalid_zeroes_outputs);
    RUN_TEST(test_pageKeep_keeps_same_cat_and_part);
    RUN_TEST(test_pageKeep_other_selCat_goes_to_first_part);
    RUN_TEST(test_pageKeep_part_gone_goes_to_first_part);
    RUN_TEST(test_pageKeep_selCat_absent);
    RUN_TEST(test_pageKeep_empty_null_and_count_bound);
    RUN_TEST(test_pageKeep_null_parts_uses_pageIndexFor);
    RUN_TEST(test_pageKeep_null_cats_is_zero);
    return UNITY_END();
}
