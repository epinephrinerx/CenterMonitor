// test/test_wifictl/test_wifictl.cpp
// Test Author — Phase 4, docs/specs/PHASE4.md §2, §4, §5, §11 (§11 overrides §1-§7).
// Oracle written from the spec only (lib/wifictl was not read).
//
// ASSUMED C++ API (spec leaves it open; most literal choice) — namespace wifictl, header "wifictl.h":
//   enum class Kind { Set, Status, Forget, Unknown, BadArgs };   struct Cmd { Kind kind; };
//   Cmd parseCmd(const char* line, size_t len, char* ssid, size_t ssidCap, char* pass, size_t passCap);
//       caps include the NUL terminator (ssid 32 bytes needs cap 33; pass 63 needs cap 64).
//   enum class State { Unset, Connecting, Connected, Failed, Portal };
//   enum class Result { None, Connected, Failed };    // the one-shot "cm wifi connected|failed" after wifi_set
//   class Link {
//     State state() const;
//     void begin(bool hasStored, uint32_t now);       // boot: stored -> Connecting, else Unset
//     bool set(uint32_t now);                         // wifi_set; false = busy (Portal), state unchanged
//     void connected(uint32_t now);  void error(uint32_t now);  void lost(uint32_t now);
//     void forget(uint32_t now);                      // any state -> Unset (closes portal too)
//     void enterPortal(uint32_t now, bool hasStored); // Setup mode button
//     void cancelPortal(uint32_t now);                // Cancel button
//     void portalSucceeded(uint32_t now);             // portal save connected; AP closes 10 s later via tick
//     void tick(uint32_t now);                        // drives 20 s / 30 s / 5 min / 10 s timers
//     Result takeResult();                            // returns pending result once, then None
//   };
//   enum class PageHit { None, Setup, Forget };  PageHit pageHit(int x, int y);
//   enum class SetupHit { None, Cancel };        SetupHit setupHit(int x, int y);
// Timer boundaries: only the unambiguous sides are asserted (T-1 ms still waiting, T+1 ms fired).
#include <unity.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <string>

#include "wifictl.h"

using namespace wifictl;

void setUp(void) {}
void tearDown(void) {}

// ======================== parseCmd ========================
static char SS[128], PW[128];

static Cmd P(const std::string& s, size_t ssCap = sizeof(SS), size_t pwCap = sizeof(PW)) {
    memset(SS, 'Z', sizeof SS); memset(PW, 'Z', sizeof PW);
    return parseCmd(s.data(), s.size(), SS, ssCap, PW, pwCap);
}
#define KIND(s, k) TEST_ASSERT_TRUE_MESSAGE(P(s).kind == Kind::k, "parseCmd(" #s ") != " #k)

static std::string setJson(const std::string& ssid, const std::string& pass) {
    return "{\"cm\":\"wifi_set\",\"ssid\":\"" + ssid + "\",\"pass\":\"" + pass + "\"}";
}

