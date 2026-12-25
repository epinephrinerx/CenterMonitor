// test/test_alert/test_alert.cpp
// Test Author — Phase 2A (R-CM-002), spec §4 and §11 rulings 3, 7, 9, 12(d).
// Oracle written from the spec only (lib/alert was not read).
// Phase 10 (R-CM-015): PHASE10.md §4.1, §4.2 and §11 ruling 7 (brief, fromSystem, isRed, moodFor).
// Phase 10 oracle written from the spec only (the Phase 10 lib/alert changes were not read).
// Session/Weekly tie selection is the caller's responsibility and is not tested here.

#ifdef ARDUINO
#include <Arduino.h>
#endif
#include <unity.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "feed.h"
#include "alert.h"
#include "pet.h"

using namespace alert;

void setUp(void) {}
void tearDown(void) {}

static SysIn quietSys(void) {
    SysIn s{};
    s.live = true;
    s.lost = false;
    s.cpu = 20;
    s.gpu = 15;
    s.cpuTemp = 50;
    s.gpuTemp = 48;
    return s;
}

static SysIn unknownSys(bool live, bool lost) {
    SysIn s{};
    s.live = live;
    s.lost = lost;
    s.cpu = feed::NO_INT;
    s.gpu = feed::NO_INT;
    s.cpuTemp = feed::NO_INT;
    s.gpuTemp = feed::NO_INT;
    return s;
}

static AiIn quietAi(void) {
    AiIn a{};
    a.live = true;
    a.lost = false;
    a.count = 0;
    return a;
}

static QuotaIn makeQuota(const char* name, uint8_t sev, bool hasPct, float pct, bool stale = false) {
    QuotaIn q{};
    q.name = name;
    q.stale = stale;
    q.sev = sev;
    q.hasPct = hasPct;
    q.pct = pct;
    return q;
}

static void assertValidTextBound(const Item& it) {
    const void* nul = memchr(it.text, '\0', TEXT_LEN);
    TEST_ASSERT_NOT_NULL_MESSAGE(nul, "Item::text must be NUL-terminated within TEXT_LEN");
    size_t len = strlen(it.text);
    TEST_ASSERT_TRUE_MESSAGE(len <= TEXT_LEN - 1, "Item::text exceeded TEXT_LEN - 1");
}

// ---- §4 & §11.3: constants and type contracts ----
static void test_constants_and_severity_values(void) {
    TEST_ASSERT_EQUAL_UINT8(32, TEXT_LEN);
    TEST_ASSERT_EQUAL_UINT(32u, sizeof(Item::text));
    TEST_ASSERT_EQUAL_UINT8(0, SEV_NORMAL);
    TEST_ASSERT_EQUAL_UINT8(1, SEV_HIGH);
    TEST_ASSERT_EQUAL_UINT8(2, SEV_VERY_HIGH);
    TEST_ASSERT_EQUAL_UINT8(3, SEV_CRITICAL);
}

// ---- §4: quiet and never-received states produce 0 items ----
static void test_all_quiet_and_waiting_produce_nothing(void) {
    Item out[8];
    SysIn s = quietSys();
    AiIn a = quietAi();
    TEST_ASSERT_EQUAL_UINT8(0, collect(s, a, out, 8));

    // Never received data (live=false, lost=false) must NOT emit Lost or metric alerts
    SysIn sw = quietSys();
    sw.live = false;
    sw.lost = false;
    sw.cpu = 99;
    sw.gpu = 99;
    sw.cpuTemp = 99;
    sw.gpuTemp = 99;

    AiIn aw = quietAi();
    aw.live = false;
    aw.lost = false;
    aw.count = 2;
    aw.q[0] = makeQuota("Claude", SEV_CRITICAL, true, 98.0f);
    aw.q[1] = makeQuota("Codex", SEV_HIGH, true, 85.0f);

    TEST_ASSERT_EQUAL_UINT8(0, collect(sw, aw, out, 8));
}

// ---- §4: SysLost and AiLost exact text and metric suppression ----
static void test_sys_lost_and_ai_lost_gating(void) {
    Item out[8];

    // Sys lost suppresses heat and load even when values exceed thresholds
    SysIn s = quietSys();
    s.live = true;
    s.lost = true;
    s.cpu = 95;
    s.gpu = 96;
    s.cpuTemp = 92;
    s.gpuTemp = 93;
    AiIn a = quietAi();

    uint8_t n = collect(s, a, out, 8);
    TEST_ASSERT_EQUAL_UINT8(1, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::SysLost);
    TEST_ASSERT_EQUAL_STRING("SystemMonitor lost", out[0].text);

    // AI lost suppresses quota alerts even when critical
    s = quietSys();
    a.live = true;
    a.lost = true;
    a.count = 2;
    a.q[0] = makeQuota("Claude", SEV_CRITICAL, true, 99.0f);
    a.q[1] = makeQuota("Gemini", SEV_VERY_HIGH, true, 90.0f);

    n = collect(s, a, out, 8);
    TEST_ASSERT_EQUAL_UINT8(1, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::AiLost);
    TEST_ASSERT_EQUAL_STRING("AIMonitor lost", out[0].text);

    // Both lost -> SysLost then AiLost
    s.live = true;
    s.lost = true;
    n = collect(s, a, out, 8);
    TEST_ASSERT_EQUAL_UINT8(2, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::SysLost);
    TEST_ASSERT_EQUAL_STRING("SystemMonitor lost", out[0].text);
    TEST_ASSERT_TRUE(out[1].kind == Kind::AiLost);
    TEST_ASSERT_EQUAL_STRING("AIMonitor lost", out[1].text);
}

