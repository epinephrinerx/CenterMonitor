// Home button hit test (PHASE1 §7): x 0-27, y 0..HEADER_H+BTN_HIT_BELOW (0-29), inclusive.
#include <unity.h>
#include "controls.h"

void setUp(void) {}
void tearDown(void) {}

static void test_constants_give_y_max_29(void) {
    TEST_ASSERT_EQUAL_INT(29, HEADER_H + BTN_HIT_BELOW);
}

static void test_corners_hit(void) {
    TEST_ASSERT_TRUE(homeHit(0, 0));
    TEST_ASSERT_TRUE(homeHit(27, 0));
    TEST_ASSERT_TRUE(homeHit(0, 29));
    TEST_ASSERT_TRUE(homeHit(27, 29));
    TEST_ASSERT_TRUE(homeHit(14, 10));
}

static void test_just_outside_misses(void) {
    TEST_ASSERT_FALSE(homeHit(-1, 10));
    TEST_ASSERT_FALSE(homeHit(28, 10));
    TEST_ASSERT_FALSE(homeHit(10, -1));
    TEST_ASSERT_FALSE(homeHit(10, 30));
    TEST_ASSERT_FALSE(homeHit(-1, -1));
    TEST_ASSERT_FALSE(homeHit(28, 30));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_constants_give_y_max_29);
    RUN_TEST(test_corners_hit);
    RUN_TEST(test_just_outside_misses);
    return UNITY_END();
}
