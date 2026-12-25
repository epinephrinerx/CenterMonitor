// test/test_center/test_center.cpp
// Test Author — Phase 10 (R-CM-014, R-CM-016, R-CM-017), docs/specs/PHASE10.md
// §2.3, §3, §6.1, §8 and §11 rulings 5, 6, 8, 9, 15, 20, 25 (rulings override earlier text).
// Phase 12 (PHASE12.md §2, §4.3, §8): AI panel ends at y 225, footer y 226–239 is None.
// Phase 11 (R-CM-018), docs/specs/PHASE11.md §3, §4, §6 and §11 rulings 2, 9:
// menu page removed (no Page::Menu, CenterHit::Home or Nav::appBack).
// Oracle written from the spec only (lib/menu/center_logic.* was not read).

#ifdef ARDUINO
#include <Arduino.h>
#endif
#include <unity.h>
#include <stdint.h>
#include <stdio.h>
#include <type_traits>

#include "center_logic.h"

void setUp(void) {}
void tearDown(void) {}

// ---- §11.5, §11.20: API types ----
static_assert(std::is_same<std::underlying_type<CenterHit>::type, uint8_t>::value, "CenterHit : uint8_t");
static_assert(std::is_same<std::underlying_type<Page>::type, uint8_t>::value, "Page : uint8_t");
// PHASE11 §3: enum order, and Nav holds wifiBack only (§11.2)
static_assert((uint8_t)Page::Center == 0 && (uint8_t)Page::System == 1 && (uint8_t)Page::Ai == 2 &&
                  (uint8_t)Page::Wifi == 3, "Page { Center, System, Ai, Wifi }");
static_assert(sizeof(Nav) == sizeof(Page), "Nav { Page wifiBack; }");
static_assert(std::is_same<decltype(centerThemeNext((uint8_t)0)), uint8_t>::value, "next returns uint8_t");
static_assert(std::is_same<decltype(centerThemeSanitize((uint8_t)0)), uint8_t>::value, "sanitize returns uint8_t");
static_assert(std::is_same<decltype(centerLeftLight((uint8_t)0)), bool>::value, "leftLight returns bool");
static_assert(std::is_same<decltype(centerRightLight((uint8_t)0)), bool>::value, "rightLight returns bool");

static const char* hitName(CenterHit h) {
    switch (h) {
        case CenterHit::None: return "None";
        case CenterHit::Theme: return "Theme";
        case CenterHit::Wifi: return "Wifi";
        case CenterHit::Rotate: return "Rotate";
        case CenterHit::Pet: return "Pet";
        case CenterHit::System: return "System";
        case CenterHit::Ai: return "Ai";
    }
    return "?";
}

static void expectHit(CenterHit want, int x, int y, int w) {
    CenterHit got = centerHit(x, y, w);
    char msg[80];
    snprintf(msg, sizeof msg, "centerHit(%d,%d,%d) want %s got %s", x, y, w, hitName(want), hitName(got));
    TEST_ASSERT_TRUE_MESSAGE(got == want, msg);
}

// ---- §11.8: header buttons at W = 320 (Wifi 166–206, Theme 207–240, Rotate 241–282) ----
static void test_hit_header_x_boundaries_w320(void) {
    const int ys[] = {0, 12, 29};
    for (int y : ys) {
        expectHit(CenterHit::None, -1, y, 320);
        expectHit(CenterHit::None, 0, y, 320);  // PHASE11 §4: no Home icon
        expectHit(CenterHit::None, 27, y, 320);
        expectHit(CenterHit::None, 28, y, 320);
        expectHit(CenterHit::None, 165, y, 320);
        expectHit(CenterHit::Wifi, 166, y, 320);
        expectHit(CenterHit::Wifi, 206, y, 320);
        expectHit(CenterHit::Theme, 207, y, 320);
        expectHit(CenterHit::Theme, 240, y, 320);
        expectHit(CenterHit::Rotate, 241, y, 320);
        expectHit(CenterHit::Rotate, 282, y, 320);
        expectHit(CenterHit::None, 283, y, 320);
        expectHit(CenterHit::None, 319, y, 320);
        expectHit(CenterHit::None, 320, y, 320);
    }
}