// ---- §4: heat thresholds at 74 / 75 / 87 / 88 ----
static void test_heat_thresholds_74_75_87_88(void) {
    Item out[4];
    AiIn a = quietAi();

    // 74 -> no alert
    SysIn s = quietSys();
    s.cpuTemp = 74;
    s.gpuTemp = 74;
    TEST_ASSERT_EQUAL_UINT8(0, collect(s, a, out, 4));

    // 75 on CPU -> Hot
    s.cpuTemp = 75;
    s.gpuTemp = 74;
    uint8_t n = collect(s, a, out, 4);
    TEST_ASSERT_EQUAL_UINT8(1, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::Hot);
    TEST_ASSERT_EQUAL_STRING("CPU 75C hot", out[0].text);

    // 75 on GPU -> Hot
    s.cpuTemp = 74;
    s.gpuTemp = 75;
    n = collect(s, a, out, 4);
    TEST_ASSERT_EQUAL_UINT8(1, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::Hot);
    TEST_ASSERT_EQUAL_STRING("GPU 75C hot", out[0].text);

    // 87 on CPU and GPU -> still Hot
    s.cpuTemp = 87;
    s.gpuTemp = 60;
    n = collect(s, a, out, 4);
    TEST_ASSERT_EQUAL_UINT8(1, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::Hot);
    TEST_ASSERT_EQUAL_STRING("CPU 87C hot", out[0].text);

    s.cpuTemp = 60;
    s.gpuTemp = 87;
    n = collect(s, a, out, 4);
    TEST_ASSERT_EQUAL_UINT8(1, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::Hot);
    TEST_ASSERT_EQUAL_STRING("GPU 87C hot", out[0].text);

    // 88 on CPU -> Meltdown
    s.cpuTemp = 88;
    s.gpuTemp = 87;
    n = collect(s, a, out, 4);
    TEST_ASSERT_EQUAL_UINT8(1, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::Meltdown);
    TEST_ASSERT_EQUAL_STRING("CPU 88C very hot", out[0].text);

    // 88 on GPU -> Meltdown
    s.cpuTemp = 87;
    s.gpuTemp = 88;
    n = collect(s, a, out, 4);
    TEST_ASSERT_EQUAL_UINT8(1, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::Meltdown);
    TEST_ASSERT_EQUAL_STRING("GPU 88C very hot", out[0].text);
}

// ---- §4: heat CPU/GPU tie rule and single heat item ----
static void test_heat_tie_and_higher_wins(void) {
    Item out[4];
    AiIn a = quietAi();
    SysIn s = quietSys();

    // Tie at Hot -> CPU wins
    s.cpuTemp = 80;
    s.gpuTemp = 80;
    uint8_t n = collect(s, a, out, 4);
    TEST_ASSERT_EQUAL_UINT8(1, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::Hot);
    TEST_ASSERT_EQUAL_STRING("CPU 80C hot", out[0].text);

    // Tie at Meltdown -> CPU wins
    s.cpuTemp = 91;
    s.gpuTemp = 91;
    n = collect(s, a, out, 4);
    TEST_ASSERT_EQUAL_UINT8(1, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::Meltdown);
    TEST_ASSERT_EQUAL_STRING("CPU 91C very hot", out[0].text);

    // Both >= 88, GPU hotter -> single Meltdown for GPU (no second heat item)
    s.cpuTemp = 89;
    s.gpuTemp = 94;
    n = collect(s, a, out, 4);
    TEST_ASSERT_EQUAL_UINT8(1, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::Meltdown);
    TEST_ASSERT_EQUAL_STRING("GPU 94C very hot", out[0].text);

    // CPU >= 88 and GPU in 75..87 -> only Meltdown, no separate Hot
    s.cpuTemp = 90;
    s.gpuTemp = 82;
    n = collect(s, a, out, 4);
    TEST_ASSERT_EQUAL_UINT8(1, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::Meltdown);
    TEST_ASSERT_EQUAL_STRING("CPU 90C very hot", out[0].text);
}

// ---- §4 & §11.9(c): HighLoad thresholds 69/70, tie rule, coexistence with heat ----
static void test_load_thresholds_69_70_and_tie(void) {
    Item out[4];
    AiIn a = quietAi();
    SysIn s = quietSys();

    // 69 -> no alert
    s.cpu = 69;
    s.gpu = 69;
    TEST_ASSERT_EQUAL_UINT8(0, collect(s, a, out, 4));

    // 70 on CPU -> HighLoad
    s.cpu = 70;
    s.gpu = 69;
    uint8_t n = collect(s, a, out, 4);
    TEST_ASSERT_EQUAL_UINT8(1, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::HighLoad);
    TEST_ASSERT_EQUAL_STRING("CPU 70% load", out[0].text);

    // 70 on GPU -> HighLoad
    s.cpu = 69;
    s.gpu = 70;
    n = collect(s, a, out, 4);
    TEST_ASSERT_EQUAL_UINT8(1, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::HighLoad);
    TEST_ASSERT_EQUAL_STRING("GPU 70% load", out[0].text);

    // Tie -> CPU wins
    s.cpu = 85;
    s.gpu = 85;
    n = collect(s, a, out, 4);
    TEST_ASSERT_EQUAL_UINT8(1, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::HighLoad);
    TEST_ASSERT_EQUAL_STRING("CPU 85% load", out[0].text);

    // GPU higher -> GPU wins
    s.cpu = 78;
    s.gpu = 99;
    n = collect(s, a, out, 4);
    TEST_ASSERT_EQUAL_UINT8(1, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::HighLoad);
    TEST_ASSERT_EQUAL_STRING("GPU 99% load", out[0].text);

    // Coexists with Hot and Meltdown (heat first, then HighLoad)
    s.cpuTemp = 76;
    s.gpuTemp = 60;
    s.cpu = 50;
    s.gpu = 88;
    n = collect(s, a, out, 4);
    TEST_ASSERT_EQUAL_UINT8(2, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::Hot);
    TEST_ASSERT_EQUAL_STRING("CPU 76C hot", out[0].text);
    TEST_ASSERT_TRUE(out[1].kind == Kind::HighLoad);
    TEST_ASSERT_EQUAL_STRING("GPU 88% load", out[1].text);
}

