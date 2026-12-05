// test/test_menu/test_menu.cpp
// Test Author — Phase 1, docs/specs/PHASE1.md §6.1, §6.2, §6.3, §9.
// Oracle written from the spec only (menu_logic.h/.cpp were not read).
// Assumes Src / MenuHit / sysState / aiState / menuHit are in the global namespace
// (spec §6.3 shows no namespace) — see report.
#include <unity.h>
#include <stdint.h>

#include "menu_logic.h"
#include "feed.h"   // feed::LINK_LOST_MS (declared in fmt.h, which feed users include)
#include "fmt.h"
#include "controls.h"

void setUp(void) {}
void tearDown(void) {}

// ======================== sysState (§6.3) ========================
static void test_sys_never_live_is_none(void) {
    TEST_ASSERT_TRUE(sysState(false, 0, 0) == Src::None);
    TEST_ASSERT_TRUE(sysState(false, 1000, 1000) == Src::None);
    TEST_ASSERT_TRUE(sysState(false, 0, 999999) == Src::None);
    TEST_ASSERT_TRUE(sysState(false, 5, 0xFFFFFFFFu) == Src::None);
}

static void test_sys_threshold_both_sides(void) {
    const uint32_t T = feed::LINK_LOST_MS;   // 10000 per lib/feed/fmt.h
    const uint32_t last = 50000;
    TEST_ASSERT_TRUE(sysState(true, last, last) == Src::Live);
    TEST_ASSERT_TRUE(sysState(true, last, last + T - 1) == Src::Live);
    TEST_ASSERT_TRUE(sysState(true, last, last + T) == Src::Live);      // feed::linkStatus: <= LINK_LOST_MS is Ok
    TEST_ASSERT_TRUE(sysState(true, last, last + T + 1) == Src::Lost);
    TEST_ASSERT_TRUE(sysState(true, last, last + 600000) == Src::Lost);
}

static void test_sys_matches_feed_linkStatus(void) {
    const uint32_t last = 123456;
    const uint32_t offs[] = {0, 1, 5000, 9999, 10000, 10001, 20000, 1000000};
    for (uint32_t o : offs) {
        feed::Link l = feed::linkStatus(true, last, last + o);
        Src s = sysState(true, last, last + o);
        if (l == feed::Link::Ok) TEST_ASSERT_TRUE(s == Src::Live);
        else TEST_ASSERT_TRUE(s == Src::Lost);
    }
}

static void test_sys_millis_wraparound(void) {
    const uint32_t T = feed::LINK_LOST_MS;
    const uint32_t last = 0xFFFFFF00u;                 // 256 ms before wrap
    TEST_ASSERT_TRUE(sysState(true, last, 0x000000FFu) == Src::Live);          // elapsed 511
    TEST_ASSERT_TRUE(sysState(true, last, last + T) == Src::Live);             // wraps, elapsed == T
    TEST_ASSERT_TRUE(sysState(true, last, last + T + 1) == Src::Lost);         // wraps, elapsed == T+1
    TEST_ASSERT_TRUE(sysState(true, 0xFFFFFFFFu, 0) == Src::Live);             // elapsed 1
    TEST_ASSERT_TRUE(sysState(true, 0xFFFFFFFFu, T - 1) == Src::Live);         // elapsed T
    TEST_ASSERT_TRUE(sysState(true, 0xFFFFFFFFu, T) == Src::Lost);             // elapsed T+1
}

// ======================== aiState (§6.3) ========================
static void test_ai_no_snapshot_is_none(void) {
    TEST_ASSERT_TRUE(aiState(false, 0) == Src::None);
    TEST_ASSERT_TRUE(aiState(false, 179) == Src::None);
    TEST_ASSERT_TRUE(aiState(false, 180) == Src::None);
    TEST_ASSERT_TRUE(aiState(false, 100000) == Src::None);
}

static void test_ai_edge_179_180(void) {
    TEST_ASSERT_TRUE(aiState(true, 0) == Src::Live);
    TEST_ASSERT_TRUE(aiState(true, 1) == Src::Live);
    TEST_ASSERT_TRUE(aiState(true, 179) == Src::Live);
    TEST_ASSERT_TRUE(aiState(true, 180) == Src::Lost);
    TEST_ASSERT_TRUE(aiState(true, 181) == Src::Lost);
    TEST_ASSERT_TRUE(aiState(true, 100000) == Src::Lost);
}

