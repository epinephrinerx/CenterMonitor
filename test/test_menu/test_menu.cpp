// test/test_menu/test_menu.cpp
// Test Author — Phase 1, docs/specs/PHASE1.md §6.1, §6.2, §6.3, §9.
// Oracle written from the spec only (menu_logic.h/.cpp were not read).
// Phase 11 (PHASE11.md §6, §11 ruling 4): the menu page is gone, so only Src state tests remain.
// Assumes Src / sysState / aiState are in the global namespace
// (spec §6.3 shows no namespace) — see report.
#include <unity.h>
#include <stdint.h>

#include "menu_logic.h"
#include "feed.h"   // feed::LINK_LOST_MS (declared in fmt.h, which feed users include)
#include "fmt.h"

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

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_sys_never_live_is_none);
    RUN_TEST(test_sys_threshold_both_sides);
    RUN_TEST(test_sys_matches_feed_linkStatus);
    RUN_TEST(test_sys_millis_wraparound);
    RUN_TEST(test_ai_no_snapshot_is_none);
    RUN_TEST(test_ai_edge_179_180);
    return UNITY_END();
}