// ---- §11.8 formulas at W = 240 (Wifi 86–126, Theme 127–160, Rotate 161–202) ----
static void test_hit_header_x_boundaries_w240(void) {
    const int ys[] = {0, 29};
    for (int y : ys) {
        expectHit(CenterHit::None, -1, y, 240);
        expectHit(CenterHit::None, 0, y, 240);  // PHASE11 §4: no Home icon
        expectHit(CenterHit::None, 27, y, 240);
        expectHit(CenterHit::None, 28, y, 240);
        expectHit(CenterHit::None, 85, y, 240);
        expectHit(CenterHit::Wifi, 86, y, 240);
        expectHit(CenterHit::Wifi, 126, y, 240);
        expectHit(CenterHit::Theme, 127, y, 240);
        expectHit(CenterHit::Theme, 160, y, 240);
        expectHit(CenterHit::Rotate, 161, y, 240);
        expectHit(CenterHit::Rotate, 202, y, 240);
        expectHit(CenterHit::None, 203, y, 240);
        expectHit(CenterHit::None, 240, y, 240);
    }
}

// ---- §11.8: y must be >= 0; §2.3 header band ends at y 29 ----
static void test_hit_header_y_bounds(void) {
    const int xs[] = {0, 27, 166, 206, 207, 240, 241, 282};
    for (int x : xs) {
        expectHit(CenterHit::None, x, -1, 320);
        expectHit(CenterHit::None, x, -100, 320);
    }
    // At y = 30 the header buttons are gone: x >= 134 is the System box, x 0–1 is nothing.
    expectHit(CenterHit::None, 0, 30, 320);
    expectHit(CenterHit::System, 166, 30, 320);
    expectHit(CenterHit::System, 207, 30, 320);
    expectHit(CenterHit::System, 241, 30, 320);
    expectHit(CenterHit::System, 282, 30, 320);
    // And body areas do not reach up into the header band.
    expectHit(CenterHit::None, 134, 29, 320);
    expectHit(CenterHit::None, 64, 29, 320);
}

// ---- §2.3 item 2: pet x 2–129, y 31–142 ----
static void test_hit_pet_boundaries(void) {
    expectHit(CenterHit::Pet, 2, 31, 320);
    expectHit(CenterHit::Pet, 129, 31, 320);
    expectHit(CenterHit::Pet, 2, 142, 320);
    expectHit(CenterHit::Pet, 129, 142, 320);
    expectHit(CenterHit::Pet, 66, 87, 320);
    expectHit(CenterHit::None, 1, 87, 320);
    expectHit(CenterHit::None, 0, 87, 320);
    expectHit(CenterHit::None, 130, 87, 320);
    expectHit(CenterHit::None, 66, 30, 320);
    expectHit(CenterHit::None, 66, 143, 320);
}

// ---- §2.3 items 3–4, §11.9: System x 134–317, y 30–123; Ai y 124–225 (PHASE12 §4.3) ----
static void test_hit_system_and_ai_boundaries(void) {
    expectHit(CenterHit::System, 134, 30, 320);
    expectHit(CenterHit::System, 317, 30, 320);
    expectHit(CenterHit::System, 134, 123, 320);
    expectHit(CenterHit::System, 317, 123, 320);
    expectHit(CenterHit::Ai, 134, 124, 320);
    expectHit(CenterHit::Ai, 317, 124, 320);
    expectHit(CenterHit::Ai, 134, 225, 320);
    expectHit(CenterHit::Ai, 317, 225, 320);
    expectHit(CenterHit::None, 134, 226, 320);
    expectHit(CenterHit::None, 317, 226, 320);
    expectHit(CenterHit::None, 134, 239, 320);
    expectHit(CenterHit::None, 317, 239, 320);
    expectHit(CenterHit::None, 133, 60, 320);
    expectHit(CenterHit::None, 133, 200, 320);
    expectHit(CenterHit::None, 318, 60, 320);
    expectHit(CenterHit::None, 318, 200, 320);
    expectHit(CenterHit::None, 319, 60, 320);
    expectHit(CenterHit::None, 320, 60, 320);
    expectHit(CenterHit::None, 200, 240, 320);
}

// ---- §2.3 item 5: gutter x 130–133 and the Alert box (PHASE12: 2–129 × 145–224) ----
static void test_hit_gutter_and_alert_box_are_none(void) {
    for (int x = 130; x <= 133; ++x) {
        const int ys[] = {30, 31, 87, 123, 124, 142, 145, 239};
        for (int y : ys) expectHit(CenterHit::None, x, y, 320);
    }
    const int xs[] = {2, 6, 66, 129};
    const int ys[] = {143, 144, 145, 190, 224, 225, 226, 239};
    for (int x : xs)
        for (int y : ys) expectHit(CenterHit::None, x, y, 320);
}

// ---- §11.8, §11.25: x off-screen in the body band is None (W = 240) ----
static void test_hit_body_x_offscreen_w240(void) {
    expectHit(CenterHit::None, 240, 60, 240);
    expectHit(CenterHit::None, 240, 200, 240);
}

