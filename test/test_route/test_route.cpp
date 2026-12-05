// test/test_route/test_route.cpp
// Test Author — Phase 1, docs/specs/PHASE1.md §4 (routing table) + §9.
// Oracle written from the spec only (route.h/route.cpp were not read).
// AI "err too_long" (>= 4096 raw bytes) is main.cpp's job and is NOT tested here.
#include <unity.h>
#include <stdio.h>
#include <string.h>
#include <string>

#include "route.h"

void setUp(void) {}
void tearDown(void) {}

static route::Kind K(const char* s) { return route::classify(s, strlen(s)); }

#define EXPECT(kind, str) TEST_ASSERT_TRUE_MESSAGE(K(str) == route::Kind::kind, "classify(" #str ") != " #kind)

// ---- row 1: blank (after trimming spaces and \r) -> Empty ----
static void test_empty(void) {
    TEST_ASSERT_TRUE(route::classify("", 0) == route::Kind::Empty);
    EXPECT(Empty, " ");
    EXPECT(Empty, "   ");
    EXPECT(Empty, "\r");
    EXPECT(Empty, " \r");
    EXPECT(Empty, "\r\r");
    EXPECT(Empty, "  \r  ");
}

// ---- row 2: ping ----
static void test_ping(void) {
    EXPECT(Ping, "ping");
    EXPECT(Ping, "ping\r");
    EXPECT(Ping, "  ping\r");   // spec §9 explicit case
    EXPECT(Ping, "ping  ");
    EXPECT(Ping, " ping ");
    EXPECT(Ping, "\rping\r");
}

static void test_ping_must_match_whole_token(void) {
    // not exactly "ping" after trim -> first byte is not '{' -> Feed
    EXPECT(Feed, "pingg");
    EXPECT(Feed, "ping x");
    EXPECT(Feed, "xping");
    EXPECT(Feed, "pin");
    EXPECT(Feed, "ping pong");
}

// ---- row 3: first non-trimmed char is not '{' -> Feed ----
static void test_not_json_is_feed(void) {
    EXPECT(Feed, "hello");
    EXPECT(Feed, "garbage line");
    EXPECT(Feed, "[1,2,3]");
    EXPECT(Feed, "  [\"k\",\"v\"]  ");
    EXPECT(Feed, "42");
    EXPECT(Feed, "\"k\":1");
    // lines the old AI answered "err unknown" now go to Feed (spec §4 last bullet)
    EXPECT(Feed, "status");
    EXPECT(Feed, "style gauge");
}

// ---- row 4: valid JSON with top-level "k" -> Feed ----
static void test_valid_json_with_k_is_feed(void) {
    EXPECT(Feed, "{\"k\":\"diag\"}");
    EXPECT(Feed, "{\"k\":\"live\",\"v\":2,\"cpu\":5}");
    EXPECT(Feed, "{\"v\":2,\"k\":\"live\"}");           // order irrelevant, k wins over v
    EXPECT(Feed, "{\"k\":\"live\",\"v\":2}\r");
    EXPECT(Feed, "  {\"k\":\"live\"}  ");
    EXPECT(Feed, "{\"k\":null}");                       // key present is what counts
}

// ---- row 5: valid JSON, no "k", has "v" -> Ai ----
static void test_valid_json_v_without_k_is_ai(void) {
    EXPECT(Ai, "{\"v\":1}");
    EXPECT(Ai, "{\"v\":1,\"p\":[]}");
    EXPECT(Ai, "{\"v\":1,\"style\":\"bar\"}");
    EXPECT(Ai, "{\"v\":1,\"now\":1700000000,\"p\":[{\"id\":\"a\"}]}\r");
    EXPECT(Ai, "  {\"v\":1}  \r");
}

// ---- row 6: valid JSON, neither k nor v -> Feed (no_kind) ----
static void test_valid_json_without_k_and_v_is_feed(void) {
    EXPECT(Feed, "{}");
    EXPECT(Feed, "{\"a\":1}");
    EXPECT(Feed, "{\"p\":[]}");     // valid JSON with "p" but no k/v: valid => not the bad-JSON row
    EXPECT(Feed, "{\"kk\":1,\"vv\":2}");
}