static void test_parse_set_ok(void) {
    Cmd c = P("{\"cm\":\"wifi_set\",\"ssid\":\"Home Net\",\"pass\":\"hunter2hunter2\"}");
    TEST_ASSERT_TRUE(c.kind == Kind::Set);
    TEST_ASSERT_EQUAL_STRING("Home Net", SS);
    TEST_ASSERT_EQUAL_STRING("hunter2hunter2", PW);
}
static void test_parse_set_trailing_cr_and_spaces(void) {
    TEST_ASSERT_TRUE(P(setJson("a", "12345678") + "\r").kind == Kind::Set);
    TEST_ASSERT_TRUE(P("  " + setJson("a", "12345678") + "  \r").kind == Kind::Set);
}
static void test_parse_set_key_order_and_extra_keys(void) {
    Cmd c = P("{\"pass\":\"12345678\",\"x\":1,\"ssid\":\"n\",\"cm\":\"wifi_set\"}");
    TEST_ASSERT_TRUE(c.kind == Kind::Set);
    TEST_ASSERT_EQUAL_STRING("n", SS);
    TEST_ASSERT_EQUAL_STRING("12345678", PW);
}
static void test_parse_set_missing_pass_is_open_network(void) {
    Cmd c = P("{\"cm\":\"wifi_set\",\"ssid\":\"Cafe\"}");
    TEST_ASSERT_TRUE(c.kind == Kind::Set);
    TEST_ASSERT_EQUAL_STRING("Cafe", SS);
    TEST_ASSERT_EQUAL_STRING("", PW);
}
static void test_parse_set_empty_pass_is_open_network(void) {
    Cmd c = P(setJson("Cafe", ""));
    TEST_ASSERT_TRUE(c.kind == Kind::Set);
    TEST_ASSERT_EQUAL_STRING("", PW);
}
static void test_parse_ssid_length_bounds(void) {
    KIND(setJson("", "12345678"), BadArgs);                       // 0
    TEST_ASSERT_TRUE(P(setJson("a", "12345678")).kind == Kind::Set);                 // 1
    TEST_ASSERT_TRUE(P(setJson(std::string(32, 's'), "12345678")).kind == Kind::Set); // 32
    TEST_ASSERT_EQUAL_STRING(std::string(32, 's').c_str(), SS);
    TEST_ASSERT_TRUE(P(setJson(std::string(33, 's'), "12345678")).kind == Kind::BadArgs); // 33
    TEST_ASSERT_TRUE(P(setJson(std::string(200, 's'), "12345678")).kind == Kind::BadArgs);
}
static void test_parse_ssid_length_is_bytes_not_chars(void) {
    std::string t10, t11;
    for (int i = 0; i < 10; ++i) t10 += "\xE0\xB8\x81";   // U+0E01 x10 = 30 bytes
    for (int i = 0; i < 11; ++i) t11 += "\xE0\xB8\x81";   // 33 bytes
    TEST_ASSERT_TRUE(P(setJson(t10, "")).kind == Kind::Set);
    TEST_ASSERT_TRUE(P(setJson(t11, "")).kind == Kind::BadArgs);
    std::string t10a = t10 + "ab";                         // 32 bytes exactly
    TEST_ASSERT_TRUE(P(setJson(t10a, "")).kind == Kind::Set);
    TEST_ASSERT_TRUE(P(setJson(t10a + "c", "")).kind == Kind::BadArgs);
}
static void test_parse_pass_length_bounds(void) {
    KIND(setJson("n", "1"), BadArgs);
    KIND(setJson("n", "1234567"), BadArgs);                  // 7
    TEST_ASSERT_TRUE(P(setJson("n", "12345678")).kind == Kind::Set);             // 8
    TEST_ASSERT_TRUE(P(setJson("n", std::string(63, 'p'))).kind == Kind::Set);   // 63
    TEST_ASSERT_EQUAL_STRING(std::string(63, 'p').c_str(), PW);
    TEST_ASSERT_TRUE(P(setJson("n", std::string(64, 'p'))).kind == Kind::BadArgs); // 64
}
static void test_parse_non_string_args_are_bad(void) {
    KIND("{\"cm\":\"wifi_set\",\"ssid\":5,\"pass\":\"12345678\"}", BadArgs);
    KIND("{\"cm\":\"wifi_set\",\"ssid\":null,\"pass\":\"12345678\"}", BadArgs);
    KIND("{\"cm\":\"wifi_set\",\"ssid\":[\"a\"],\"pass\":\"12345678\"}", BadArgs);
    KIND("{\"cm\":\"wifi_set\",\"ssid\":\"a\",\"pass\":12345678}", BadArgs);
    KIND("{\"cm\":\"wifi_set\",\"ssid\":\"a\",\"pass\":true}", BadArgs);
    KIND("{\"cm\":\"wifi_set\",\"ssid\":\"a\",\"pass\":{}}", BadArgs);
    KIND("{\"cm\":\"wifi_set\"}", BadArgs);                  // ssid missing
    KIND("{\"cm\":\"wifi_set\",\"pass\":\"12345678\"}", BadArgs);
}
static void test_parse_control_chars_are_bad(void) {
    KIND("{\"cm\":\"wifi_set\",\"ssid\":\"a\\nb\",\"pass\":\"12345678\"}", BadArgs);
    KIND("{\"cm\":\"wifi_set\",\"ssid\":\"a\\u0001b\",\"pass\":\"12345678\"}", BadArgs);
    KIND("{\"cm\":\"wifi_set\",\"ssid\":\"a\\tb\",\"pass\":\"12345678\"}", BadArgs);
    KIND("{\"cm\":\"wifi_set\",\"ssid\":\"ab\",\"pass\":\"1234\\r5678\"}", BadArgs);
    KIND("{\"cm\":\"wifi_set\",\"ssid\":\"ab\",\"pass\":\"1234\\u001f5678\"}", BadArgs);
    // 0x20 (space) and 0x7F are not < 0x20 -> allowed
    TEST_ASSERT_TRUE(P("{\"cm\":\"wifi_set\",\"ssid\":\" a \",\"pass\":\"1234 5678\"}").kind == Kind::Set);
    TEST_ASSERT_TRUE(P("{\"cm\":\"wifi_set\",\"ssid\":\"a\\u007fb\",\"pass\":\"12345678\"}").kind == Kind::Set);
}
static void test_parse_caps_too_small_are_bad(void) {
    // caps include NUL: 8-byte ssid needs 9
    TEST_ASSERT_TRUE(P(setJson("12345678", "abcdefgh"), 9, 9).kind == Kind::Set);
    TEST_ASSERT_TRUE(P(setJson("12345678", "abcdefgh"), 8, 9).kind == Kind::BadArgs);
    TEST_ASSERT_TRUE(P(setJson("12345678", "abcdefgh"), 9, 8).kind == Kind::BadArgs);
    TEST_ASSERT_TRUE(P(setJson("12345678", "abcdefgh"), 1, 1).kind == Kind::BadArgs);
    TEST_ASSERT_TRUE(P(setJson("12345678", "abcdefgh"), 0, 0).kind == Kind::BadArgs);
    // open network needs only cap 1 for pass
    TEST_ASSERT_TRUE(P(setJson("n", ""), 2, 1).kind == Kind::Set);
    // max-size values need 33 / 64
    TEST_ASSERT_TRUE(P(setJson(std::string(32, 's'), std::string(63, 'p')), 33, 64).kind == Kind::Set);
    TEST_ASSERT_TRUE(P(setJson(std::string(32, 's'), std::string(63, 'p')), 32, 64).kind == Kind::BadArgs);
    TEST_ASSERT_TRUE(P(setJson(std::string(32, 's'), std::string(63, 'p')), 33, 63).kind == Kind::BadArgs);
}
static void test_parse_status_forget(void) {
    KIND("{\"cm\":\"wifi_status\"}", Status);
    KIND("{\"cm\":\"wifi_status\"}\r", Status);
    KIND("  {\"cm\":\"wifi_status\",\"x\":1}  ", Status);
    KIND("{\"cm\":\"wifi_forget\"}", Forget);
    KIND("{\"cm\":\"wifi_forget\"}\r", Forget);
}
static void test_parse_unknown(void) {
    KIND("{\"cm\":\"reboot\"}", Unknown);
    KIND("{\"cm\":\"\"}", Unknown);
    KIND("{\"cm\":\"WIFI_STATUS\"}", Unknown);                // case-sensitive
    KIND("{\"cm\":\"wifi_status \"}", Unknown);
    KIND("{\"cm\":\"wifi\"}", Unknown);
    KIND("{\"cm\":5}", Unknown);
    KIND("{\"cm\":null}", Unknown);
    KIND("{\"cm\":[\"wifi_status\"]}", Unknown);
    KIND("{\"cm\":{\"wifi_status\":1}}", Unknown);
    KIND("{\"cm\":true}", Unknown);
}
static void test_parse_len_honoured(void) {
    std::string s = setJson("a", "12345678") + "garbage";
    Cmd c = parseCmd(s.data(), setJson("a", "12345678").size(), SS, sizeof SS, PW, sizeof PW);
    TEST_ASSERT_TRUE(c.kind == Kind::Set);
}