// ---- PHASE12 §4.3: the footer (y 226–239) hits nothing at any x ----
static void test_hit_footer_is_none(void) {
    const int widths[] = {320, 240};
    for (int w : widths)
        for (int y = 226; y <= 239; ++y)
            for (int x = -5; x <= w + 5; ++x) expectHit(CenterHit::None, x, y, w);
}

// ---- full sweep at W = 320: PHASE10 §2.3 + §11.8 + §11.9, PHASE11 §4, PHASE12 §4.3 ----
static CenterHit oracle320(int x, int y) {
    if (x < 0 || x >= 320 || y < 0 || y >= 226) return CenterHit::None;
    if (y <= 29) {
        if (x >= 166 && x <= 206) return CenterHit::Wifi;
        if (x >= 207 && x <= 240) return CenterHit::Theme;
        if (x >= 241 && x <= 282) return CenterHit::Rotate;
        return CenterHit::None;
    }
    if (x >= 2 && x <= 129 && y >= 31 && y <= 142) return CenterHit::Pet;
    if (x >= 134 && x <= 317) return y <= 123 ? CenterHit::System : CenterHit::Ai;
    return CenterHit::None;
}

static void test_hit_header_left_slot_is_none(void) {
    const int widths[] = {320, 240};
    for (int w : widths)
        for (int y = 0; y <= 29; ++y)
            for (int x = 0; x <= 27; ++x) expectHit(CenterHit::None, x, y, w);
}

static void test_hit_full_sweep_w320(void) {
    for (int y = -10; y <= 250; ++y)
        for (int x = -10; x <= 330; ++x) expectHit(oracle320(x, y), x, y, 320);
}

// ---------------------------------------------------------------------------
// Navigation PHASE11 §3, §11.9 (self-transition also PHASE10 §11.15)
// ---------------------------------------------------------------------------

static const Page ALL_PAGES[] = {Page::Center, Page::System, Page::Ai, Page::Wifi};
static const Page APPS[] = {Page::System, Page::Ai};

static const char* pageName(Page p) {
    switch (p) {
        case Page::Center: return "Center";
        case Page::System: return "System";
        case Page::Ai: return "Ai";
        case Page::Wifi: return "Wifi";
    }
    return "?";
}

static void expectPage(Page want, Page got, const char* what) {
    char msg[96];
    snprintf(msg, sizeof msg, "%s: want %s got %s", what, pageName(want), pageName(got));
    TEST_ASSERT_TRUE_MESSAGE(want == got, msg);
}

// Enter a page the way main.cpp must: every entry goes through navEnter. Boot is Center (§2).
struct Sim {
    Nav n;
    Page cur = Page::Center;
    void go(Page to) {
        navEnter(n, cur, to);
        cur = to;
    }
    void home() { go(navHome(n, cur)); }
};

static void test_nav_defaults(void) {
    Nav n;
    expectPage(Page::Center, n.wifiBack, "default wifiBack");
    for (Page p : ALL_PAGES) expectPage(Page::Center, navHome(n, p), "navHome on a fresh Nav");
}

static void test_nav_home_mapping(void) {
    for (Page back : ALL_PAGES) {
        Nav n;
        n.wifiBack = back;
        expectPage(Page::Center, navHome(n, Page::System), "System -> Center");
        expectPage(Page::Center, navHome(n, Page::Ai), "Ai -> Center");
        expectPage(Page::Center, navHome(n, Page::Center), "Center -> Center");
        expectPage(back, navHome(n, Page::Wifi), "Wifi -> wifiBack");
        expectPage(back, n.wifiBack, "navHome does not change Nav");
    }
}

static void test_nav_enter_every_pair(void) {
    for (Page seed : ALL_PAGES) {
        for (Page from : ALL_PAGES) {
            for (Page to : ALL_PAGES) {
                Nav n;
                n.wifiBack = seed;
                navEnter(n, from, to);
                Page want = (from != to && to == Page::Wifi) ? from : seed;
                char what[64];
                snprintf(what, sizeof what, "navEnter(%s,%s) wifiBack", pageName(from), pageName(to));
                expectPage(want, n.wifiBack, what);
            }
        }
    }
}

static void test_route_center_app_home_returns_center(void) {
    for (Page app : APPS) {
        Sim s;
        s.go(app);
        s.home();
        expectPage(Page::Center, s.cur, "Center -> app -> Home");
        s.home();
        expectPage(Page::Center, s.cur, "Home on Center stays on Center");
    }
}

static void test_route_center_app_wifi_home_home(void) {
    for (Page app : APPS) {
        Sim s;
        s.go(app);
        s.go(Page::Wifi);
        s.home();
        expectPage(app, s.cur, "Wifi Home returns to the app");
        s.home();
        expectPage(Page::Center, s.cur, "second Home returns to Center");
    }
}