// ======================== menuHit (§6.1, §6.2) ========================
// Hit areas = visible rect expanded 3 px on every side (inclusive):
//   Center x 5-314  y 31-113 | System x 5-158 y 115-235 | AI x 161-314 y 115-235
//   y 114 = no button; x 159-160 between System and AI = no button.
//   Rotate (checked first) = headerHit(...) == HIT_ROTATE, i.e. y 0-29, x 241-282 at screenW 320.

static void test_hit_center_inside_and_edges(void) {
    TEST_ASSERT_TRUE(menuHit(160, 70, 320) == MenuHit::Center);
    TEST_ASSERT_TRUE(menuHit(8, 34, 320) == MenuHit::Center);       // visible corner
    TEST_ASSERT_TRUE(menuHit(311, 110, 320) == MenuHit::Center);    // visible corner
    // slack edges (inclusive)
    TEST_ASSERT_TRUE(menuHit(5, 31, 320) == MenuHit::Center);
    TEST_ASSERT_TRUE(menuHit(314, 31, 320) == MenuHit::Center);
    TEST_ASSERT_TRUE(menuHit(5, 113, 320) == MenuHit::Center);
    TEST_ASSERT_TRUE(menuHit(314, 113, 320) == MenuHit::Center);
    TEST_ASSERT_TRUE(menuHit(160, 31, 320) == MenuHit::Center);
    TEST_ASSERT_TRUE(menuHit(160, 113, 320) == MenuHit::Center);
}

static void test_hit_center_just_outside(void) {
    TEST_ASSERT_TRUE(menuHit(4, 70, 320) == MenuHit::None);
    TEST_ASSERT_TRUE(menuHit(315, 70, 320) == MenuHit::None);
    TEST_ASSERT_TRUE(menuHit(100, 30, 320) == MenuHit::None);       // between header and Center
    TEST_ASSERT_TRUE(menuHit(4, 31, 320) == MenuHit::None);
    TEST_ASSERT_TRUE(menuHit(315, 113, 320) == MenuHit::None);
}

static void test_hit_system_inside_and_edges(void) {
    TEST_ASSERT_TRUE(menuHit(80, 170, 320) == MenuHit::System);
    TEST_ASSERT_TRUE(menuHit(8, 118, 320) == MenuHit::System);
    TEST_ASSERT_TRUE(menuHit(155, 232, 320) == MenuHit::System);
    TEST_ASSERT_TRUE(menuHit(5, 115, 320) == MenuHit::System);
    TEST_ASSERT_TRUE(menuHit(158, 115, 320) == MenuHit::System);
    TEST_ASSERT_TRUE(menuHit(5, 235, 320) == MenuHit::System);
    TEST_ASSERT_TRUE(menuHit(158, 235, 320) == MenuHit::System);
}

static void test_hit_system_just_outside(void) {
    TEST_ASSERT_TRUE(menuHit(4, 170, 320) == MenuHit::None);
    TEST_ASSERT_TRUE(menuHit(80, 236, 320) == MenuHit::None);
    TEST_ASSERT_TRUE(menuHit(158, 236, 320) == MenuHit::None);
    TEST_ASSERT_TRUE(menuHit(5, 114, 320) == MenuHit::None);
}

static void test_hit_ai_inside_and_edges(void) {
    TEST_ASSERT_TRUE(menuHit(240, 170, 320) == MenuHit::Ai);
    TEST_ASSERT_TRUE(menuHit(164, 118, 320) == MenuHit::Ai);
    TEST_ASSERT_TRUE(menuHit(311, 232, 320) == MenuHit::Ai);
    TEST_ASSERT_TRUE(menuHit(161, 115, 320) == MenuHit::Ai);
    TEST_ASSERT_TRUE(menuHit(314, 115, 320) == MenuHit::Ai);
    TEST_ASSERT_TRUE(menuHit(161, 235, 320) == MenuHit::Ai);
    TEST_ASSERT_TRUE(menuHit(314, 235, 320) == MenuHit::Ai);
}

static void test_hit_ai_just_outside(void) {
    TEST_ASSERT_TRUE(menuHit(315, 170, 320) == MenuHit::None);
    TEST_ASSERT_TRUE(menuHit(240, 236, 320) == MenuHit::None);
    TEST_ASSERT_TRUE(menuHit(161, 114, 320) == MenuHit::None);
}