// ======================== Link ========================
static const uint32_t S20 = 20000, S30 = 30000, M5 = 300000, S10 = 10000;

static Link fresh(void) { Link l; l.begin(false, 0); return l; }

static void test_link_boot_state(void) {
    Link a; a.begin(false, 0);
    TEST_ASSERT_TRUE(a.state() == State::Unset);
    Link b; b.begin(true, 0);
    TEST_ASSERT_TRUE(b.state() == State::Connecting);
    TEST_ASSERT_TRUE(b.takeResult() == Result::None);       // boot auto-connect sends no cm
}
static void test_link_unset_set_connecting_ok_connected(void) {
    Link l = fresh();
    TEST_ASSERT_TRUE(l.set(1000));
    TEST_ASSERT_TRUE(l.state() == State::Connecting);
    l.connected(2000);
    TEST_ASSERT_TRUE(l.state() == State::Connected);
    TEST_ASSERT_TRUE(l.takeResult() == Result::Connected);
    TEST_ASSERT_TRUE(l.takeResult() == Result::None);       // once only
}
static void test_link_connecting_error_failed_one_result(void) {
    Link l = fresh();
    l.set(1000);
    l.error(1500);
    TEST_ASSERT_TRUE(l.state() == State::Failed);
    TEST_ASSERT_TRUE(l.takeResult() == Result::Failed);
    TEST_ASSERT_TRUE(l.takeResult() == Result::None);
}
static void test_link_connecting_timeout_20s_boundary(void) {
    Link l = fresh();
    const uint32_t t0 = 5000;
    l.set(t0);
    l.tick(t0 + S20 - 1);
    TEST_ASSERT_TRUE(l.state() == State::Connecting);
    TEST_ASSERT_TRUE(l.takeResult() == Result::None);
    l.tick(t0 + S20 + 1);
    TEST_ASSERT_TRUE(l.state() == State::Failed);
    TEST_ASSERT_TRUE(l.takeResult() == Result::Failed);
}
static void test_link_timeout_counts_from_entering_connecting(void) {
    Link l = fresh();
    l.tick(100000);                                          // idle ticks change nothing
    TEST_ASSERT_TRUE(l.state() == State::Unset);
    l.set(100000);
    l.tick(100000 + S20 - 1);
    TEST_ASSERT_TRUE(l.state() == State::Connecting);
}
static void test_link_millis_wrap(void) {
    Link l; l.begin(true, 0);
    const uint32_t t0 = 0xFFFFFF00u;
    l.set(t0);
    l.tick(t0 + S20 - 1);                                    // wraps past 0
    TEST_ASSERT_TRUE(l.state() == State::Connecting);
    l.tick(t0 + S20 + 1);
    TEST_ASSERT_TRUE(l.state() == State::Failed);
    // failed -> connecting after 30 s, also across wrap
    const uint32_t tf = t0 + S20 + 1;
    l.tick(tf + S30 - 1);
    TEST_ASSERT_TRUE(l.state() == State::Failed);
    l.tick(tf + S30 + 1);
    TEST_ASSERT_TRUE(l.state() == State::Connecting);
}
static void test_link_failed_retry_after_30s_no_cm(void) {
    Link l; l.begin(true, 0);
    l.set(0);
    l.error(1000);
    (void)l.takeResult();
    l.tick(1000 + S30 - 1);
    TEST_ASSERT_TRUE(l.state() == State::Failed);
    l.tick(1000 + S30 + 1);
    TEST_ASSERT_TRUE(l.state() == State::Connecting);
    TEST_ASSERT_TRUE(l.takeResult() == Result::None);        // retry is silent
    // retry fails again via 20 s timeout: still silent, back to Failed
    l.tick(1000 + S30 + 1 + S20 + 1);
    TEST_ASSERT_TRUE(l.state() == State::Failed);
    TEST_ASSERT_TRUE(l.takeResult() == Result::None);
}
static void test_link_failed_retry_success_is_silent(void) {
    Link l; l.begin(true, 0);
    l.set(0); l.error(10); (void)l.takeResult();
    l.tick(10 + S30 + 1);
    l.connected(10 + S30 + 500);
    TEST_ASSERT_TRUE(l.state() == State::Connected);
    TEST_ASSERT_TRUE(l.takeResult() == Result::None);        // no wifi_set pending -> no cm
}
static void test_link_boot_stored_connect_is_silent(void) {
    Link l; l.begin(true, 0);
    l.connected(3000);
    TEST_ASSERT_TRUE(l.state() == State::Connected);
    TEST_ASSERT_TRUE(l.takeResult() == Result::None);
    Link m; m.begin(true, 0);
    m.error(3000);
    TEST_ASSERT_TRUE(m.state() == State::Failed);
    TEST_ASSERT_TRUE(m.takeResult() == Result::None);
}
static void test_link_connected_lost_goes_connecting_then_20s_failed(void) {
    Link l; l.begin(true, 0);
    l.connected(1000);
    l.lost(50000);
    TEST_ASSERT_TRUE(l.state() == State::Connecting);
    l.tick(50000 + S20 - 1);
    TEST_ASSERT_TRUE(l.state() == State::Connecting);
    l.tick(50000 + S20 + 1);
    TEST_ASSERT_TRUE(l.state() == State::Failed);
    TEST_ASSERT_TRUE(l.takeResult() == Result::None);
    // and a lost link that reconnects is silent
    Link m; m.begin(true, 0);
    m.connected(10); m.lost(100); m.connected(900);
    TEST_ASSERT_TRUE(m.state() == State::Connected);
    TEST_ASSERT_TRUE(m.takeResult() == Result::None);
}
static void test_link_set_allowed_in_every_state_but_portal(void) {
    {   Link l = fresh();                                     // unset
        TEST_ASSERT_TRUE(l.set(0)); TEST_ASSERT_TRUE(l.state() == State::Connecting); }
    {   Link l = fresh(); l.set(0);                           // connecting
        TEST_ASSERT_TRUE(l.set(100)); TEST_ASSERT_TRUE(l.state() == State::Connecting); }
    {   Link l = fresh(); l.set(0); l.connected(10);          // connected
        TEST_ASSERT_TRUE(l.set(100)); TEST_ASSERT_TRUE(l.state() == State::Connecting); }
    {   Link l = fresh(); l.set(0); l.error(10);              // failed
        TEST_ASSERT_TRUE(l.set(100)); TEST_ASSERT_TRUE(l.state() == State::Connecting); }
}
static void test_link_set_restarts_20s_timer(void) {
    Link l = fresh();
    l.set(0);
    l.set(15000);
    l.tick(15000 + S20 - 1);
    TEST_ASSERT_TRUE(l.state() == State::Connecting);
    l.tick(15000 + S20 + 1);
    TEST_ASSERT_TRUE(l.state() == State::Failed);
}
static void test_link_set_busy_in_portal(void) {
    Link l = fresh();
    l.enterPortal(0, false);
    TEST_ASSERT_TRUE(l.state() == State::Portal);
    TEST_ASSERT_FALSE(l.set(100));
    TEST_ASSERT_TRUE(l.state() == State::Portal);
    TEST_ASSERT_TRUE(l.takeResult() == Result::None);        // busy does not queue a result
}
static void test_link_one_result_per_wifi_set(void) {
    Link l = fresh();
    l.set(0); l.connected(100);
    TEST_ASSERT_TRUE(l.takeResult() == Result::Connected);
    l.lost(1000); l.connected(1500);                         // reconnect silent
    TEST_ASSERT_TRUE(l.takeResult() == Result::None);
    l.set(2000); l.error(2100);                              // second set -> its own result
    TEST_ASSERT_TRUE(l.takeResult() == Result::Failed);
    TEST_ASSERT_TRUE(l.takeResult() == Result::None);
}
static void test_link_forget_every_state(void) {
    {   Link l = fresh(); l.forget(10); TEST_ASSERT_TRUE(l.state() == State::Unset); }
    {   Link l = fresh(); l.set(0); l.forget(10); TEST_ASSERT_TRUE(l.state() == State::Unset); }
    {   Link l = fresh(); l.set(0); l.connected(5); l.forget(10); TEST_ASSERT_TRUE(l.state() == State::Unset); }
    {   Link l = fresh(); l.set(0); l.error(5); l.forget(10); TEST_ASSERT_TRUE(l.state() == State::Unset); }
    {   Link l = fresh(); l.enterPortal(0, true); l.forget(10); TEST_ASSERT_TRUE(l.state() == State::Unset); }
}
static void test_link_forget_cancels_timers_and_pending_result(void) {
    Link l = fresh();
    l.set(0);
    l.forget(100);
    l.tick(100 + S20 + 1000);
    TEST_ASSERT_TRUE(l.state() == State::Unset);
    TEST_ASSERT_TRUE(l.takeResult() == Result::None);
    Link f = fresh(); f.set(0); f.error(5); (void)f.takeResult(); f.forget(10);
    f.tick(10 + S30 + 1000);
    TEST_ASSERT_TRUE(f.state() == State::Unset);             // no 30 s retry after forget
}
static void test_link_portal_timeout_5min_with_stored(void) {
    Link l; l.begin(true, 0);
    l.connected(10);
    const uint32_t t0 = 1000;
    l.enterPortal(t0, true);
    l.tick(t0 + M5 - 1);
    TEST_ASSERT_TRUE(l.state() == State::Portal);
    l.tick(t0 + M5 + 1);
    TEST_ASSERT_TRUE(l.state() == State::Connecting);
    TEST_ASSERT_TRUE(l.takeResult() == Result::None);
}
static void test_link_portal_timeout_5min_without_stored(void) {
    Link l = fresh();
    l.enterPortal(0, false);
    l.tick(M5 - 1);
    TEST_ASSERT_TRUE(l.state() == State::Portal);
    l.tick(M5 + 1);
    TEST_ASSERT_TRUE(l.state() == State::Unset);
}
static void test_link_portal_timeout_wrap(void) {
    Link l = fresh();
    const uint32_t t0 = 0xFFFF0000u;
    l.enterPortal(t0, false);
    l.tick(t0 + M5 - 1);
    TEST_ASSERT_TRUE(l.state() == State::Portal);
    l.tick(t0 + M5 + 1);
    TEST_ASSERT_TRUE(l.state() == State::Unset);
}
static void test_link_portal_cancel(void) {
    Link a = fresh(); a.enterPortal(0, false); a.cancelPortal(50);
    TEST_ASSERT_TRUE(a.state() == State::Unset);
    Link b; b.begin(true, 0); b.enterPortal(0, true); b.cancelPortal(50);
    TEST_ASSERT_TRUE(b.state() == State::Connecting);
    TEST_ASSERT_TRUE(b.takeResult() == Result::None);
    // after leaving the portal wifi_set works again
    TEST_ASSERT_TRUE(a.set(100));
}
static void test_link_portal_exit_to_connecting_restarts_20s(void) {
    Link l; l.begin(true, 0);
    l.enterPortal(0, true);
    l.cancelPortal(40000);
    l.tick(40000 + S20 - 1);
    TEST_ASSERT_TRUE(l.state() == State::Connecting);
    l.tick(40000 + S20 + 1);
    TEST_ASSERT_TRUE(l.state() == State::Failed);
}
static void test_link_portal_success_closes_after_10s(void) {
    Link l = fresh();
    l.enterPortal(0, false);
    l.portalSucceeded(60000);
    l.tick(60000 + S10 - 1);
    TEST_ASSERT_TRUE(l.state() == State::Portal);
    l.tick(60000 + S10 + 1);
    TEST_ASSERT_TRUE(l.state() == State::Connected);
}