// ---- §4 & §11.9(c): NO_INT handling for temp and load ----
static void test_no_int_handling(void) {
    Item out[4];
    AiIn a = quietAi();

    // All NO_INT while live -> no alerts
    SysIn s = unknownSys(true, false);
    TEST_ASSERT_EQUAL_UINT8(0, collect(s, a, out, 4));

    // cpuTemp unknown, gpuTemp known hot
    s = unknownSys(true, false);
    s.gpuTemp = 75;
    uint8_t n = collect(s, a, out, 4);
    TEST_ASSERT_EQUAL_UINT8(1, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::Hot);
    TEST_ASSERT_EQUAL_STRING("GPU 75C hot", out[0].text);

    // gpuTemp unknown, cpuTemp known meltdown
    s = unknownSys(true, false);
    s.cpuTemp = 88;
    n = collect(s, a, out, 4);
    TEST_ASSERT_EQUAL_UINT8(1, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::Meltdown);
    TEST_ASSERT_EQUAL_STRING("CPU 88C very hot", out[0].text);

    // cpu unknown, gpu known >= 70 -> GPU HighLoad
    s = unknownSys(true, false);
    s.gpu = 70;
    n = collect(s, a, out, 4);
    TEST_ASSERT_EQUAL_UINT8(1, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::HighLoad);
    TEST_ASSERT_EQUAL_STRING("GPU 70% load", out[0].text);

    // gpu unknown, cpu known >= 70 -> CPU HighLoad
    s = unknownSys(true, false);
    s.cpu = 72;
    n = collect(s, a, out, 4);
    TEST_ASSERT_EQUAL_UINT8(1, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::HighLoad);
    TEST_ASSERT_EQUAL_STRING("CPU 72% load", out[0].text);

    // One side unknown, other below threshold -> 0 alerts
    s = unknownSys(true, false);
    s.gpuTemp = 74;
    s.cpu = 69;
    TEST_ASSERT_EQUAL_UINT8(0, collect(s, a, out, 4));
}

// ---- §4, §11.7, §11.9: quota message text, missing/NaN pct, clamp & lroundf ----
static void test_quota_messages_pct_nan_and_clamp(void) {
    Item out[8];
    SysIn s = quietSys();
    AiIn a = quietAi();

    // SEV_NORMAL never alerts; SEV_HIGH and SEV_VERY_HIGH -> QuotaHigh; SEV_CRITICAL -> QuotaCritical
    a.count = 4;
    a.q[0] = makeQuota("NormalSvc", SEV_NORMAL, true, 99.0f);
    a.q[1] = makeQuota("Claude", SEV_CRITICAL, true, 94.6f);     // lroundf -> 95%
    a.q[2] = makeQuota("Codex", SEV_HIGH, true, 75.4f);          // lroundf -> 75%
    a.q[3] = makeQuota("Gemini", SEV_VERY_HIGH, true, 88.5f);    // lroundf -> 89%

    uint8_t n = collect(s, a, out, 8);
    TEST_ASSERT_EQUAL_UINT8(3, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::QuotaCritical);
    TEST_ASSERT_EQUAL_STRING("Claude 95% critical", out[0].text);
    TEST_ASSERT_TRUE(out[1].kind == Kind::QuotaHigh);
    TEST_ASSERT_EQUAL_STRING("Codex 75% high", out[1].text);
    TEST_ASSERT_TRUE(out[2].kind == Kind::QuotaHigh);
    TEST_ASSERT_EQUAL_STRING("Gemini 89% high", out[2].text);

    // §11.7 & §11.9(c): hasPct=false and NaN -> "--" with NO '%' unit
    a = quietAi();
    a.count = 4;
    a.q[0] = makeQuota("Claude", SEV_CRITICAL, false, 50.0f);
    a.q[1] = makeQuota("Cursor", SEV_CRITICAL, true, NAN);
    a.q[2] = makeQuota("Codex", SEV_HIGH, false, 80.0f);
    a.q[3] = makeQuota("Gemini", SEV_VERY_HIGH, true, NAN);

    n = collect(s, a, out, 8);
    TEST_ASSERT_EQUAL_UINT8(4, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::QuotaCritical);
    TEST_ASSERT_EQUAL_STRING("Claude -- critical", out[0].text);
    TEST_ASSERT_TRUE(out[1].kind == Kind::QuotaCritical);
    TEST_ASSERT_EQUAL_STRING("Cursor -- critical", out[1].text);
    TEST_ASSERT_TRUE(out[2].kind == Kind::QuotaHigh);
    TEST_ASSERT_EQUAL_STRING("Codex -- high", out[2].text);
    TEST_ASSERT_TRUE(out[3].kind == Kind::QuotaHigh);
    TEST_ASSERT_EQUAL_STRING("Gemini -- high", out[3].text);

    // §11.9(c): out-of-range pct clamped to [0, 100] before lroundf
    a = quietAi();
    a.count = 4;
    a.q[0] = makeQuota("OverCrit", SEV_CRITICAL, true, 135.7f);
    a.q[1] = makeQuota("NegCrit", SEV_CRITICAL, true, -12.4f);
    a.q[2] = makeQuota("OverHigh", SEV_HIGH, true, 100.6f);
    a.q[3] = makeQuota("NegHigh", SEV_VERY_HIGH, true, -0.8f);

    n = collect(s, a, out, 8);
    TEST_ASSERT_EQUAL_UINT8(4, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::QuotaCritical);
    TEST_ASSERT_EQUAL_STRING("OverCrit 100% critical", out[0].text);
    TEST_ASSERT_TRUE(out[1].kind == Kind::QuotaCritical);
    TEST_ASSERT_EQUAL_STRING("NegCrit 0% critical", out[1].text);
    TEST_ASSERT_TRUE(out[2].kind == Kind::QuotaHigh);
    TEST_ASSERT_EQUAL_STRING("OverHigh 100% high", out[2].text);
    TEST_ASSERT_TRUE(out[3].kind == Kind::QuotaHigh);
    TEST_ASSERT_EQUAL_STRING("NegHigh 0% high", out[3].text);

    // Unknown sev values (> SEV_CRITICAL) must produce 0 alerts
    a = quietAi();
    a.count = 1;
    a.q[0] = makeQuota("UnkSev4", 4, true, 99.0f);
    TEST_ASSERT_EQUAL_UINT8(0, collect(s, a, out, 8));

    a.count = 2;
    a.q[0] = makeQuota("UnkSev4", 4, true, 99.0f);
    a.q[1] = makeQuota("UnkSev255", 255, true, 99.0f);
    TEST_ASSERT_EQUAL_UINT8(0, collect(s, a, out, 8));
}