static void test_hit_gap_between_system_and_ai(void) {
    for (int y = 115; y <= 235; y += 10) {
        TEST_ASSERT_TRUE(menuHit(159, y, 320) == MenuHit::None);
        TEST_ASSERT_TRUE(menuHit(160, y, 320) == MenuHit::None);
    }
    TEST_ASSERT_TRUE(menuHit(159, 235, 320) == MenuHit::None);
    TEST_ASSERT_TRUE(menuHit(160, 115, 320) == MenuHit::None);
}

static void test_hit_y114_is_none_across_x(void) {
    for (int x = 0; x < 320; ++x) {
        TEST_ASSERT_TRUE_MESSAGE(menuHit(x, 114, 320) == MenuHit::None, "y=114 must hit nothing");
    }
}

static void test_hit_rotate_screenW_320(void) {
    // controls_test oracle: ROTATE x 241-282 at W=320, y 0-29
    TEST_ASSERT_EQUAL_INT(244, rotateBtnX(320));
    TEST_ASSERT_TRUE(menuHit(244, 3, 320) == MenuHit::Rotate);
    TEST_ASSERT_TRUE(menuHit(260, 10, 320) == MenuHit::Rotate);
    TEST_ASSERT_TRUE(menuHit(241, 0, 320) == MenuHit::Rotate);
    TEST_ASSERT_TRUE(menuHit(282, 0, 320) == MenuHit::Rotate);
    TEST_ASSERT_TRUE(menuHit(241, 29, 320) == MenuHit::Rotate);
    TEST_ASSERT_TRUE(menuHit(282, 29, 320) == MenuHit::Rotate);
    // just outside
    TEST_ASSERT_TRUE(menuHit(240, 10, 320) != MenuHit::Rotate);
    TEST_ASSERT_TRUE(menuHit(283, 10, 320) == MenuHit::None);
    TEST_ASSERT_TRUE(menuHit(260, 30, 320) == MenuHit::None);
    TEST_ASSERT_TRUE(menuHit(260, -1, 320) == MenuHit::None);
}

static void test_hit_rotate_only_rotate_counts(void) {
    // AI's PAUSE (166-206) header button must NOT be reported by the menu.
    // Phase 4 (PHASE4 §5): THEME's region (207-240) is now MenuHit::Wifi, see test_hit_wifi_*.
    TEST_ASSERT_TRUE(menuHit(166, 10, 320) == MenuHit::None);
    TEST_ASSERT_TRUE(menuHit(206, 10, 320) == MenuHit::None);
    TEST_ASSERT_TRUE(menuHit(207, 10, 320) == MenuHit::Wifi);
    TEST_ASSERT_TRUE(menuHit(240, 10, 320) == MenuHit::Wifi);
    // header text area
    TEST_ASSERT_TRUE(menuHit(20, 10, 320) == MenuHit::None);
}

static void test_hit_rotate_follows_screenW(void) {
    // W=240: ROTATE x 161-202
    TEST_ASSERT_EQUAL_INT(164, rotateBtnX(240));
    TEST_ASSERT_TRUE(menuHit(161, 10, 240) == MenuHit::Rotate);
    TEST_ASSERT_TRUE(menuHit(202, 10, 240) == MenuHit::Rotate);
    TEST_ASSERT_TRUE(menuHit(203, 10, 240) == MenuHit::None);
    TEST_ASSERT_TRUE(menuHit(260, 10, 240) == MenuHit::None);
    // same x that is Rotate at 320 is not Rotate at 240
    TEST_ASSERT_TRUE(menuHit(260, 10, 320) == MenuHit::Rotate);
}

static void test_hit_big_buttons_use_fixed_coordinates(void) {
    // screenW only affects the rotate button
    TEST_ASSERT_TRUE(menuHit(160, 70, 240) == MenuHit::Center);
    TEST_ASSERT_TRUE(menuHit(80, 170, 240) == MenuHit::System);
    TEST_ASSERT_TRUE(menuHit(240, 170, 240) == MenuHit::Ai);
}