// ---- "top-level" semantics: nested k / v do not count ----
static void test_only_top_level_keys_count(void) {
    EXPECT(Feed, "{\"x\":{\"v\":1}}");                  // nested v only -> neither -> Feed
    EXPECT(Ai,   "{\"x\":{\"k\":1},\"v\":1}");          // nested k ignored, top-level v -> Ai
    EXPECT(Feed, "{\"x\":{\"k\":1}}");
    EXPECT(Feed, "{\"a\":[{\"v\":1}]}");
    // a string value that merely looks like a key must not count
    EXPECT(Feed, "{\"a\":\"\\\"v\\\":1\"}");
}

// ---- row 7: invalid JSON containing the text "p": -> Ai ----
static void test_bad_json_with_p_is_ai(void) {
    EXPECT(Ai, "{\"v\":1,\"p\":[");                     // truncated
    EXPECT(Ai, "{\"p\":");
    EXPECT(Ai, "{\"p\": [1,2");
    EXPECT(Ai, "{\"x\":1,\"p\":");
    EXPECT(Ai, "{bad \"p\":1}");
}

// ---- row 8: invalid JSON otherwise -> Feed ----
static void test_bad_json_without_p_is_feed(void) {
    EXPECT(Feed, "{");
    EXPECT(Feed, "{\"k\":");
    EXPECT(Feed, "{\"k\":\"live\"");
    EXPECT(Feed, "{\"v\":1,");                          // looks AI-ish but no "p":
    EXPECT(Feed, "{not json}");
    EXPECT(Feed, "{\"x\":");
    EXPECT(Feed, "{\"a\":[1,2");
}

// ---- inputs ArduinoJson 7 accepts are "valid JSON" (PHASE1 §11) and follow the valid rows ----
static void test_arduinojson_lenient_forms_follow_valid_rows(void) {
    EXPECT(Ai,   "{\"v\":1} trailing");                // accepted, has v -> Ai
    EXPECT(Feed, "{\"p\":[{\"id\":\"a\"},]}");       // accepted, no k/v -> Feed (not the bad-JSON "p": row)
}

// ---- boundary: "p" must be the text  "p":  (quote p quote colon) ----
static void test_p_text_must_be_quoted_key(void) {
    EXPECT(Feed, "{\"pp\":");
    EXPECT(Feed, "{p:");
    EXPECT(Feed, "{\"x\":\"p\"");
}

// ---- ~6 KB minute line -> Feed (spec §9) ----
static void test_6kb_minute_line_is_feed(void) {
    std::string s = "{\"k\":\"minute\",\"v\":2,\"t\":\"2026-12-05T12:00:00\",\"interval_s\":60,\"cpu\":[";
    for (int i = 0; i < 60; ++i) { if (i) s += ','; s += "55"; }
    s += "],\"net_down\":[";
    for (int i = 0; i < 60; ++i) { if (i) s += ','; s += "123456.789"; }
    s += "],\"disks\":[";
    for (int d = 0; d < 4; ++d) {
        if (d) s += ',';
        s += "{\"n\":1,\"free_gb\":100.5,\"read\":[";
        for (int i = 0; i < 60; ++i) { if (i) s += ','; s += "1234.5678"; }
        s += "],\"write\":[";
        for (int i = 0; i < 60; ++i) { if (i) s += ','; s += "8765.4321"; }
        s += "]}";
    }
    s += "]}";
    TEST_ASSERT_TRUE_MESSAGE(s.size() >= 5500 && s.size() <= 7000, "generated line is not ~6 KB");
    TEST_ASSERT_TRUE(route::classify(s.data(), s.size()) == route::Kind::Feed);
    s += "\r";
    TEST_ASSERT_TRUE(route::classify(s.data(), s.size()) == route::Kind::Feed);
}

// classify returns Ai for a long AI line; too_long is main.cpp's decision (not tested here)
static void test_long_ai_line_still_classified_ai(void) {
    std::string s = "{\"v\":1,\"p\":[";
    while (s.size() < 5000) s += "{\"id\":\"x\"},";
    s += "{\"id\":\"y\"}]}";
    TEST_ASSERT_TRUE(route::classify(s.data(), s.size()) == route::Kind::Ai);
}