// ======================== pageHit (§5, §11.11) ========================
// PHASE12 §4.5: buttons y 178-221 (x unchanged: Setup 8-155, Forget 164-311); slack 3 px inclusive -> y 175-224.
static void test_pagehit_setup_inside_and_edges(void) {
    TEST_ASSERT_TRUE(pageHit(80, 200) == PageHit::Setup);
    TEST_ASSERT_TRUE(pageHit(8, 178) == PageHit::Setup);
    TEST_ASSERT_TRUE(pageHit(155, 221) == PageHit::Setup);
    TEST_ASSERT_TRUE(pageHit(5, 175) == PageHit::Setup);        // slack corners
    TEST_ASSERT_TRUE(pageHit(158, 175) == PageHit::Setup);
    TEST_ASSERT_TRUE(pageHit(5, 224) == PageHit::Setup);
    TEST_ASSERT_TRUE(pageHit(158, 224) == PageHit::Setup);
}
static void test_pagehit_setup_just_outside(void) {
    TEST_ASSERT_TRUE(pageHit(4, 200) == PageHit::None);
    TEST_ASSERT_TRUE(pageHit(80, 174) == PageHit::None);
    TEST_ASSERT_TRUE(pageHit(80, 225) == PageHit::None);
    TEST_ASSERT_TRUE(pageHit(4, 175) == PageHit::None);
    TEST_ASSERT_TRUE(pageHit(158, 225) == PageHit::None);
}
static void test_pagehit_forget_inside_and_edges(void) {
    TEST_ASSERT_TRUE(pageHit(240, 200) == PageHit::Forget);
    TEST_ASSERT_TRUE(pageHit(164, 178) == PageHit::Forget);
    TEST_ASSERT_TRUE(pageHit(311, 221) == PageHit::Forget);
    TEST_ASSERT_TRUE(pageHit(161, 175) == PageHit::Forget);
    TEST_ASSERT_TRUE(pageHit(314, 175) == PageHit::Forget);
    TEST_ASSERT_TRUE(pageHit(161, 224) == PageHit::Forget);
    TEST_ASSERT_TRUE(pageHit(314, 224) == PageHit::Forget);
}
static void test_pagehit_forget_just_outside(void) {
    TEST_ASSERT_TRUE(pageHit(315, 200) == PageHit::None);
    TEST_ASSERT_TRUE(pageHit(240, 174) == PageHit::None);
    TEST_ASSERT_TRUE(pageHit(240, 225) == PageHit::None);
    TEST_ASSERT_TRUE(pageHit(160, 200) == PageHit::None);       // gap 159-160
    TEST_ASSERT_TRUE(pageHit(159, 200) == PageHit::None);
}
static void test_pagehit_gap_and_elsewhere(void) {
    for (int y = 175; y <= 224; y += 7) {
        TEST_ASSERT_TRUE(pageHit(159, y) == PageHit::None);
        TEST_ASSERT_TRUE(pageHit(160, y) == PageHit::None);
    }
    TEST_ASSERT_TRUE(pageHit(0, 0) == PageHit::None);
    TEST_ASSERT_TRUE(pageHit(160, 100) == PageHit::None);
    TEST_ASSERT_TRUE(pageHit(-1, -1) == PageHit::None);
    TEST_ASSERT_TRUE(pageHit(1000, 200) == PageHit::None);
    TEST_ASSERT_TRUE(pageHit(80, 1000) == PageHit::None);
}
static void test_sethit_cancel(void) {
    TEST_ASSERT_TRUE(setupHit(160, 200) == SetupHit::Cancel);
    TEST_ASSERT_TRUE(setupHit(8, 178) == SetupHit::Cancel);
    TEST_ASSERT_TRUE(setupHit(311, 221) == SetupHit::Cancel);
    TEST_ASSERT_TRUE(setupHit(5, 175) == SetupHit::Cancel);
    TEST_ASSERT_TRUE(setupHit(314, 175) == SetupHit::Cancel);
    TEST_ASSERT_TRUE(setupHit(5, 224) == SetupHit::Cancel);
    TEST_ASSERT_TRUE(setupHit(314, 224) == SetupHit::Cancel);
    TEST_ASSERT_TRUE(setupHit(159, 200) == SetupHit::Cancel);   // no gap: one wide button
    TEST_ASSERT_TRUE(setupHit(160, 200) == SetupHit::Cancel);
}
static void test_sethit_outside(void) {
    TEST_ASSERT_TRUE(setupHit(4, 200) == SetupHit::None);
    TEST_ASSERT_TRUE(setupHit(315, 200) == SetupHit::None);
    TEST_ASSERT_TRUE(setupHit(160, 174) == SetupHit::None);
    TEST_ASSERT_TRUE(setupHit(160, 225) == SetupHit::None);
    TEST_ASSERT_TRUE(setupHit(0, 0) == SetupHit::None);         // no header on this page
    TEST_ASSERT_TRUE(setupHit(10, 10) == SetupHit::None);
    TEST_ASSERT_TRUE(setupHit(-1, 200) == SetupHit::None);
}