// ---- §4 & §11.9(c): stale skip, nullptr/empty name skip, count > 6 ----
static void test_quota_skips_and_count_gt_6(void) {
    Item out[8];
    SysIn s = quietSys();
    AiIn a = quietAi();

    // Stale, nullptr name, and empty name are skipped; valid neighbours remain
    a.count = 6;
    a.q[0] = makeQuota("StaleCrit", SEV_CRITICAL, true, 99.0f, true);
    a.q[1] = makeQuota(nullptr, SEV_CRITICAL, true, 95.0f, false);
    a.q[2] = makeQuota("", SEV_CRITICAL, true, 92.0f, false);
    a.q[3] = makeQuota("ValidCrit", SEV_CRITICAL, true, 91.0f, false);
    a.q[4] = makeQuota("StaleHigh", SEV_VERY_HIGH, true, 88.0f, true);
    a.q[5] = makeQuota("ValidHigh", SEV_HIGH, true, 77.0f, false);

    uint8_t n = collect(s, a, out, 8);
    TEST_ASSERT_EQUAL_UINT8(2, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::QuotaCritical);
    TEST_ASSERT_EQUAL_STRING("ValidCrit 91% critical", out[0].text);
    TEST_ASSERT_TRUE(out[1].kind == Kind::QuotaHigh);
    TEST_ASSERT_EQUAL_STRING("ValidHigh 77% high", out[1].text);

    // nullptr and empty names with SEV_HIGH and SEV_VERY_HIGH are skipped in QuotaHigh pass
    a = quietAi();
    a.count = 6;
    a.q[0] = makeQuota(nullptr, SEV_HIGH, true, 75.0f, false);
    a.q[1] = makeQuota("", SEV_HIGH, true, 76.0f, false);
    a.q[2] = makeQuota(nullptr, SEV_VERY_HIGH, true, 88.0f, false);
    a.q[3] = makeQuota("", SEV_VERY_HIGH, true, 89.0f, false);
    a.q[4] = makeQuota("KeepHigh", SEV_HIGH, true, 78.0f, false);
    a.q[5] = makeQuota("KeepVHigh", SEV_VERY_HIGH, true, 90.0f, false);

    n = collect(s, a, out, 8);
    TEST_ASSERT_EQUAL_UINT8(2, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::QuotaHigh);
    TEST_ASSERT_EQUAL_STRING("KeepHigh 78% high", out[0].text);
    TEST_ASSERT_TRUE(out[1].kind == Kind::QuotaHigh);
    TEST_ASSERT_EQUAL_STRING("KeepVHigh 90% high", out[1].text);

    // count = 0 ignores populated q[] entries
    a.count = 0;
    TEST_ASSERT_EQUAL_UINT8(0, collect(s, a, out, 8));

    // count > 6 clamps to 6 without out-of-bounds access
    a = quietAi();
    a.count = 200;
    a.q[0] = makeQuota("S1", SEV_HIGH, true, 71.0f);
    a.q[1] = makeQuota("S2", SEV_HIGH, true, 72.0f);
    a.q[2] = makeQuota("S3", SEV_HIGH, true, 73.0f);
    a.q[3] = makeQuota("S4", SEV_HIGH, true, 74.0f);
    a.q[4] = makeQuota("S5", SEV_HIGH, true, 75.0f);
    a.q[5] = makeQuota("S6", SEV_HIGH, true, 76.0f);

    n = collect(s, a, out, 8);
    TEST_ASSERT_EQUAL_UINT8(6, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::QuotaHigh);
    TEST_ASSERT_EQUAL_STRING("S1 71% high", out[0].text);
    TEST_ASSERT_TRUE(out[1].kind == Kind::QuotaHigh);
    TEST_ASSERT_EQUAL_STRING("S2 72% high", out[1].text);
    TEST_ASSERT_TRUE(out[2].kind == Kind::QuotaHigh);
    TEST_ASSERT_EQUAL_STRING("S3 73% high", out[2].text);
    TEST_ASSERT_TRUE(out[3].kind == Kind::QuotaHigh);
    TEST_ASSERT_EQUAL_STRING("S4 74% high", out[3].text);
    TEST_ASSERT_TRUE(out[4].kind == Kind::QuotaHigh);
    TEST_ASSERT_EQUAL_STRING("S5 75% high", out[4].text);
    TEST_ASSERT_TRUE(out[5].kind == Kind::QuotaHigh);
    TEST_ASSERT_EQUAL_STRING("S6 76% high", out[5].text);
}