// ---- spec §4: classify must not modify the buffer ----
static void test_classify_does_not_modify_buffer(void) {
    const char* lines[] = {"  ping\r", "{\"k\":\"live\"}", "{\"v\":1,\"p\":[", "hello", "{\"v\":1}\r", "   "};
    for (const char* l : lines) {
        char copy[64];
        size_t n = strlen(l);
        memcpy(copy, l, n + 1);
        (void)route::classify(copy, n);
        TEST_ASSERT_EQUAL_MEMORY(l, copy, n + 1);
    }
    std::string big(6000, 'x');
    big[0] = '{';
    std::string before = big;
    (void)route::classify(big.data(), big.size());
    TEST_ASSERT_TRUE(big == before);
}

// ---- length argument is honoured (no reliance on NUL) ----
static void test_len_is_honoured(void) {
    const char buf[] = "ping garbage";
    TEST_ASSERT_TRUE(route::classify(buf, 4) == route::Kind::Ping);
    TEST_ASSERT_TRUE(route::classify(buf, 0) == route::Kind::Empty);
    const char j[] = "{\"v\":1}{\"k\":1}";
    TEST_ASSERT_TRUE(route::classify(j, 7) == route::Kind::Ai);
}

// ---- Inspector B additions ----
static void test_ping_is_lowercase_only(void) {
    EXPECT(Feed, "PING");
    EXPECT(Feed, "Ping");
    EXPECT(Feed, "  PING\r");
}

static void test_non_brace_line_with_p_key_is_feed(void) {
    EXPECT(Feed, "\"p\":1");
    EXPECT(Feed, "garbage \"p\":1");
}

static void test_v_zero_and_null_are_ai(void) {
    EXPECT(Ai, "{\"v\":0}");
    EXPECT(Ai, "{\"v\":null}");
}

static void test_len_honoured_for_invalid_slice_and_only_space_cr_trimmed(void) {
    TEST_ASSERT_TRUE(route::classify("{bad \"p\":1", 5) == route::Kind::Feed);   // slice "{bad " has no "p":
    TEST_ASSERT_TRUE(route::classify("{bad \"p\":1", 11) == route::Kind::Ai);
    EXPECT(Feed, "	");
    EXPECT(Feed, "	ping");
}

static void test_quoted_p_without_colon_is_feed(void) {
    EXPECT(Feed, "{\"x\":\"p\"");
    EXPECT(Feed, "{\"x\":\"p\" ,");
    EXPECT(Feed, "{\"p\"");
}