static void test_parse_pass_null_is_bad_only_omitted_is_open(void) {
    KIND("{\"cm\":\"wifi_set\",\"ssid\":\"a\",\"pass\":null}", BadArgs);
    TEST_ASSERT_TRUE(P("{\"cm\":\"wifi_set\",\"ssid\":\"a\"}").kind == Kind::Set);
}
static void test_parse_embedded_nul_is_bad(void) {
    KIND("{\"cm\":\"wifi_set\",\"ssid\":\"a\u0000b\",\"pass\":\"12345678\"}", BadArgs);
    KIND("{\"cm\":\"wifi_set\",\"ssid\":\"ab\",\"pass\":\"1234\u00005678\"}", BadArgs);
    KIND("{\"cm\":\"wifi_set\",\"ssid\":\"\u0000\",\"pass\":\"12345678\"}", BadArgs);
    // same cases with the JSON escape: the line holds the 6 chars backslash-u-0-0-0-0
    KIND("{\"cm\":\"wifi_set\",\"ssid\":\"a\\u0000b\",\"pass\":\"12345678\"}", BadArgs);
    KIND("{\"cm\":\"wifi_set\",\"ssid\":\"ab\",\"pass\":\"1234\\u00005678\"}", BadArgs);
    KIND("{\"cm\":\"wifi_set\",\"ssid\":\"\\u0000\",\"pass\":\"12345678\"}", BadArgs);
}
static void test_parse_no_cm_string_is_never_set(void) {
    const char* l[] = {"{", "[]", "{}", "", "x", "{\"ssid\":\"a\",\"pass\":\"12345678\"}"};
    for (const char* s : l) {
        Cmd c = parseCmd(s, strlen(s), SS, sizeof SS, PW, sizeof PW);
        TEST_ASSERT_TRUE(c.kind != Kind::Set);
        TEST_ASSERT_TRUE(c.kind == Kind::Unknown || c.kind == Kind::BadArgs);
    }
}
static void test_link_portal_ops_outside_portal_are_noops(void) {
    for (int st = 0; st < 4; ++st) {
        Link l = fresh();
        if (st >= 1) l.set(0);
        if (st == 2) l.connected(10);
        if (st == 3) l.error(10);
        if (st == 3) (void)l.takeResult();
        if (st == 2) (void)l.takeResult();
        State before = l.state();
        l.cancelPortal(100);
        TEST_ASSERT_TRUE(l.state() == before);
        l.portalSucceeded(200);
        TEST_ASSERT_TRUE(l.state() == before);
        l.tick(200 + S10 + 1);                                    // no phantom 10 s close
        TEST_ASSERT_TRUE(l.takeResult() == Result::None || before == State::Connecting);
    }
    Link u = fresh(); u.portalSucceeded(0);
    TEST_ASSERT_TRUE(u.state() == State::Unset);
    TEST_ASSERT_TRUE(u.takeResult() == Result::None);
    Link c = fresh(); c.set(0); c.connected(5); (void)c.takeResult();
    c.cancelPortal(10);
    TEST_ASSERT_TRUE(c.state() == State::Connected);
    TEST_ASSERT_TRUE(c.takeResult() == Result::None);
}
static void test_link_portal_success_has_no_result(void) {
    Link l = fresh();
    l.enterPortal(0, false);
    l.portalSucceeded(1000);
    TEST_ASSERT_TRUE(l.takeResult() == Result::None);
    l.tick(1000 + S10 + 1);
    TEST_ASSERT_TRUE(l.takeResult() == Result::None);
}
static void test_link_portal_success_late_not_preempted_by_5min(void) {
    Link l = fresh();
    l.enterPortal(0, true);
    l.portalSucceeded(295000);
    l.tick(300500);                                              // 5-min mark passed
    TEST_ASSERT_TRUE(l.state() == State::Portal);
    l.tick(295000 + S10 - 1);
    TEST_ASSERT_TRUE(l.state() == State::Portal);
    l.tick(295000 + S10 + 1);
    TEST_ASSERT_TRUE(l.state() == State::Connected);
}