// ---- §4: service name truncation at 10 chars and TEXT_LEN bound ----
static void test_name_truncation_10_chars_and_text_len_bound(void) {
    Item out[6];
    memset(out, 0xAA, sizeof(out));

    SysIn s = quietSys();
    s.cpuTemp = 120;
    s.cpu = 100;

    AiIn a = quietAi();
    a.count = 4;
    a.q[0] = makeQuota("Perplexity", SEV_CRITICAL, true, 100.0f);            // exact 10 chars kept
    a.q[1] = makeQuota("Antigravity", SEV_CRITICAL, true, 100.0f);           // 11 chars -> 10 ("Antigravit")
    a.q[2] = makeQuota("OpenRouterExtraLongName", SEV_VERY_HIGH, true, 99.0f); // >10 -> "OpenRouter"
    a.q[3] = makeQuota("1234567890ABCDEF", SEV_HIGH, false, 0.0f);           // >10 with "--"

    uint8_t n = collect(s, a, out, 6);
    TEST_ASSERT_EQUAL_UINT8(6, n);
    TEST_ASSERT_EQUAL_STRING("Perplexity 100% critical", out[2].text);
    TEST_ASSERT_EQUAL_STRING("Antigravit 100% critical", out[3].text);
    TEST_ASSERT_EQUAL_STRING("OpenRouter 99% high", out[4].text);
    TEST_ASSERT_EQUAL_STRING("1234567890 -- high", out[5].text);

    for (uint8_t i = 0; i < n; ++i) {
        assertValidTextBound(out[i]);
    }
}

// ---- §4 & §11.9(d): full ordering across kinds and service order ----
static void test_ordering_across_kinds_and_service_order(void) {
    Item out[10];

    // Case 1: AI lost + Sys live with Meltdown and HighLoad -> AiLost, Meltdown, HighLoad
    SysIn s = quietSys();
    s.gpuTemp = 92;
    s.cpu = 81;
    AiIn a = quietAi();
    a.live = true;
    a.lost = true;

    uint8_t n = collect(s, a, out, 10);
    TEST_ASSERT_EQUAL_UINT8(3, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::AiLost);
    TEST_ASSERT_TRUE(out[1].kind == Kind::Meltdown);
    TEST_ASSERT_TRUE(out[2].kind == Kind::HighLoad);

    // Case 2: Sys lost + AI live -> SysLost, QuotaCritical..., QuotaHigh...
    s = quietSys();
    s.live = true;
    s.lost = true;
    a = quietAi();
    a.count = 2;
    a.q[0] = makeQuota("Codex", SEV_HIGH, true, 80.0f);
    a.q[1] = makeQuota("Claude", SEV_CRITICAL, true, 95.0f);

    n = collect(s, a, out, 10);
    TEST_ASSERT_EQUAL_UINT8(3, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::SysLost);
    TEST_ASSERT_TRUE(out[1].kind == Kind::QuotaCritical);
    TEST_ASSERT_EQUAL_STRING("Claude 95% critical", out[1].text);
    TEST_ASSERT_TRUE(out[2].kind == Kind::QuotaHigh);
    TEST_ASSERT_EQUAL_STRING("Codex 80% high", out[2].text);

    // Case 3: Hot + HighLoad + mixed services (§11.9d: SEV_HIGH and SEV_VERY_HIGH keep service order)
    s = quietSys();
    s.cpuTemp = 79;
    s.gpu = 74;

    a = quietAi();
    a.count = 5;
    a.q[0] = makeQuota("Svc0High", SEV_HIGH, true, 75.0f);        // QuotaHigh #1 (SEV_HIGH before later SEV_VERY_HIGH)
    a.q[1] = makeQuota("Svc1Crit", SEV_CRITICAL, true, 93.0f);    // QuotaCritical #1
    a.q[2] = makeQuota("Svc2Norm", SEV_NORMAL, true, 20.0f);      // ignored
    a.q[3] = makeQuota("Svc3VHigh", SEV_VERY_HIGH, true, 91.0f);  // QuotaHigh #2
    a.q[4] = makeQuota("Svc4Crit", SEV_CRITICAL, true, 97.0f);    // QuotaCritical #2

    n = collect(s, a, out, 10);
    TEST_ASSERT_EQUAL_UINT8(6, n);
    TEST_ASSERT_TRUE(out[0].kind == Kind::Hot);
    TEST_ASSERT_EQUAL_STRING("CPU 79C hot", out[0].text);
    TEST_ASSERT_TRUE(out[1].kind == Kind::HighLoad);
    TEST_ASSERT_EQUAL_STRING("GPU 74% load", out[1].text);
    TEST_ASSERT_TRUE(out[2].kind == Kind::QuotaCritical);
    TEST_ASSERT_EQUAL_STRING("Svc1Crit 93% critical", out[2].text);
    TEST_ASSERT_TRUE(out[3].kind == Kind::QuotaCritical);
    TEST_ASSERT_EQUAL_STRING("Svc4Crit 97% critical", out[3].text);
    TEST_ASSERT_TRUE(out[4].kind == Kind::QuotaHigh);
    TEST_ASSERT_EQUAL_STRING("Svc0High 75% high", out[4].text);
    TEST_ASSERT_TRUE(out[5].kind == Kind::QuotaHigh);
    TEST_ASSERT_EQUAL_STRING("Svc3VHigh 91% high", out[5].text);
}