static void test_hit_out_of_screen_is_none(void) {
    TEST_ASSERT_TRUE(menuHit(-1, -1, 320) == MenuHit::None);
    TEST_ASSERT_TRUE(menuHit(-5, 70, 320) == MenuHit::None);
    TEST_ASSERT_TRUE(menuHit(160, 1000, 320) == MenuHit::None);
    TEST_ASSERT_TRUE(menuHit(1000, 70, 320) == MenuHit::None);
}

// ---- Phase 4 (PHASE4 §5): MenuHit::Wifi == headerHit(x,y,w) == HIT_THEME ----
static void test_hit_wifi_region_matches_headerhit_theme(void) {
    const int widths[] = {320, 240};
    for (int w : widths) {
        for (int y = -2; y <= 40; ++y) {
            for (int x = -2; x <= w + 2; ++x) {
                bool theme = headerHit(x, y, w) == HIT_THEME;
                bool wifi = menuHit(x, y, w) == MenuHit::Wifi;
                TEST_ASSERT_EQUAL_MESSAGE(theme, wifi, "Wifi region != HIT_THEME region");
            }
        }
    }
}
static void test_hit_wifi_explicit_points(void) {
    TEST_ASSERT_EQUAL_INT(210, themeBtnX(320));
    TEST_ASSERT_TRUE(menuHit(210, 3, 320) == MenuHit::Wifi);
    TEST_ASSERT_TRUE(menuHit(224, 14, 320) == MenuHit::Wifi);
    TEST_ASSERT_TRUE(menuHit(207, 0, 320) == MenuHit::Wifi);
    TEST_ASSERT_TRUE(menuHit(240, 29, 320) == MenuHit::Wifi);
    TEST_ASSERT_TRUE(menuHit(206, 10, 320) == MenuHit::None);
    TEST_ASSERT_TRUE(menuHit(241, 10, 320) == MenuHit::Rotate);     // rotate unchanged
    TEST_ASSERT_TRUE(menuHit(224, 30, 320) == MenuHit::None);
    TEST_ASSERT_TRUE(menuHit(224, -1, 320) == MenuHit::None);
    // follows screenW
    TEST_ASSERT_TRUE(menuHit(themeBtnX(240) + 5, 10, 240) == MenuHit::Wifi);
}
static void test_hit_others_unchanged_after_wifi(void) {
    TEST_ASSERT_TRUE(menuHit(160, 70, 320) == MenuHit::Center);
    TEST_ASSERT_TRUE(menuHit(80, 170, 320) == MenuHit::System);
    TEST_ASSERT_TRUE(menuHit(240, 170, 320) == MenuHit::Ai);
    TEST_ASSERT_TRUE(menuHit(260, 10, 320) == MenuHit::Rotate);
    TEST_ASSERT_TRUE(menuHit(244, 3, 320) == MenuHit::Rotate);
    TEST_ASSERT_TRUE(menuHit(4, 70, 320) == MenuHit::None);
    TEST_ASSERT_TRUE(menuHit(160, 114, 320) == MenuHit::None);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_sys_never_live_is_none);
    RUN_TEST(test_sys_threshold_both_sides);
    RUN_TEST(test_sys_matches_feed_linkStatus);
    RUN_TEST(test_sys_millis_wraparound);
    RUN_TEST(test_ai_no_snapshot_is_none);
    RUN_TEST(test_ai_edge_179_180);
    RUN_TEST(test_hit_center_inside_and_edges);
    RUN_TEST(test_hit_center_just_outside);
    RUN_TEST(test_hit_system_inside_and_edges);
    RUN_TEST(test_hit_system_just_outside);
    RUN_TEST(test_hit_ai_inside_and_edges);
    RUN_TEST(test_hit_ai_just_outside);
    RUN_TEST(test_hit_gap_between_system_and_ai);
    RUN_TEST(test_hit_y114_is_none_across_x);
    RUN_TEST(test_hit_rotate_screenW_320);
    RUN_TEST(test_hit_rotate_only_rotate_counts);
    RUN_TEST(test_hit_rotate_follows_screenW);
    RUN_TEST(test_hit_big_buttons_use_fixed_coordinates);
    RUN_TEST(test_hit_out_of_screen_is_none);
    RUN_TEST(test_hit_wifi_region_matches_headerhit_theme);
    RUN_TEST(test_hit_wifi_explicit_points);
    RUN_TEST(test_hit_others_unchanged_after_wifi);
    return UNITY_END();
}
