// test/test_pickwindow/test_pickwindow.cpp
// Test Author — Phase 2A (R-CM-002), spec §5 and §11 ruling 13.
// Oracle written from the spec only (pickWindow implementation was not read).

#ifdef ARDUINO
#include <Arduino.h>
#endif
#include <unity.h>
#include <stdint.h>

#include "controls.h"

void setUp(void) {}
void tearDown(void) {}

// ---- §5 & §11.13: null array, n=0, and cat > 1 ----
static void test_null_empty_and_invalid_cat(void) {
    TEST_ASSERT_EQUAL_INT(-1, pickWindow(nullptr, 0, 0));
    TEST_ASSERT_EQUAL_INT(-1, pickWindow(nullptr, 3, 0));
    TEST_ASSERT_EQUAL_INT(-1, pickWindow(nullptr, 3, 1));

    const char* titles[] = { "Session", "Weekly" };
    TEST_ASSERT_EQUAL_INT(-1, pickWindow(titles, 0, 0));
    TEST_ASSERT_EQUAL_INT(-1, pickWindow(titles, 0, 1));

    // cat > 1 must return -1
    TEST_ASSERT_EQUAL_INT(-1, pickWindow(titles, 2, 2));
    TEST_ASSERT_EQUAL_INT(-1, pickWindow(titles, 2, 3));
    TEST_ASSERT_EQUAL_INT(-1, pickWindow(titles, 2, 255));
}

// ---- §5: exact-match preference over earlier substring match ----
static void test_exact_match_preferred_over_substring(void) {
    const char* s1[] = { "Current session", "5h session", "Session" };
    TEST_ASSERT_EQUAL_INT(2, pickWindow(s1, 3, 0));

    // Prefix-extension title ("Sessions") is a substring match, not exact -> exact "Session" wins
    const char* sPrefixExt[] = { "Sessions", "Session (Opus)", "Session" };
    TEST_ASSERT_EQUAL_INT(2, pickWindow(sPrefixExt, 3, 0));

    const char* w1[] = { "Weekly (Sonnet)", "7-day weekly", "Weekly" };
    TEST_ASSERT_EQUAL_INT(2, pickWindow(w1, 3, 1));

    // Multiple exact matches -> first exact match wins
    const char* dup[] = { "Current session", "SESSION", "session" };
    TEST_ASSERT_EQUAL_INT(1, pickWindow(dup, 3, 0));
}

// ---- §5: substring fallback returns first matching window ----
static void test_substring_fallback_first_match(void) {
    const char* titles[] = {
        "Daily limit",
        "5-hour session",
        "Session (Opus)",
        "Weekly (All models)",
        "Weekly (Sonnet)"
    };
    TEST_ASSERT_EQUAL_INT(1, pickWindow(titles, 5, 0));
    TEST_ASSERT_EQUAL_INT(3, pickWindow(titles, 5, 1));

    // Partial-prefix overlap before full word exercises substring backtracking
    const char* backtrack[] = { "Daily", "sessession", "weweekly" };
    TEST_ASSERT_EQUAL_INT(1, pickWindow(backtrack, 3, 0));
    TEST_ASSERT_EQUAL_INT(2, pickWindow(backtrack, 3, 1));

    const char* backtrackMixed[] = { "SeSsEsSiOn", "WeWeEkLy" };
    TEST_ASSERT_EQUAL_INT(0, pickWindow(backtrackMixed, 2, 0));
    TEST_ASSERT_EQUAL_INT(1, pickWindow(backtrackMixed, 2, 1));
}

// ---- §5: case-insensitivity for exact and substring matches ----
static void test_case_insensitivity(void) {
    const char* exactUpper[] = { "SESSION", "WEEKLY" };
    TEST_ASSERT_EQUAL_INT(0, pickWindow(exactUpper, 2, 0));
    TEST_ASSERT_EQUAL_INT(1, pickWindow(exactUpper, 2, 1));

    const char* exactMixed[] = { "sEsSiOn", "wEeKlY" };
    TEST_ASSERT_EQUAL_INT(0, pickWindow(exactMixed, 2, 0));
    TEST_ASSERT_EQUAL_INT(1, pickWindow(exactMixed, 2, 1));

    const char* subMixed[] = { "Pro_SeSsIoN_5h", "BiWeEkLy_Cap" };
    TEST_ASSERT_EQUAL_INT(0, pickWindow(subMixed, 2, 0));
    TEST_ASSERT_EQUAL_INT(1, pickWindow(subMixed, 2, 1));
}