// ---- §4: cap truncation ----
static void test_cap_truncation(void) {
    SysIn s = quietSys();
    s.cpuTemp = 90;   // Meltdown
    s.cpu = 85;       // HighLoad

    AiIn a = quietAi();
    a.count = 4;
    a.q[0] = makeQuota("A", SEV_CRITICAL, true, 95.0f);
    a.q[1] = makeQuota("B", SEV_CRITICAL, true, 96.0f);
    a.q[2] = makeQuota("C", SEV_HIGH, true, 80.0f);
    a.q[3] = makeQuota("D", SEV_VERY_HIGH, true, 88.0f);

    Item out[6];
    for (int i = 0; i < 6; ++i) {
        out[i].kind = Kind::SysLost;
        strcpy(out[i].text, "SENTINEL");
    }

    // cap = 0 writes nothing and returns 0; nullptr out with cap > 0 also returns 0 safely
    TEST_ASSERT_EQUAL_UINT8(0, collect(s, a, out, 0));
    TEST_ASSERT_EQUAL_STRING("SENTINEL", out[0].text);
    TEST_ASSERT_EQUAL_UINT8(0, collect(s, a, nullptr, 0));
    TEST_ASSERT_EQUAL_UINT8(0, collect(s, a, nullptr, 4));
    SysIn sLost = quietSys();
    sLost.lost = true;
    TEST_ASSERT_EQUAL_UINT8(0, collect(sLost, a, nullptr, 4));

    // cap = 1 keeps only Meltdown
    TEST_ASSERT_EQUAL_UINT8(1, collect(s, a, out, 1));
    TEST_ASSERT_TRUE(out[0].kind == Kind::Meltdown);
    TEST_ASSERT_EQUAL_STRING("CPU 90C very hot", out[0].text);
    TEST_ASSERT_EQUAL_STRING("SENTINEL", out[1].text);

    // cap = 3 keeps Meltdown, HighLoad, first QuotaCritical; tail truncated
    TEST_ASSERT_EQUAL_UINT8(3, collect(s, a, out, 3));
    TEST_ASSERT_TRUE(out[0].kind == Kind::Meltdown);
    TEST_ASSERT_TRUE(out[1].kind == Kind::HighLoad);
    TEST_ASSERT_TRUE(out[2].kind == Kind::QuotaCritical);
    TEST_ASSERT_EQUAL_STRING("A 95% critical", out[2].text);
    TEST_ASSERT_EQUAL_STRING("SENTINEL", out[3].text);
}

// ---- §4 & §11.12(d): ledFor table (LED and Alert header colour mapping) ----
static void test_led_for_table_and_combinations(void) {
    Item items[6]{};

    // Empty or nullptr -> Off (Alert header grey per §11.12d)
    TEST_ASSERT_TRUE(ledFor(nullptr, 0) == Led::Off);
    TEST_ASSERT_TRUE(ledFor(nullptr, 3) == Led::Off);
    items[0].kind = Kind::Meltdown;
    TEST_ASSERT_TRUE(ledFor(items, 0) == Led::Off);

    // Single-item table across all 7 Kind values
    const struct {
        Kind kind;
        Led expected;
    } table[] = {
        { Kind::SysLost,       Led::Yellow },
        { Kind::AiLost,        Led::Yellow },
        { Kind::Meltdown,      Led::Red    },
        { Kind::Hot,           Led::Yellow },
        { Kind::HighLoad,      Led::Yellow },
        { Kind::QuotaCritical, Led::Red    },
        { Kind::QuotaHigh,     Led::Yellow },
    };
    for (const auto& row : table) {
        Item single{};
        single.kind = row.kind;
        TEST_ASSERT_TRUE(ledFor(&single, 1) == row.expected);
    }

    // All Yellow-level kinds combined -> Yellow
    items[0].kind = Kind::SysLost;
    items[1].kind = Kind::AiLost;
    items[2].kind = Kind::Hot;
    items[3].kind = Kind::HighLoad;
    items[4].kind = Kind::QuotaHigh;
    TEST_ASSERT_TRUE(ledFor(items, 5) == Led::Yellow);

    // Red item past n must not be read; within n elevates to Red
    items[5].kind = Kind::QuotaCritical;
    TEST_ASSERT_TRUE(ledFor(items, 5) == Led::Yellow);
    TEST_ASSERT_TRUE(ledFor(items, 6) == Led::Red);

    items[5].kind = Kind::Meltdown;
    TEST_ASSERT_TRUE(ledFor(items, 6) == Led::Red);

    // Red at index 0 followed by Yellow items must remain Red (never downgraded)
    Item redThenYellow1[3]{};
    redThenYellow1[0].kind = Kind::Meltdown;
    redThenYellow1[1].kind = Kind::HighLoad;
    redThenYellow1[2].kind = Kind::QuotaHigh;
    TEST_ASSERT_TRUE(ledFor(redThenYellow1, 3) == Led::Red);

    Item redThenYellow2[2]{};
    redThenYellow2[0].kind = Kind::QuotaCritical;
    redThenYellow2[1].kind = Kind::SysLost;
    TEST_ASSERT_TRUE(ledFor(redThenYellow2, 2) == Led::Red);
}

// ---------------------------------------------------------------------------
// Phase 10 — PHASE10.md §4.1, §4.2, §11.7
// ---------------------------------------------------------------------------

static const Kind ALL_KINDS[] = {Kind::SysLost,       Kind::AiLost,   Kind::Meltdown, Kind::Hot,
                                 Kind::HighLoad,      Kind::QuotaCritical, Kind::QuotaHigh};

static void assertBrief(const char* want, const Item& it) {
    TEST_ASSERT_NOT_NULL_MESSAGE(memchr(it.brief, '\0', BRIEF_LEN), "Item::brief not NUL-terminated");
    TEST_ASSERT_EQUAL_STRING(want, it.brief);
}

static void test_brief_len_constant(void) {
    TEST_ASSERT_EQUAL_UINT8(16, BRIEF_LEN);
    TEST_ASSERT_EQUAL_UINT(16u, sizeof(Item::brief));
}