static void test_route_center_wifi_home(void) {
    Sim s;
    s.go(Page::Wifi);
    s.home();
    expectPage(Page::Center, s.cur, "Center -> Wifi -> Home");
}

static void test_route_wifi_source_updates_each_visit(void) {
    Sim s;
    s.go(Page::Ai);
    s.go(Page::Wifi);
    s.home();  // Ai
    s.home();  // Center
    s.go(Page::Wifi);
    s.home();
    expectPage(Page::Center, s.cur, "stale Ai wifiBack must not survive");
    s.go(Page::System);
    s.go(Page::Wifi);
    s.home();
    expectPage(Page::System, s.cur, "new source wins");
}

// Leaving Setup back to Wifi does not call navEnter; a redundant self-transition
// must not overwrite wifiBack either.
static void test_route_wifi_redundant_enter_keeps_source(void) {
    Sim s;
    s.go(Page::Ai);
    s.go(Page::Wifi);
    s.go(Page::Wifi);
    s.home();
    expectPage(Page::Ai, s.cur, "wifiBack kept");
    s.home();
    expectPage(Page::Center, s.cur, "then Center");
}

// ---------------------------------------------------------------------------
// Theme §6.1 + §11.6, §11.20
// ---------------------------------------------------------------------------

static void test_theme_cycle(void) {
    TEST_ASSERT_EQUAL_UINT8(1, centerThemeNext(0));
    TEST_ASSERT_EQUAL_UINT8(2, centerThemeNext(1));
    TEST_ASSERT_EQUAL_UINT8(3, centerThemeNext(2));
    TEST_ASSERT_EQUAL_UINT8(0, centerThemeNext(3));
}

static void test_theme_in_range_sides(void) {
    // 0: left light/right dark · 1: left dark/right light · 2: both light · 3: both dark
    const bool left[4] = {true, false, true, false};
    const bool right[4] = {false, true, true, false};
    for (uint8_t t = 0; t < 4; ++t) {
        char msg[16];
        snprintf(msg, sizeof msg, "t=%u", t);
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(t, centerThemeSanitize(t), msg);
        TEST_ASSERT_TRUE_MESSAGE(centerLeftLight(t) == left[t], msg);
        TEST_ASSERT_TRUE_MESSAGE(centerRightLight(t) == right[t], msg);
    }
}

static void test_theme_out_of_range(void) {
    TEST_ASSERT_EQUAL_UINT8(1, centerThemeNext(4));
    for (int v = 4; v <= 255; ++v) {
        uint8_t t = (uint8_t)v;
        char msg[16];
        snprintf(msg, sizeof msg, "t=%d", v);
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(0, centerThemeSanitize(t), msg);
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(1, centerThemeNext(t), msg);
        TEST_ASSERT_TRUE_MESSAGE(centerLeftLight(t), msg);
        TEST_ASSERT_FALSE_MESSAGE(centerRightLight(t), msg);
    }
}

static int runAllTests(void) {
    UNITY_BEGIN();
    RUN_TEST(test_hit_header_x_boundaries_w320);
    RUN_TEST(test_hit_header_x_boundaries_w240);
    RUN_TEST(test_hit_header_y_bounds);
    RUN_TEST(test_hit_pet_boundaries);
    RUN_TEST(test_hit_system_and_ai_boundaries);
    RUN_TEST(test_hit_gutter_and_alert_box_are_none);
    RUN_TEST(test_hit_body_x_offscreen_w240);
    RUN_TEST(test_hit_header_left_slot_is_none);
    RUN_TEST(test_hit_footer_is_none);
    RUN_TEST(test_hit_full_sweep_w320);
    RUN_TEST(test_nav_defaults);
    RUN_TEST(test_nav_home_mapping);
    RUN_TEST(test_nav_enter_every_pair);
    RUN_TEST(test_route_center_app_home_returns_center);
    RUN_TEST(test_route_center_app_wifi_home_home);
    RUN_TEST(test_route_center_wifi_home);
    RUN_TEST(test_route_wifi_source_updates_each_visit);
    RUN_TEST(test_route_wifi_redundant_enter_keeps_source);
    RUN_TEST(test_theme_cycle);
    RUN_TEST(test_theme_in_range_sides);
    RUN_TEST(test_theme_out_of_range);
    return UNITY_END();
}

#ifdef ARDUINO
void setup(void) {
    delay(2000);
    runAllTests();
}
void loop(void) {}
#else
int main(int, char**) {
    return runAllTests();
}
#endif