// ---- Phase 4 (PHASE4.md §2, §11.12): Kind::Cmd ----
static void test_cmd_object_with_cm_no_k_v(void) {
    EXPECT(Cmd, "{\"cm\":\"wifi_status\"}");
    EXPECT(Cmd, "{\"cm\":\"wifi_set\",\"ssid\":\"a\",\"pass\":\"12345678\"}");
    EXPECT(Cmd, "{\"cm\":\"wifi_forget\"}\r");
    EXPECT(Cmd, "  {\"cm\":\"wifi_status\"}  \r");
    EXPECT(Cmd, "{\"ssid\":\"a\",\"cm\":\"wifi_set\"}");        // order irrelevant
    EXPECT(Cmd, "{\"cm\":5}");                                     // non-string still Cmd (-> cm err unknown)
    EXPECT(Cmd, "{\"cm\":null}");                                  // key present is what counts
}
static void test_cmd_value_named_cm_and_nested_before_cm(void) {
    EXPECT(Feed, "{\"x\":\"cm\"}");                                // "cm" as a value, not a key
    EXPECT(Feed, "{\"x\":\"cm\",\"y\":\"cm\"}");
    EXPECT(Cmd,  "{\"a\":{\"b\":1},\"cm\":\"wifi_status\"}");      // nested object before top-level cm
    EXPECT(Cmd,  "{\"a\":[1,{\"cm\":1}],\"cm\":\"wifi_status\"}");
}
static void test_cmd_with_k_or_v_follows_old_rules(void) {
    EXPECT(Feed, "{\"cm\":\"wifi_status\",\"k\":\"live\"}");
    EXPECT(Feed, "{\"k\":\"live\",\"cm\":\"x\"}");
    EXPECT(Ai,   "{\"cm\":\"wifi_status\",\"v\":1}");
    EXPECT(Ai,   "{\"v\":1,\"cm\":\"x\"}");
    EXPECT(Feed, "{\"cm\":\"x\",\"k\":1,\"v\":1}");            // k wins over v
}
static void test_cmd_only_top_level_cm_counts(void) {
    EXPECT(Feed, "{\"x\":{\"cm\":\"wifi_status\"}}");
    EXPECT(Feed, "{\"a\":[{\"cm\":1}]}");
    EXPECT(Feed, "{\"a\":\"\\\"cm\\\":1\"}");                    // text that merely looks like a key
    EXPECT(Feed, "{\"cmd\":\"x\"}");
    EXPECT(Feed, "{\"CM\":\"x\"}");
    EXPECT(Ai,   "{\"x\":{\"cm\":1},\"v\":1}");
}
static void test_cmd_must_be_valid_object(void) {
    EXPECT(Feed, "[{\"cm\":\"x\"}]");
    EXPECT(Feed, "\"cm\":\"x\"");
    EXPECT(Feed, "{\"cm\":\"wifi_status\"");                     // truncated, no "p":
    EXPECT(Feed, "{\"cm\":");
    EXPECT(Ai,   "{\"cm\":\"x\",\"p\":");                         // truncated with "p": keeps old Ai row
}
static void test_cmd_after_ping_and_ping_unchanged(void) {
    EXPECT(Ping, "ping");
    EXPECT(Ping, "  ping\r");
    EXPECT(Feed, "cm");
    EXPECT(Feed, "cm wifi_status");
    EXPECT(Empty, " ");
}
static void test_cmd_long_line_still_cmd(void) {
    // too_long (>= 4096) is the dispatcher's decision, classify still says Cmd
    std::string s = "{\"cm\":\"wifi_set\",\"ssid\":\"";
    s.append(5000, 'a');
    s += "\"}";
    TEST_ASSERT_TRUE(route::classify(s.data(), s.size()) == route::Kind::Cmd);
}
static void test_cmd_classify_does_not_modify_buffer(void) {
    char b[] = "{\"cm\":\"wifi_set\",\"ssid\":\"a\",\"pass\":\"12345678\"}\r";
    char c[sizeof b];
    memcpy(c, b, sizeof b);
    (void)route::classify(b, strlen(b));
    TEST_ASSERT_EQUAL_MEMORY(c, b, sizeof b);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_empty);
    RUN_TEST(test_ping);
    RUN_TEST(test_ping_must_match_whole_token);
    RUN_TEST(test_not_json_is_feed);
    RUN_TEST(test_valid_json_with_k_is_feed);
    RUN_TEST(test_valid_json_v_without_k_is_ai);
    RUN_TEST(test_valid_json_without_k_and_v_is_feed);
    RUN_TEST(test_only_top_level_keys_count);
    RUN_TEST(test_bad_json_with_p_is_ai);
    RUN_TEST(test_bad_json_without_p_is_feed);
    RUN_TEST(test_arduinojson_lenient_forms_follow_valid_rows);
    RUN_TEST(test_p_text_must_be_quoted_key);
    RUN_TEST(test_6kb_minute_line_is_feed);
    RUN_TEST(test_long_ai_line_still_classified_ai);
    RUN_TEST(test_classify_does_not_modify_buffer);
    RUN_TEST(test_len_is_honoured);
    RUN_TEST(test_ping_is_lowercase_only);
    RUN_TEST(test_non_brace_line_with_p_key_is_feed);
    RUN_TEST(test_v_zero_and_null_are_ai);
    RUN_TEST(test_len_honoured_for_invalid_slice_and_only_space_cr_trimmed);
    RUN_TEST(test_quoted_p_without_colon_is_feed);
    RUN_TEST(test_cmd_object_with_cm_no_k_v);
    RUN_TEST(test_cmd_value_named_cm_and_nested_before_cm);
    RUN_TEST(test_cmd_with_k_or_v_follows_old_rules);
    RUN_TEST(test_cmd_only_top_level_cm_counts);
    RUN_TEST(test_cmd_must_be_valid_object);
    RUN_TEST(test_cmd_after_ping_and_ping_unchanged);
    RUN_TEST(test_cmd_long_line_still_cmd);
    RUN_TEST(test_cmd_classify_does_not_modify_buffer);
    return UNITY_END();
}