static void test_link_failed_with_nothing_stored_never_retries(void) {
    // §11.16: failed with no credentials in NVS -> stays Failed (no 30 s retry)
    Link l; l.begin(false, 0);
    l.set(1000);                       // wifi_set trial; nothing stored yet (§11.2)
    l.error(2000);
    TEST_ASSERT_TRUE(l.state() == State::Failed);
    TEST_ASSERT_TRUE(l.takeResult() == Result::Failed);
    l.tick(2000 + S30 + 1);
    TEST_ASSERT_TRUE(l.state() == State::Failed);
    l.tick(2000 + 10 * S30);
    TEST_ASSERT_TRUE(l.state() == State::Failed);
    TEST_ASSERT_TRUE(l.takeResult() == Result::None);
    // 20 s timeout path too
    Link m; m.begin(false, 0);
    m.set(0);
    m.tick(S20 + 1);
    TEST_ASSERT_TRUE(m.state() == State::Failed);
    m.tick(S20 + 1 + S30 + 1);
    TEST_ASSERT_TRUE(m.state() == State::Failed);
    // a new wifi_set still works from there
    TEST_ASSERT_TRUE(m.set(500000));
    TEST_ASSERT_TRUE(m.state() == State::Connecting);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_parse_set_ok);
    RUN_TEST(test_parse_set_trailing_cr_and_spaces);
    RUN_TEST(test_parse_set_key_order_and_extra_keys);
    RUN_TEST(test_parse_set_missing_pass_is_open_network);
    RUN_TEST(test_parse_set_empty_pass_is_open_network);
    RUN_TEST(test_parse_ssid_length_bounds);
    RUN_TEST(test_parse_ssid_length_is_bytes_not_chars);
    RUN_TEST(test_parse_pass_length_bounds);
    RUN_TEST(test_parse_non_string_args_are_bad);
    RUN_TEST(test_parse_control_chars_are_bad);
    RUN_TEST(test_parse_caps_too_small_are_bad);
    RUN_TEST(test_parse_status_forget);
    RUN_TEST(test_parse_unknown);
    RUN_TEST(test_parse_len_honoured);
    RUN_TEST(test_link_boot_state);
    RUN_TEST(test_link_unset_set_connecting_ok_connected);
    RUN_TEST(test_link_connecting_error_failed_one_result);
    RUN_TEST(test_link_connecting_timeout_20s_boundary);
    RUN_TEST(test_link_timeout_counts_from_entering_connecting);
    RUN_TEST(test_link_millis_wrap);
    RUN_TEST(test_link_failed_retry_after_30s_no_cm);
    RUN_TEST(test_link_failed_retry_success_is_silent);
    RUN_TEST(test_link_boot_stored_connect_is_silent);
    RUN_TEST(test_link_connected_lost_goes_connecting_then_20s_failed);
    RUN_TEST(test_link_set_allowed_in_every_state_but_portal);
    RUN_TEST(test_link_set_restarts_20s_timer);
    RUN_TEST(test_link_set_busy_in_portal);
    RUN_TEST(test_link_one_result_per_wifi_set);
    RUN_TEST(test_link_forget_every_state);
    RUN_TEST(test_link_forget_cancels_timers_and_pending_result);
    RUN_TEST(test_link_portal_timeout_5min_with_stored);
    RUN_TEST(test_link_portal_timeout_5min_without_stored);
    RUN_TEST(test_link_portal_timeout_wrap);
    RUN_TEST(test_link_portal_cancel);
    RUN_TEST(test_link_portal_exit_to_connecting_restarts_20s);
    RUN_TEST(test_link_portal_success_closes_after_10s);
    RUN_TEST(test_parse_pass_null_is_bad_only_omitted_is_open);
    RUN_TEST(test_parse_embedded_nul_is_bad);
    RUN_TEST(test_parse_no_cm_string_is_never_set);
    RUN_TEST(test_link_portal_ops_outside_portal_are_noops);
    RUN_TEST(test_link_portal_success_has_no_result);
    RUN_TEST(test_link_portal_success_late_not_preempted_by_5min);
    RUN_TEST(test_link_failed_with_nothing_stored_never_retries);
    RUN_TEST(test_pagehit_setup_inside_and_edges);
    RUN_TEST(test_pagehit_setup_just_outside);
    RUN_TEST(test_pagehit_forget_inside_and_edges);
    RUN_TEST(test_pagehit_forget_just_outside);
    RUN_TEST(test_pagehit_gap_and_elsewhere);
    RUN_TEST(test_sethit_cancel);
    RUN_TEST(test_sethit_outside);
    return UNITY_END();
}