static void test_brief_lost(void) {
    Item out[4];
    memset(out, 0xAA, sizeof(out));
    SysIn s = quietSys();
    s.lost = true;
    AiIn a = quietAi();
    a.lost = true;
    TEST_ASSERT_EQUAL_UINT8(2, collect(s, a, out, 4));
    TEST_ASSERT_TRUE(out[0].kind == Kind::SysLost);
    assertBrief("System lost", out[0]);
    TEST_ASSERT_EQUAL_STRING("SystemMonitor lost", out[0].text);
    TEST_ASSERT_TRUE(out[1].kind == Kind::AiLost);
    assertBrief("AI lost", out[1]);
    TEST_ASSERT_EQUAL_STRING("AIMonitor lost", out[1].text);
}

static void test_brief_heat_and_load(void) {
    Item out[4];
    AiIn a = quietAi();

    // Meltdown on CPU, HighLoad on GPU
    SysIn s = quietSys();
    s.cpuTemp = 92;
    s.gpuTemp = 80;
    s.cpu = 40;
    s.gpu = 85;
    memset(out, 0xAA, sizeof(out));
    TEST_ASSERT_EQUAL_UINT8(2, collect(s, a, out, 4));
    TEST_ASSERT_TRUE(out[0].kind == Kind::Meltdown);
    assertBrief("CPU 92C", out[0]);
    TEST_ASSERT_TRUE(out[1].kind == Kind::HighLoad);
    assertBrief("GPU 85%", out[1]);

    // Meltdown on GPU, HighLoad on CPU
    s.cpuTemp = 60;
    s.gpuTemp = 92;
    s.cpu = 85;
    s.gpu = 10;
    TEST_ASSERT_EQUAL_UINT8(2, collect(s, a, out, 4));
    assertBrief("GPU 92C", out[0]);
    assertBrief("CPU 85%", out[1]);

    // Hot (not Meltdown); tie picks CPU for both
    s.cpuTemp = 80;
    s.gpuTemp = 80;
    s.cpu = 100;
    s.gpu = 100;
    TEST_ASSERT_EQUAL_UINT8(2, collect(s, a, out, 4));
    TEST_ASSERT_TRUE(out[0].kind == Kind::Hot);
    assertBrief("CPU 80C", out[0]);
    assertBrief("CPU 100%", out[1]);

    // Unknown CPU -> GPU picked
    s = unknownSys(true, false);
    s.gpuTemp = 76;
    s.gpu = 71;
    TEST_ASSERT_EQUAL_UINT8(2, collect(s, a, out, 4));
    assertBrief("GPU 76C", out[0]);
    assertBrief("GPU 71%", out[1]);
}

static void test_brief_quota_name_cut_8(void) {
    Item out[6];
    memset(out, 0xAA, sizeof(out));
    SysIn s = quietSys();
    AiIn a = quietAi();
    a.count = 6;
    a.q[0] = makeQuota("Claude", SEV_CRITICAL, true, 96.0f);
    a.q[1] = makeQuota("Perplexity", SEV_CRITICAL, true, 100.0f);
    a.q[2] = makeQuota("12345678", SEV_CRITICAL, true, 94.6f);    // exactly 8: kept, lroundf
    a.q[3] = makeQuota("123456789", SEV_HIGH, true, 75.4f);       // 9 -> 8
    a.q[4] = makeQuota("Antigravity", SEV_VERY_HIGH, true, 88.5f);
    a.q[5] = makeQuota("A", SEV_HIGH, true, 70.0f);

    TEST_ASSERT_EQUAL_UINT8(6, collect(s, a, out, 6));
    assertBrief("Claude 96%", out[0]);
    assertBrief("Perplexi 100%", out[1]);
    assertBrief("12345678 95%", out[2]);
    assertBrief("12345678 75%", out[3]);
    assertBrief("Antigrav 89%", out[4]);
    assertBrief("A 70%", out[5]);

    // text keeps its own 10-character cut
    TEST_ASSERT_EQUAL_STRING("Perplexity 100% critical", out[1].text);
    TEST_ASSERT_EQUAL_STRING("123456789 75% high", out[3].text);
    TEST_ASSERT_EQUAL_STRING("Antigravit 89% high", out[4].text);
}

static void test_brief_quota_missing_and_clamped_pct(void) {
    Item out[6];
    memset(out, 0xAA, sizeof(out));
    SysIn s = quietSys();
    AiIn a = quietAi();
    a.count = 6;
    a.q[0] = makeQuota("Claude", SEV_CRITICAL, false, 50.0f);
    a.q[1] = makeQuota("Cursor", SEV_CRITICAL, true, NAN);
    a.q[2] = makeQuota("OverCritical", SEV_CRITICAL, true, 135.7f);
    a.q[3] = makeQuota("Codex", SEV_HIGH, false, 80.0f);
    a.q[4] = makeQuota("LongServiceName", SEV_VERY_HIGH, true, NAN);
    a.q[5] = makeQuota("Neg", SEV_HIGH, true, -12.4f);

    TEST_ASSERT_EQUAL_UINT8(6, collect(s, a, out, 6));
    assertBrief("Claude --", out[0]);
    assertBrief("Cursor --", out[1]);
    assertBrief("OverCrit 100%", out[2]);
    assertBrief("Codex --", out[3]);
    assertBrief("LongServ --", out[4]);
    assertBrief("Neg 0%", out[5]);
}

static void test_brief_respects_cap(void) {
    Item out[2];
    SysIn s = quietSys();
    s.cpuTemp = 90;
    s.cpu = 85;
    AiIn a = quietAi();
    strcpy(out[1].brief, "SENTINEL");
    TEST_ASSERT_EQUAL_UINT8(1, collect(s, a, out, 1));
    assertBrief("CPU 90C", out[0]);
    TEST_ASSERT_EQUAL_STRING("SENTINEL", out[1].brief);
}