// ---- §11.13: raw comparison (no trim) and dual-word titles ----
static void test_raw_comparison_no_trim_and_both_words(void) {
    // Leading/trailing space is NOT trimmed: " Session " is substring, so raw exact "Session" wins
    const char* padded[] = { " Session ", "Session" };
    TEST_ASSERT_EQUAL_INT(1, pickWindow(padded, 2, 0));
    // Alone, " Session " still matches via substring fallback
    TEST_ASSERT_EQUAL_INT(0, pickWindow(padded, 1, 0));

    const char* paddedW[] = { "Weekly ", "weekly" };
    TEST_ASSERT_EQUAL_INT(1, pickWindow(paddedW, 2, 1));
    TEST_ASSERT_EQUAL_INT(0, pickWindow(paddedW, 1, 1));

    // A title containing both words qualifies for both categories
    const char* both[] = { "Session & Weekly" };
    TEST_ASSERT_EQUAL_INT(0, pickWindow(both, 1, 0));
    TEST_ASSERT_EQUAL_INT(0, pickWindow(both, 1, 1));

    // Exact match in one category still beats the dual-word substring
    const char* bothAndExact[] = { "Session & Weekly", "Weekly" };
    TEST_ASSERT_EQUAL_INT(0, pickWindow(bothAndExact, 2, 0));
    TEST_ASSERT_EQUAL_INT(1, pickWindow(bothAndExact, 2, 1));
}

// ---- §11.13: nullptr elements inside titles[] are skipped ----
static void test_nullptr_elements_skipped(void) {
    const char* allNull[] = { nullptr, nullptr };
    TEST_ASSERT_EQUAL_INT(-1, pickWindow(allNull, 2, 0));
    TEST_ASSERT_EQUAL_INT(-1, pickWindow(allNull, 2, 1));

    const char* mixed[] = { nullptr, "5h session", nullptr, "Session", nullptr };
    TEST_ASSERT_EQUAL_INT(3, pickWindow(mixed, 5, 0));   // exact at 3 beats substring at 1
    TEST_ASSERT_EQUAL_INT(1, pickWindow(mixed, 3, 0));   // n=3 stops before index 3 -> substring at 1
    TEST_ASSERT_EQUAL_INT(-1, pickWindow(mixed, 5, 1));  // no weekly
}

// ---- §5: non-matching titles and n bound ----
static void test_no_match_and_n_bound(void) {
    const char* none[] = { "", "Daily", "Monthly", "sess", "sessio", "week", "weekl" };
    TEST_ASSERT_EQUAL_INT(-1, pickWindow(none, 7, 0));
    TEST_ASSERT_EQUAL_INT(-1, pickWindow(none, 7, 1));

    // Match beyond n must not be inspected
    const char* bounded[] = { "Daily", "Monthly", "Session", "Weekly" };
    TEST_ASSERT_EQUAL_INT(-1, pickWindow(bounded, 2, 0));
    TEST_ASSERT_EQUAL_INT(-1, pickWindow(bounded, 2, 1));
    TEST_ASSERT_EQUAL_INT(2, pickWindow(bounded, 3, 0));
    TEST_ASSERT_EQUAL_INT(-1, pickWindow(bounded, 3, 1));
}

static int runAllTests(void) {
    UNITY_BEGIN();
    RUN_TEST(test_null_empty_and_invalid_cat);
    RUN_TEST(test_exact_match_preferred_over_substring);
    RUN_TEST(test_substring_fallback_first_match);
    RUN_TEST(test_case_insensitivity);
    RUN_TEST(test_raw_comparison_no_trim_and_both_words);
    RUN_TEST(test_nullptr_elements_skipped);
    RUN_TEST(test_no_match_and_n_bound);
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