static void test_from_system_and_is_red_all_kinds(void) {
    const struct {
        Kind kind;
        bool system;
        bool red;
    } table[] = {
        {Kind::SysLost, true, false},       {Kind::AiLost, false, false},
        {Kind::Meltdown, true, true},       {Kind::Hot, true, false},
        {Kind::HighLoad, true, false},      {Kind::QuotaCritical, false, true},
        {Kind::QuotaHigh, false, false},
    };
    for (const auto& row : table) {
        char msg[24];
        snprintf(msg, sizeof msg, "kind %d", (int)row.kind);
        TEST_ASSERT_TRUE_MESSAGE(fromSystem(row.kind) == row.system, msg);
        TEST_ASSERT_TRUE_MESSAGE(isRed(row.kind) == row.red, msg);
        Item it{};
        it.kind = row.kind;
        TEST_ASSERT_TRUE_MESSAGE((ledFor(&it, 1) == Led::Red) == isRed(row.kind), msg);
    }
}

// §11.7: false leaves `out` untouched. Cooking is never a moodFor result, so it is a safe sentinel.
static void test_mood_for_empty_leaves_out_untouched(void) {
    Item items[2]{};
    items[0].kind = Kind::Meltdown;
    const pet::Mood sentinels[] = {pet::Mood::Cooking, pet::Mood::Asleep, pet::Mood::Meltdown};
    for (pet::Mood sentinel : sentinels) {
        pet::Mood out = sentinel;
        TEST_ASSERT_FALSE(moodFor(items, 0, out));
        TEST_ASSERT_TRUE(out == sentinel);
        TEST_ASSERT_FALSE(moodFor(nullptr, 0, out));
        TEST_ASSERT_TRUE(out == sentinel);
        TEST_ASSERT_FALSE(moodFor(nullptr, 3, out));
        TEST_ASSERT_TRUE(out == sentinel);
    }
}

static int moodRank(Kind k) {
    if (k == Kind::Meltdown || k == Kind::QuotaCritical) return 3;
    if (k == Kind::Hot || k == Kind::HighLoad || k == Kind::QuotaHigh) return 2;
    return 1;  // SysLost, AiLost
}

static pet::Mood moodOfRank(int r) {
    return r == 3 ? pet::Mood::Meltdown : (r == 2 ? pet::Mood::Grinding : pet::Mood::Waiting);
}

static void test_mood_for_each_kind_alone(void) {
    for (Kind k : ALL_KINDS) {
        Item it{};
        it.kind = k;
        pet::Mood out = pet::Mood::Cooking;
        char msg[24];
        snprintf(msg, sizeof msg, "kind %d", (int)k);
        TEST_ASSERT_TRUE_MESSAGE(moodFor(&it, 1, out), msg);
        TEST_ASSERT_TRUE_MESSAGE(out == moodOfRank(moodRank(k)), msg);
    }
}

static void test_mood_for_priority_every_ordered_pair(void) {
    for (Kind first : ALL_KINDS) {
        for (Kind second : ALL_KINDS) {
            Item items[2]{};
            items[0].kind = first;
            items[1].kind = second;
            const int r = moodRank(first) > moodRank(second) ? moodRank(first) : moodRank(second);
            pet::Mood out = pet::Mood::Cooking;
            char msg[32];
            snprintf(msg, sizeof msg, "kinds %d,%d", (int)first, (int)second);
            TEST_ASSERT_TRUE_MESSAGE(moodFor(items, 2, out), msg);
            TEST_ASSERT_TRUE_MESSAGE(out == moodOfRank(r), msg);
        }
    }
}

static void test_mood_for_respects_n(void) {
    Item items[3]{};
    items[0].kind = Kind::SysLost;
    items[1].kind = Kind::Hot;
    items[2].kind = Kind::QuotaCritical;
    pet::Mood out = pet::Mood::Cooking;
    TEST_ASSERT_TRUE(moodFor(items, 1, out));
    TEST_ASSERT_TRUE(out == pet::Mood::Waiting);
    TEST_ASSERT_TRUE(moodFor(items, 2, out));
    TEST_ASSERT_TRUE(out == pet::Mood::Grinding);
    TEST_ASSERT_TRUE(moodFor(items, 3, out));
    TEST_ASSERT_TRUE(out == pet::Mood::Meltdown);
}

static int runAllTests(void) {
    UNITY_BEGIN();
    RUN_TEST(test_constants_and_severity_values);
    RUN_TEST(test_all_quiet_and_waiting_produce_nothing);
    RUN_TEST(test_sys_lost_and_ai_lost_gating);
    RUN_TEST(test_heat_thresholds_74_75_87_88);
    RUN_TEST(test_heat_tie_and_higher_wins);
    RUN_TEST(test_load_thresholds_69_70_and_tie);
    RUN_TEST(test_no_int_handling);
    RUN_TEST(test_quota_messages_pct_nan_and_clamp);
    RUN_TEST(test_quota_skips_and_count_gt_6);
    RUN_TEST(test_name_truncation_10_chars_and_text_len_bound);
    RUN_TEST(test_ordering_across_kinds_and_service_order);
    RUN_TEST(test_cap_truncation);
    RUN_TEST(test_led_for_table_and_combinations);
    RUN_TEST(test_brief_len_constant);
    RUN_TEST(test_brief_lost);
    RUN_TEST(test_brief_heat_and_load);
    RUN_TEST(test_brief_quota_name_cut_8);
    RUN_TEST(test_brief_quota_missing_and_clamped_pct);
    RUN_TEST(test_brief_respects_cap);
    RUN_TEST(test_from_system_and_is_red_all_kinds);
    RUN_TEST(test_mood_for_empty_leaves_out_untouched);
    RUN_TEST(test_mood_for_each_kind_alone);
    RUN_TEST(test_mood_for_priority_every_ordered_pair);
    RUN_TEST(test_mood_for_respects_n);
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
