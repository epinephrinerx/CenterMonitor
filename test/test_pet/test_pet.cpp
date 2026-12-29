// test/test_pet/test_pet.cpp
// Unity tests for pet::Engine and pure logic (spec R-ESP-002 phase 2, §2, §3, §4, §8, §11)
// Author: Test Author

#ifdef ARDUINO
#include <Arduino.h>
#endif
#include <unity.h>
#include <math.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>
#include <stddef.h>
#include "feed.h"
#include "fmt.h"
#include "pet.h"

// File-scope static fixtures (phase 1 decision T-2; spec §2, §8)
// Live and Engine objects must never be allocated on the stack.
static feed::Live s_live;
static pet::Engine s_engine;

void setUp() {}
void tearDown() {}

// ============================================================================
// §3.1 & §8: moodWord
// ============================================================================

void test_pet_mood_word() {
  // Source: §3.1 table: moodWord for each mood
  TEST_ASSERT_EQUAL_STRING("waiting", pet::moodWord(pet::Mood::Waiting));
  TEST_ASSERT_EQUAL_STRING("asleep", pet::moodWord(pet::Mood::Asleep));
  TEST_ASSERT_EQUAL_STRING("chill", pet::moodWord(pet::Mood::Chill));
  TEST_ASSERT_EQUAL_STRING("vibing", pet::moodWord(pet::Mood::Vibing));
  TEST_ASSERT_EQUAL_STRING("grinding", pet::moodWord(pet::Mood::Grinding));
  TEST_ASSERT_EQUAL_STRING("cooking", pet::moodWord(pet::Mood::Cooking));
  TEST_ASSERT_EQUAL_STRING("meltdown", pet::moodWord(pet::Mood::Meltdown));
}

// ============================================================================
// §3.1 & §8: rawMood rules (all 8 rows, heat/load definition, unknowns)
// ============================================================================

void test_pet_raw_mood_rules() {
  // Rule 1: link Waiting -> Waiting (overrides all high load / temp)
  // Source: §3.1 row 1
  feed::clear(s_live);
  s_live.cpu_temp = 95;
  s_live.cpu = 95;
  TEST_ASSERT_TRUE(pet::rawMood(&s_live, feed::Link::Waiting) == pet::Mood::Waiting);

  // Rule 2: link Lost -> Asleep (overrides all high load / temp)
  // Source: §3.1 row 2
  TEST_ASSERT_TRUE(pet::rawMood(&s_live, feed::Link::Lost) == pet::Mood::Asleep);

  // Rule 3: link Ok and live == nullptr -> Vibing
  // Source: §3.1 row 3
  TEST_ASSERT_TRUE(pet::rawMood(nullptr, feed::Link::Ok) == pet::Mood::Vibing);

  // Rule 4: heat known and >= 88 -> Meltdown
  // heat = max(cpu_temp, gpu_temp). Test with cpu_temp = 88.
  // Source: §3.1 row 4
  feed::clear(s_live);
  s_live.cpu_temp = 88;
  s_live.gpu_temp = 50;
  TEST_ASSERT_TRUE(pet::rawMood(&s_live, feed::Link::Ok) == pet::Mood::Meltdown);

  // Rule 4 with gpu_temp being the higher heat source
  // Source: §3.1 row 4, heat definition (max ignoring NO_INT)
  feed::clear(s_live);
  s_live.cpu_temp = feed::NO_INT;
  s_live.gpu_temp = 92;
  TEST_ASSERT_TRUE(pet::rawMood(&s_live, feed::Link::Ok) == pet::Mood::Meltdown);

  // Rule 5: heat known and >= 75 (< 88) -> Cooking
  // Source: §3.1 row 5
  feed::clear(s_live);
  s_live.cpu_temp = 75;
  s_live.gpu_temp = 60;
  TEST_ASSERT_TRUE(pet::rawMood(&s_live, feed::Link::Ok) == pet::Mood::Cooking);

  // Rule 5 with gpu_temp
  // Source: §3.1 row 5
  feed::clear(s_live);
  s_live.cpu_temp = 50;
  s_live.gpu_temp = 80;
  TEST_ASSERT_TRUE(pet::rawMood(&s_live, feed::Link::Ok) == pet::Mood::Cooking);

  // Rule 6: load known and >= 70 (heat < 75) -> Grinding
  // load = max(cpu, gpu). Test with cpu = 70, heat = 65.
  // Source: §3.1 row 6
  feed::clear(s_live);
  s_live.cpu = 70;
  s_live.cpu_temp = 65;
  TEST_ASSERT_TRUE(pet::rawMood(&s_live, feed::Link::Ok) == pet::Mood::Grinding);

  // Rule 6 with gpu
  // Source: §3.1 row 6
  feed::clear(s_live);
  s_live.cpu = feed::NO_INT;
  s_live.gpu = 85;
  s_live.cpu_temp = 50;
  TEST_ASSERT_TRUE(pet::rawMood(&s_live, feed::Link::Ok) == pet::Mood::Grinding);

  // Rule 7: load known and < 15, and (heat unknown or heat < 60) -> Chill
  // Case A: load 10, heat 45 (< 60) -> Chill
  // Source: §3.1 row 7
  feed::clear(s_live);
  s_live.cpu = 10;
  s_live.cpu_temp = 45;
  TEST_ASSERT_TRUE(pet::rawMood(&s_live, feed::Link::Ok) == pet::Mood::Chill);

  // Case B: load 10, heat unknown (both temps NO_INT) -> Chill
  // Source: §3.1 row 7 & §8
  feed::clear(s_live);
  s_live.cpu = 10;
  s_live.cpu_temp = feed::NO_INT;
  s_live.gpu_temp = feed::NO_INT;
  TEST_ASSERT_TRUE(pet::rawMood(&s_live, feed::Link::Ok) == pet::Mood::Chill);

  // Rule 8: otherwise -> Vibing
  // Case A: moderate load and heat (load 40, heat 65)
  // Source: §3.1 row 8
  feed::clear(s_live);
  s_live.cpu = 40;
  s_live.cpu_temp = 65;
  TEST_ASSERT_TRUE(pet::rawMood(&s_live, feed::Link::Ok) == pet::Mood::Vibing);

  // Case B: everything unknown (all NO_INT) -> Vibing
  // Source: §3.1 row 8 & §8
  feed::clear(s_live);
  TEST_ASSERT_TRUE(pet::rawMood(&s_live, feed::Link::Ok) == pet::Mood::Vibing);
}

// ============================================================================
// §3.1 & §8: rawMood boundaries (87/88, 74/75, 69/70, 14/15, 59/60)
// ============================================================================

void test_pet_raw_mood_boundaries() {
  // Boundary 87 and 88:
  // heat 88 -> Meltdown (§3.1 row 4)
  feed::clear(s_live);
  s_live.cpu_temp = 88;
  s_live.cpu = 50;
  TEST_ASSERT_TRUE(pet::rawMood(&s_live, feed::Link::Ok) == pet::Mood::Meltdown);

  // heat 87 -> Cooking (§3.1 row 5: 87 >= 75)
  s_live.cpu_temp = 87;
  TEST_ASSERT_TRUE(pet::rawMood(&s_live, feed::Link::Ok) == pet::Mood::Cooking);

  // Boundary 74 and 75:
  // heat 75 -> Cooking (§3.1 row 5: 75 >= 75)
  s_live.cpu_temp = 75;
  s_live.cpu = 50;
  TEST_ASSERT_TRUE(pet::rawMood(&s_live, feed::Link::Ok) == pet::Mood::Cooking);

  // heat 74, load 50 -> Vibing (§3.1 row 8: 74 < 75, load 50 < 70, load 50 not < 15)
  s_live.cpu_temp = 74;
  TEST_ASSERT_TRUE(pet::rawMood(&s_live, feed::Link::Ok) == pet::Mood::Vibing);

  // Boundary 69 and 70:
  // load 70 (heat 65) -> Grinding (§3.1 row 6: 70 >= 70)
  feed::clear(s_live);
  s_live.cpu = 70;
  s_live.cpu_temp = 65;
  TEST_ASSERT_TRUE(pet::rawMood(&s_live, feed::Link::Ok) == pet::Mood::Grinding);

  // load 69 (heat 65) -> Vibing (§3.1 row 8: 69 < 70, heat 65 < 75)
  s_live.cpu = 69;
  TEST_ASSERT_TRUE(pet::rawMood(&s_live, feed::Link::Ok) == pet::Mood::Vibing);

  // Boundary 14 and 15:
  // load 14, heat 50 -> Chill (§3.1 row 7: 14 < 15, heat 50 < 60)
  feed::clear(s_live);
  s_live.cpu = 14;
  s_live.cpu_temp = 50;
  TEST_ASSERT_TRUE(pet::rawMood(&s_live, feed::Link::Ok) == pet::Mood::Chill);

  // load 15, heat 50 -> Vibing (§3.1 row 8: 15 not < 15)
  s_live.cpu = 15;
  TEST_ASSERT_TRUE(pet::rawMood(&s_live, feed::Link::Ok) == pet::Mood::Vibing);

  // Boundary 59 and 60:
  // load 10, heat 59 -> Chill (§3.1 row 7: 10 < 15, heat 59 < 60)
  feed::clear(s_live);
  s_live.cpu = 10;
  s_live.cpu_temp = 59;
  TEST_ASSERT_TRUE(pet::rawMood(&s_live, feed::Link::Ok) == pet::Mood::Chill);

  // load 10, heat 60 -> Vibing (§3.1 row 8: heat 60 not < 60)
  s_live.cpu_temp = 60;
  TEST_ASSERT_TRUE(pet::rawMood(&s_live, feed::Link::Ok) == pet::Mood::Vibing);
}

// ============================================================================
// §3.4 & §8: level and rank
// ============================================================================

void test_pet_level_and_rank() {
  // Level formula: min(99, 1 + aura / 400), values < 0 treated as 0 (§3.4)
  // Negative values treated as 0: min(99, 1 + 0/400) = 1
  // Source: §3.4: "Values below 0 are treated as 0"
  TEST_ASSERT_EQUAL_INT(1, pet::level(-10));
  TEST_ASSERT_EQUAL_INT(1, pet::level(-1));

  // 0 -> 1 (Source: §3.4)
  TEST_ASSERT_EQUAL_INT(1, pet::level(0));
  // 399 -> 1 (Source: §3.4: 1 + 399/400 = 1)
  TEST_ASSERT_EQUAL_INT(1, pet::level(399));
  // 400 -> 2 (Source: §3.4: 1 + 400/400 = 2)
  TEST_ASSERT_EQUAL_INT(2, pet::level(400));
  // 1516 -> 4 (Source: §3.4: 1 + 1516/400 = 1 + 3 = 4)
  TEST_ASSERT_EQUAL_INT(4, pet::level(1516));
  // 39199 -> 98 (Hand calc: 1 + 39199/400 = 1 + 97 = 98)
  TEST_ASSERT_EQUAL_INT(98, pet::level(39199));
  // 39200 -> 99 (Source: §3.4: 39 200 or more -> 99)
  TEST_ASSERT_EQUAL_INT(99, pet::level(39200));
  // Max cap 99 at AURA_MAX
  TEST_ASSERT_EQUAL_INT(99, pet::level(pet::AURA_MAX));

  // Rank boundaries (§3.4):
  // < 500: N
  TEST_ASSERT_EQUAL_STRING("N", pet::rank(0));
  TEST_ASSERT_EQUAL_STRING("N", pet::rank(499));   // boundary < 500

  // 500 - 1499: R
  TEST_ASSERT_EQUAL_STRING("R", pet::rank(500));   // boundary >= 500
  TEST_ASSERT_EQUAL_STRING("R", pet::rank(1499));  // boundary <= 1499

  // 1500 - 2999: SR
  TEST_ASSERT_EQUAL_STRING("SR", pet::rank(1500)); // boundary >= 1500
  TEST_ASSERT_EQUAL_STRING("SR", pet::rank(2999)); // boundary <= 2999

  // 3000 - 5999: SSR
  TEST_ASSERT_EQUAL_STRING("SSR", pet::rank(3000)); // boundary >= 3000
  TEST_ASSERT_EQUAL_STRING("SSR", pet::rank(5999)); // boundary <= 5999

  // >= 6000: UR
  TEST_ASSERT_EQUAL_STRING("UR", pet::rank(6000)); // boundary >= 6000
  TEST_ASSERT_EQUAL_STRING("UR", pet::rank(pet::AURA_MAX));
}

// ============================================================================
// §3.3: auraDelta
// ============================================================================

void test_pet_aura_deltas() {
  // Source: §3.3 table
  TEST_ASSERT_EQUAL_INT32(2, pet::auraDelta(pet::Mood::Chill));
  TEST_ASSERT_EQUAL_INT32(1, pet::auraDelta(pet::Mood::Vibing));
  TEST_ASSERT_EQUAL_INT32(3, pet::auraDelta(pet::Mood::Grinding));
  TEST_ASSERT_EQUAL_INT32(-2, pet::auraDelta(pet::Mood::Cooking));
  TEST_ASSERT_EQUAL_INT32(-5, pet::auraDelta(pet::Mood::Meltdown));
  TEST_ASSERT_EQUAL_INT32(0, pet::auraDelta(pet::Mood::Waiting));
  TEST_ASSERT_EQUAL_INT32(0, pet::auraDelta(pet::Mood::Asleep));
}

// ============================================================================
// §2 & §8: Engine::begin clamping
// ============================================================================

void test_pet_begin_clamping() {
  // begin(-5, 0) gives AURA 0, level 1, rank N (§8)
  s_engine.begin(-5, 0);
  TEST_ASSERT_EQUAL_INT32(0, s_engine.aura());
  TEST_ASSERT_EQUAL_INT(1, pet::level(s_engine.aura()));
  TEST_ASSERT_EQUAL_STRING("N", pet::rank(s_engine.aura()));

  // begin(AURA_MAX + 1, 0) gives AURA_MAX, level 99, rank UR (§8)
  s_engine.begin(pet::AURA_MAX + 1, 0);
  TEST_ASSERT_EQUAL_INT32(pet::AURA_MAX, s_engine.aura());
  TEST_ASSERT_EQUAL_INT(99, pet::level(s_engine.aura()));
  TEST_ASSERT_EQUAL_STRING("UR", pet::rank(s_engine.aura()));

  // begin(INT32_MAX, 0) gives AURA_MAX, level 99, rank UR (§8)
  s_engine.begin(INT32_MAX, 0);
  TEST_ASSERT_EQUAL_INT32(pet::AURA_MAX, s_engine.aura());
  TEST_ASSERT_EQUAL_INT(99, pet::level(s_engine.aura()));
  TEST_ASSERT_EQUAL_STRING("UR", pet::rank(s_engine.aura()));

  // begin(AURA_START, 0) gives 1000, level 3 (1 + 1000/400 = 3), rank R (§2, §3.4)
  s_engine.begin(pet::AURA_START, 0);
  TEST_ASSERT_EQUAL_INT32(1000, s_engine.aura());
  TEST_ASSERT_EQUAL_INT(3, pet::level(s_engine.aura()));
  TEST_ASSERT_EQUAL_STRING("R", pet::rank(s_engine.aura()));
}

// ============================================================================
// §2, §3.2 & §3.5: State before the first tick
// ============================================================================

void test_pet_engine_initial_state() {
  s_engine.begin(1000, 100);

  // Source: §2 & §3.2: mood Waiting, page 0, pages 0, message ""
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Waiting);
  TEST_ASSERT_EQUAL_UINT8(0, s_engine.page());
  TEST_ASSERT_EQUAL_UINT8(0, s_engine.pages());
  TEST_ASSERT_NOT_NULL(s_engine.message());
  TEST_ASSERT_EQUAL_STRING("", s_engine.message());

  // Source: §2: lastDelta and lastDeltaMs are 0
  TEST_ASSERT_EQUAL_INT32(0, s_engine.lastDelta());
  TEST_ASSERT_EQUAL_UINT32(0, s_engine.lastDeltaMs());

  // Source: §2 & §3.6: needsSave is false initially
  TEST_ASSERT_FALSE(s_engine.needsSave(100));

  // Source: §3.5: tap before first tick does nothing
  s_engine.tap();
  TEST_ASSERT_EQUAL_UINT8(0, s_engine.page());
  TEST_ASSERT_EQUAL_UINT8(0, s_engine.pages());
  TEST_ASSERT_EQUAL_STRING("", s_engine.message());
}

// ============================================================================
// §3.2 & §8: First tick with link Waiting
// ============================================================================

void test_pet_first_tick_waiting() {
  s_engine.begin(1000, 0);
  feed::clear(s_live);

  // Source: §8 & §11 P2A-9: First tick with link Waiting: page 1, pages 1, message is Waiting template
  s_engine.tick(&s_live, feed::Link::Waiting, 0);
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Waiting);
  TEST_ASSERT_EQUAL_UINT8(1, s_engine.page());
  TEST_ASSERT_EQUAL_UINT8(1, s_engine.pages());
  TEST_ASSERT_EQUAL_STRING("waiting for SystemMonitor on USB...", s_engine.message());
}

// ============================================================================
// §3.2 & §8: Hysteresis example table
// ============================================================================

void test_pet_hysteresis_example_table() {
  s_engine.begin(1000, 0);

  feed::Live live_vibing;
  feed::clear(live_vibing);
  live_vibing.cpu = 40;
  live_vibing.cpu_temp = 65; // raw mood: Vibing

  feed::Live live_cooking;
  feed::clear(live_cooking);
  live_cooking.cpu_temp = 80; // raw mood: Cooking

  // nowMs 0: raw Vibing -> mood Vibing (Source: §3.2 table: first tick)
  s_engine.tick(&live_vibing, feed::Link::Ok, 0);
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Vibing);

  // nowMs 1000: raw Cooking -> mood Vibing (Source: §3.2 table: candidate from 1000)
  s_engine.tick(&live_cooking, feed::Link::Ok, 1000);
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Vibing);

  // nowMs 5000: raw Cooking -> mood Vibing (Source: §3.2 table: 4000 ms held < MOOD_HOLD_MS 5000)
  s_engine.tick(&live_cooking, feed::Link::Ok, 5000);
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Vibing);

  // nowMs 6000: raw Cooking -> mood Cooking (Source: §3.2 table: 5000 ms held == MOOD_HOLD_MS 5000)
  s_engine.tick(&live_cooking, feed::Link::Ok, 6000);
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Cooking);

  // nowMs 7000: raw Vibing -> mood Cooking (Source: §3.2 table: candidate Vibing from 7000)
  s_engine.tick(&live_vibing, feed::Link::Ok, 7000);
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Cooking);

  // nowMs 8000: raw Cooking -> mood Cooking (Source: §3.2 table: candidate dropped)
  s_engine.tick(&live_cooking, feed::Link::Ok, 8000);
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Cooking);
}

// ============================================================================
// §3.2 & §8: Immediate link mood transitions
// ============================================================================

void test_pet_hysteresis_immediate_transitions() {
  s_engine.begin(1000, 0);

  // Waiting -> Ok is immediate (§8, §3.2: current mood Waiting, rawMood Cooking)
  feed::clear(s_live);
  s_live.cpu_temp = 80; // Cooking
  s_engine.tick(&s_live, feed::Link::Ok, 100);
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Cooking);

  // Ok -> Lost is immediate (§8, §3.2: rawMood Asleep)
  s_engine.tick(&s_live, feed::Link::Lost, 200);
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Asleep);

  // Asleep -> Ok is immediate (§3.2: current mood Asleep, rawMood Grinding)
  feed::clear(s_live);
  s_live.cpu = 85;
  s_live.cpu_temp = 50; // Grinding
  s_engine.tick(&s_live, feed::Link::Ok, 300);
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Grinding);

  // Ok -> Waiting is immediate (§3.2: rawMood Waiting)
  s_engine.tick(&s_live, feed::Link::Waiting, 400);
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Waiting);
}

// ============================================================================
// §3.2: Candidate timing restarts on different mood
// ============================================================================

void test_pet_hysteresis_candidate_restart_on_different_mood() {
  s_engine.begin(1000, 0);

  feed::Live live_vibing;
  feed::clear(live_vibing);
  live_vibing.cpu = 40;
  live_vibing.cpu_temp = 65; // Vibing

  feed::Live live_cooking;
  feed::clear(live_cooking);
  live_cooking.cpu_temp = 80; // Cooking

  feed::Live live_grinding;
  feed::clear(live_grinding);
  live_grinding.cpu = 85;
  live_grinding.cpu_temp = 50; // Grinding

  // Tick 0: Vibing
  s_engine.tick(&live_vibing, feed::Link::Ok, 0);
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Vibing);

  // Tick 1000: Cooking candidate begins
  s_engine.tick(&live_cooking, feed::Link::Ok, 1000);
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Vibing);

  // Tick 3000: Grinding produces a different candidate -> timing restarts from 3000 (§3.2)
  s_engine.tick(&live_grinding, feed::Link::Ok, 3000);
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Vibing);

  // Tick 7000: Grinding held for 4000 ms (7000 - 3000 < 5000) -> still Vibing
  s_engine.tick(&live_grinding, feed::Link::Ok, 7000);
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Vibing);

  // Tick 8000: Grinding held for 5000 ms (8000 - 3000 == 5000) -> changes to Grinding!
  s_engine.tick(&live_grinding, feed::Link::Ok, 8000);
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Grinding);
}

// ============================================================================
// §3.3 & §8: AURA stepping in Vibing mood
// ============================================================================

void test_pet_aura_vibing_step() {
  // Source: §8: "Vibing: ticks every 1000 ms from 0 to 10 000 inclusive give exactly +1,
  // at the 10 000 tick (the 0 tick only records time)"
  s_engine.begin(1000, 0);

  feed::clear(s_live);
  s_live.cpu = 40;
  s_live.cpu_temp = 65; // Vibing

  // Tick at 0 records time, adds 0 ms (counter = 0)
  s_engine.tick(&s_live, feed::Link::Ok, 0);
  TEST_ASSERT_EQUAL_INT32(1000, s_engine.aura());
  TEST_ASSERT_EQUAL_INT32(0, s_engine.lastDelta());

  // Ticks at 1000 through 9000: counter increases by 1000 each tick, no step yet
  for (uint32_t t = 1000; t <= 9000; t += 1000) {
    s_engine.tick(&s_live, feed::Link::Ok, t);
    TEST_ASSERT_EQUAL_INT32(1000, s_engine.aura());
    TEST_ASSERT_EQUAL_INT32(0, s_engine.lastDelta());
  }

  // Tick at 10000: counter reaches 10000 ms (AURA_STEP_MS), adds auraDelta(Vibing) (+1)
  // Hand calc: 1000 + 1 = 1001 (§3.3, §8)
  s_engine.tick(&s_live, feed::Link::Ok, 10000);
  TEST_ASSERT_EQUAL_INT32(1001, s_engine.aura());
  TEST_ASSERT_EQUAL_INT32(1, s_engine.lastDelta());
  TEST_ASSERT_EQUAL_UINT32(10000, s_engine.lastDeltaMs());
}

// ============================================================================
// §3.3 & §8: AURA stepping in Cooking mood
// ============================================================================

void test_pet_aura_cooking_step() {
  // Source: §8: "Cooking with the same tick times gives −2"
  s_engine.begin(1000, 0);

  feed::clear(s_live);
  s_live.cpu_temp = 80; // Cooking

  // Tick at 0: immediate transition Waiting -> Cooking, adds 0 ms
  s_engine.tick(&s_live, feed::Link::Ok, 0);
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Cooking);
  TEST_ASSERT_EQUAL_INT32(1000, s_engine.aura());

  for (uint32_t t = 1000; t <= 9000; t += 1000) {
    s_engine.tick(&s_live, feed::Link::Ok, t);
    TEST_ASSERT_EQUAL_INT32(1000, s_engine.aura());
  }

  // Tick at 10000: adds auraDelta(Cooking) (-2)
  // Hand calc: 1000 - 2 = 998 (§3.3, §8)
  s_engine.tick(&s_live, feed::Link::Ok, 10000);
  TEST_ASSERT_EQUAL_INT32(998, s_engine.aura());
  TEST_ASSERT_EQUAL_INT32(-2, s_engine.lastDelta());
  TEST_ASSERT_EQUAL_UINT32(10000, s_engine.lastDeltaMs());
}

// ============================================================================
// §3.3 & §8: 2000 ms cap per tick
// ============================================================================

void test_pet_aura_cap_per_tick() {
  // Source: §8 & §3.3: "a 2000 ms cap per tick: one tick 60 s later adds only 2000 ms"
  s_engine.begin(1000, 0);

  feed::clear(s_live);
  s_live.cpu = 40;
  s_live.cpu_temp = 65; // Vibing

  s_engine.tick(&s_live, feed::Link::Ok, 0);

  // Jump 60 seconds (60000 ms). Capped at 2000 ms, so counter becomes 2000 ms.
  s_engine.tick(&s_live, feed::Link::Ok, 60000);
  TEST_ASSERT_EQUAL_INT32(1000, s_engine.aura()); // 2000 ms < 10000 ms, no step

  // Next 3 ticks with 60 s jumps add 2000 ms each (counter: 4000, 6000, 8000 ms)
  s_engine.tick(&s_live, feed::Link::Ok, 120000);
  s_engine.tick(&s_live, feed::Link::Ok, 180000);
  s_engine.tick(&s_live, feed::Link::Ok, 240000);
  TEST_ASSERT_EQUAL_INT32(1000, s_engine.aura());

  // 5th jump of 60 s adds 2000 ms -> counter reaches 10000 ms (2000 * 5 = 10000)
  // Hand calc: 5 ticks * 2000 ms = 10000 ms -> one Vibing step (+1) (§3.3, §8)
  s_engine.tick(&s_live, feed::Link::Ok, 300000);
  TEST_ASSERT_EQUAL_INT32(1001, s_engine.aura());
  TEST_ASSERT_EQUAL_INT32(1, s_engine.lastDelta());
  TEST_ASSERT_EQUAL_UINT32(300000, s_engine.lastDeltaMs());
}

// ============================================================================
// §3.3 & §8: AURA clamping at 0 and AURA_MAX
// ============================================================================

void test_pet_aura_clamping_limits() {
  // 1. Clamp at AURA_MIN (0):
  // Start at aura = 1, Cooking mood (-2 per step)
  // Hand calc: 1 - 2 = -1, clamped to 0. Change after clamp = 0 - 1 = -1 (§3.3)
  s_engine.begin(1, 0);
  feed::clear(s_live);
  s_live.cpu_temp = 80; // Cooking
  s_engine.tick(&s_live, feed::Link::Ok, 0);

  for (uint32_t t = 1000; t <= 10000; t += 1000) {
    s_engine.tick(&s_live, feed::Link::Ok, t);
  }
  TEST_ASSERT_EQUAL_INT32(0, s_engine.aura());
  TEST_ASSERT_EQUAL_INT32(-1, s_engine.lastDelta());

  // Another step when already 0: 0 - 2 clamped to 0.
  // AURA did not change (0 -> 0), so lastDelta and lastDeltaMs remain unchanged (§3.3)
  for (uint32_t t = 11000; t <= 20000; t += 1000) {
    s_engine.tick(&s_live, feed::Link::Ok, t);
  }
  TEST_ASSERT_EQUAL_INT32(0, s_engine.aura());
  TEST_ASSERT_EQUAL_INT32(-1, s_engine.lastDelta());
  TEST_ASSERT_EQUAL_UINT32(10000, s_engine.lastDeltaMs());

  // 2. Clamp at AURA_MAX (999999):
  // Start at AURA_MAX - 1 (999998), Chill mood (+2 per step)
  // Hand calc: 999998 + 2 = 1000000, clamped to 999999. Change after clamp = +1 (§3.3)
  s_engine.begin(pet::AURA_MAX - 1, 0);
  feed::clear(s_live);
  s_live.cpu = 10;
  s_live.cpu_temp = 50; // Chill
  s_engine.tick(&s_live, feed::Link::Ok, 0);

  for (uint32_t t = 1000; t <= 10000; t += 1000) {
    s_engine.tick(&s_live, feed::Link::Ok, t);
  }
  TEST_ASSERT_EQUAL_INT32(pet::AURA_MAX, s_engine.aura());
  TEST_ASSERT_EQUAL_INT32(1, s_engine.lastDelta());
  TEST_ASSERT_EQUAL_UINT32(10000, s_engine.lastDeltaMs());
}

// ============================================================================
// §3.3 & §8: No AURA step while Lost
// ============================================================================

void test_pet_aura_no_step_while_lost() {
  s_engine.begin(1000, 0);

  feed::clear(s_live);
  s_live.cpu = 40;
  s_live.cpu_temp = 65; // Vibing

  s_engine.tick(&s_live, feed::Link::Ok, 0);
  s_engine.tick(&s_live, feed::Link::Ok, 2000); // 2000 ms Ok

  // Ticks while Lost add 0 ms to counter (§3.3)
  for (uint32_t t = 3000; t <= 30000; t += 1000) {
    s_engine.tick(&s_live, feed::Link::Lost, t);
    TEST_ASSERT_EQUAL_INT32(1000, s_engine.aura());
    TEST_ASSERT_EQUAL_INT32(0, s_engine.lastDelta());
  }
}

// ============================================================================
// §3.3 & §8: Mood in force after tick is used for AURA step
// ============================================================================

void test_pet_aura_mood_after_change_used_for_step() {
  // Source: §3.3: "Each time the counter reaches AURA_STEP_MS, subtract AURA_STEP_MS and
  // add auraDelta(mood()). The mood used is the one in force after this tick's mood update."
  s_engine.begin(1000, 0);

  feed::Live live_vibing;
  feed::clear(live_vibing);
  live_vibing.cpu = 40;
  live_vibing.cpu_temp = 65; // Vibing

  feed::Live live_cooking;
  feed::clear(live_cooking);
  live_cooking.cpu_temp = 80; // Cooking

  // Ticks 0 to 5000: Vibing (5000 ms of Ok time accumulated)
  s_engine.tick(&live_vibing, feed::Link::Ok, 0);
  for (uint32_t t = 1000; t <= 5000; t += 1000) {
    s_engine.tick(&live_vibing, feed::Link::Ok, t);
  }

  // At 5000 ms, start Cooking candidate
  s_engine.tick(&live_cooking, feed::Link::Ok, 5000);

  // Ticks 6000 to 9000: Cooking candidate held for 4000 ms (< 5000 ms), mood still Vibing
  for (uint32_t t = 6000; t <= 9000; t += 1000) {
    s_engine.tick(&live_cooking, feed::Link::Ok, t);
  }
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Vibing);
  TEST_ASSERT_EQUAL_INT32(1000, s_engine.aura());

  // Tick 10000:
  // 1. Mood update runs: Cooking has been held for 5000 ms (10000 - 5000) -> mood becomes Cooking!
  // 2. Ok-time counter reaches 10000 ms (AURA_STEP_MS) -> step triggers using Cooking delta (-2)!
  // Hand calc: 1000 - 2 = 998 (NOT Vibing's +1) (§3.3, §8)
  s_engine.tick(&live_cooking, feed::Link::Ok, 10000);
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Cooking);
  TEST_ASSERT_EQUAL_INT32(998, s_engine.aura());
  TEST_ASSERT_EQUAL_INT32(-2, s_engine.lastDelta());
  TEST_ASSERT_EQUAL_UINT32(10000, s_engine.lastDeltaMs());
}

// ============================================================================
// §3.3 & §8: Reconnect preserves partial Ok counter
// ============================================================================

void test_pet_aura_reconnect_preserves_counter() {
  // Source: §8: "9000 ms of Ok, then Lost ticks, then Ok again. The step comes after
  // 1000 ms more of Ok time."
  s_engine.begin(1000, 0);

  feed::clear(s_live);
  s_live.cpu = 40;
  s_live.cpu_temp = 65; // Vibing

  s_engine.tick(&s_live, feed::Link::Ok, 0); // 0 tick adds no time

  // 9 ticks of 1000 ms Ok -> 9000 ms accumulated
  for (uint32_t t = 1000; t <= 9000; t += 1000) {
    s_engine.tick(&s_live, feed::Link::Ok, t);
  }
  TEST_ASSERT_EQUAL_INT32(1000, s_engine.aura());

  // Link becomes Lost at 10000 and 12000 ms: adds nothing, counter kept at 9000 ms (§3.3)
  s_engine.tick(&s_live, feed::Link::Lost, 10000);
  s_engine.tick(&s_live, feed::Link::Lost, 12000);
  TEST_ASSERT_EQUAL_INT32(1000, s_engine.aura());

  // Return to Ok at 15000 ms:
  // "The tick that returns to Ok adds no time, because the previous tick was not Ok." (§3.3)
  s_engine.tick(&s_live, feed::Link::Ok, 15000);
  TEST_ASSERT_EQUAL_INT32(1000, s_engine.aura());

  // 1000 ms more of Ok time at 16000 ms:
  // Hand calc: 9000 ms previous + 1000 ms = 10000 ms (AURA_STEP_MS) -> step triggers!
  // Aura becomes 1000 + 1 = 1001 (§3.3, §8)
  s_engine.tick(&s_live, feed::Link::Ok, 16000);
  TEST_ASSERT_EQUAL_INT32(1001, s_engine.aura());
  TEST_ASSERT_EQUAL_INT32(1, s_engine.lastDelta());
  TEST_ASSERT_EQUAL_UINT32(16000, s_engine.lastDeltaMs());
}

// ============================================================================
// §4.1 & §8: render tokens with values
// ============================================================================

void test_pet_render_tokens_with_values() {
  feed::clear(s_live);
  s_live.cpu = 37;
  s_live.gpu = 64;
  s_live.cpu_temp = 68;
  s_live.gpu_temp = 71;
  s_live.cpu_clock_ghz = 4.00f;
  s_live.gpu_power_w = 152.0f;
  s_live.fan_count = 2;
  strcpy(s_live.fans[0].label, "GPU 1");
  s_live.fans[0].rpm = 1650;
  strcpy(s_live.fans[1].label, "GPU 2");
  s_live.fans[1].rpm = 1720;
  s_live.ram_used_gb = 16.31f;
  s_live.ram_total_gb = 32.0f;

  char out[128];

  // {cpu} -> fmtInt(37) + "%" -> "37%" (§4.1)
  pet::render("{cpu}", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("37%", out);

  // {gpu} -> fmtInt(64) + "%" -> "64%" (§4.1)
  pet::render("{gpu}", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("64%", out);

  // {cpu_temp} -> fmtInt(68) + "C" -> "68C" (§4.1)
  pet::render("{cpu_temp}", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("68C", out);

  // {gpu_temp} -> fmtInt(71) + "C" -> "71C" (§4.1)
  pet::render("{gpu_temp}", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("71C", out);

  // {cpu_clock} -> literal "4.00G" (Source: §4.1 table example & Inspector B item g)
  pet::render("{cpu_clock}", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("4.00G", out);

  // {gpu_w} -> literal "152W" (Source: §4.1 table example & Inspector B item g)
  pet::render("{gpu_w}", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("152W", out);

  // {fan} -> highest valid rpm + " rpm" -> "1720 rpm" (§4.1)
  pet::render("{fan}", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("1720 rpm", out);

  // {ram} -> literal "16.3/32G" (Source: §4.1 table example & Inspector B item g)
  pet::render("{ram}", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("16.3/32G", out);

  // Combined template from §4.2: "cpu {cpu}, gpu {gpu}. steady vibes, no cap."
  pet::render("cpu {cpu}, gpu {gpu}. steady vibes, no cap.", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("cpu 37%, gpu 64%. steady vibes, no cap.", out);
}

// ============================================================================
// §4.1 & §8: render tokens with missing values
// ============================================================================

void test_pet_render_tokens_missing_values() {
  // Source: §4.1: "A value that is missing renders as --, with no unit."
  feed::clear(s_live); // all ints NO_INT, floats NAN, fan_count 0
  char out[128];

  pet::render("{cpu}", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("--", out);

  pet::render("{gpu}", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("--", out);

  pet::render("{cpu_temp}", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("--", out);

  pet::render("{gpu_temp}", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("--", out);

  pet::render("{cpu_clock}", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("--", out);

  pet::render("{gpu_w}", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("--", out);

  pet::render("{fan}", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("--", out);

  pet::render("{ram}", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("--", out);
}

// ============================================================================
// §4.1 & §8: render with live == nullptr
// ============================================================================

void test_pet_render_tokens_null_live() {
  // Source: §4.1: "live == nullptr → every token renders --."
  char out[128];
  pet::render("{cpu} {gpu_temp} {fan} {ram}", nullptr, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("-- -- -- --", out);
}

// ============================================================================
// §4.1, §8 & §11 P2A-5, P2A-11: render {fan} rules
// ============================================================================

void test_pet_render_fan_rules() {
  char out[64];

  // 1. fan_count 0 -> "--" (§4.1, §8)
  feed::clear(s_live);
  s_live.fan_count = 0;
  pet::render("{fan}", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("--", out);

  // 2. 1 fan with valid rpm -> "1500 rpm" (§8)
  feed::clear(s_live);
  s_live.fan_count = 1;
  s_live.fans[0].rpm = 1500;
  pet::render("{fan}", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("1500 rpm", out);

  // 3. 3 fans with valid rpms -> highest is 1950 rpm (§8)
  feed::clear(s_live);
  s_live.fan_count = 3;
  s_live.fans[0].rpm = 1200;
  s_live.fans[1].rpm = 1950;
  s_live.fans[2].rpm = 1400;
  pet::render("{fan}", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("1950 rpm", out);

  // 4. Fans with NO_INT or negative rpm are ignored (§4.1, §8)
  feed::clear(s_live);
  s_live.fan_count = 3;
  s_live.fans[0].rpm = feed::NO_INT;
  s_live.fans[1].rpm = 1600;
  s_live.fans[2].rpm = -50;
  pet::render("{fan}", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("1600 rpm", out);

  // 5. When every fan is NO_INT/invalid, token renders "--" (§8)
  feed::clear(s_live);
  s_live.fan_count = 3;
  s_live.fans[0].rpm = feed::NO_INT;
  s_live.fans[1].rpm = -100;
  s_live.fans[2].rpm = feed::NO_INT;
  pet::render("{fan}", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("--", out);

  // 6. fan_count 5 with MAX_FANS (3) reads only 3 slots (§4.1, §8, §11 P2A-11)
  // s_live.fans has MAX_FANS = 3 elements.
  feed::clear(s_live);
  s_live.fan_count = 5;
  s_live.fans[0].rpm = 1000;
  s_live.fans[1].rpm = 1350;
  s_live.fans[2].rpm = 1100;
  pet::render("{fan}", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("1350 rpm", out);
}

// ============================================================================
// §4.1 & §8: render unknown tokens, lone brace, unclosed brace
// ============================================================================

void test_pet_render_unknown_tokens_and_lone_brace() {
  feed::clear(s_live);
  s_live.cpu = 50;
  char out[64];

  // Unknown token {foo} copied as is (§4.1, §8)
  pet::render("hi {foo} {cpu}", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("hi {foo} 50%", out);

  // Lone '{' copied as is (§4.1, §8)
  pet::render("cpu { at {cpu}", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("cpu { at 50%", out);

  // Unclosed '{cpu' copied as is
  pet::render("test {cpu", &s_live, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("test {cpu", out);
}

// ============================================================================
// §2 & §8: render truncation and cap 0
// ============================================================================

void test_pet_render_cap_truncation() {
  feed::clear(s_live);
  s_live.cpu = 50;
  char out[16];

  // cap 0 -> writes nothing (§2, §8)
  memset(out, 0xAA, sizeof(out));
  pet::render("hello world", &s_live, out, 0);
  TEST_ASSERT_EQUAL_HEX8(0xAA, (uint8_t)out[0]);

  // Small cap: writes at most cap bytes incl. NUL (§2, §8)
  pet::render("hello world", &s_live, out, 5);
  TEST_ASSERT_EQUAL_STRING("hell", out);
  TEST_ASSERT_EQUAL_UINT32(4, (uint32_t)strlen(out));

  // Truncation on rendered token: "cpu 50%" truncated to 6 bytes incl. NUL -> "cpu 5"
  pet::render("cpu {cpu}", &s_live, out, 6);
  TEST_ASSERT_EQUAL_STRING("cpu 5", out);
}

// ============================================================================
// §4.2 & §8: Template page counts and exact texts
// ============================================================================

void test_pet_templates_count_and_text() {
  // pageCount for each mood (§4.2, §8)
  TEST_ASSERT_EQUAL_UINT8(1, pet::pageCount(pet::Mood::Waiting));
  TEST_ASSERT_EQUAL_UINT8(2, pet::pageCount(pet::Mood::Asleep));
  TEST_ASSERT_EQUAL_UINT8(3, pet::pageCount(pet::Mood::Chill));
  TEST_ASSERT_EQUAL_UINT8(3, pet::pageCount(pet::Mood::Vibing));
  TEST_ASSERT_EQUAL_UINT8(3, pet::pageCount(pet::Mood::Grinding));
  TEST_ASSERT_EQUAL_UINT8(3, pet::pageCount(pet::Mood::Cooking));
  TEST_ASSERT_EQUAL_UINT8(3, pet::pageCount(pet::Mood::Meltdown));

  // templateFor out of range returns nullptr (§4.2, §8)
  TEST_ASSERT_NULL(pet::templateFor(pet::Mood::Waiting, 1));
  TEST_ASSERT_NULL(pet::templateFor(pet::Mood::Asleep, 2));
  TEST_ASSERT_NULL(pet::templateFor(pet::Mood::Chill, 3));
  TEST_ASSERT_NULL(pet::templateFor(pet::Mood::Vibing, 3));
  TEST_ASSERT_NULL(pet::templateFor(pet::Mood::Grinding, 3));
  TEST_ASSERT_NULL(pet::templateFor(pet::Mood::Cooking, 3));
  TEST_ASSERT_NULL(pet::templateFor(pet::Mood::Meltdown, 3));
  TEST_ASSERT_NULL(pet::templateFor(pet::Mood::Vibing, 255));

  // Exact template text for all 18 templates (§4.2, §8):
  // Waiting (1 page)
  TEST_ASSERT_EQUAL_STRING("waiting for SystemMonitor on USB...",
                           pet::templateFor(pet::Mood::Waiting, 0));

  // Asleep (2 pages)
  TEST_ASSERT_EQUAL_STRING("no data for a while. is SystemMonitor running?",
                           pet::templateFor(pet::Mood::Asleep, 0));
  TEST_ASSERT_EQUAL_STRING("zzz... wake me up when the pc is back.",
                           pet::templateFor(pet::Mood::Asleep, 1));

  // Chill (3 pages)
  TEST_ASSERT_EQUAL_STRING("cpu {cpu} at {cpu_temp}. ice cold. we chillin.",
                           pet::templateFor(pet::Mood::Chill, 0));
  TEST_ASSERT_EQUAL_STRING("ram {ram}. plenty of room, no stress.",
                           pet::templateFor(pet::Mood::Chill, 1));
  TEST_ASSERT_EQUAL_STRING("gpu {gpu} at {gpu_temp}. lowkey peaceful rn.",
                           pet::templateFor(pet::Mood::Chill, 2));

  // Vibing (3 pages)
  TEST_ASSERT_EQUAL_STRING("cpu {cpu}, gpu {gpu}. steady vibes, no cap.",
                           pet::templateFor(pet::Mood::Vibing, 0));
  TEST_ASSERT_EQUAL_STRING("temps {cpu_temp} / {gpu_temp}. all good fr.",
                           pet::templateFor(pet::Mood::Vibing, 1));
  TEST_ASSERT_EQUAL_STRING("fans at {fan}. smooth sailing.",
                           pet::templateFor(pet::Mood::Vibing, 2));

  // Grinding (3 pages)
  TEST_ASSERT_EQUAL_STRING("cpu {cpu} at {cpu_clock}. we grinding rn.",
                           pet::templateFor(pet::Mood::Grinding, 0));
  TEST_ASSERT_EQUAL_STRING("gpu {gpu} pulling {gpu_w}. locked in.",
                           pet::templateFor(pet::Mood::Grinding, 1));
  TEST_ASSERT_EQUAL_STRING("ram {ram}. big brain workload.",
                           pet::templateFor(pet::Mood::Grinding, 2));

  // Cooking (3 pages)
  TEST_ASSERT_EQUAL_STRING("fans at {fan}. sweating fr. maybe close a tab or two.",
                           pet::templateFor(pet::Mood::Cooking, 0));
  TEST_ASSERT_EQUAL_STRING("cpu {cpu_temp}, gpu {gpu_temp}. getting toasty in here.",
                           pet::templateFor(pet::Mood::Cooking, 1));
  TEST_ASSERT_EQUAL_STRING("gpu pulling {gpu_w}. kinda cooked ngl.",
                           pet::templateFor(pet::Mood::Cooking, 2));

  // Meltdown (3 pages)
  TEST_ASSERT_EQUAL_STRING("cpu {cpu_temp}!! not a drill. save your work.",
                           pet::templateFor(pet::Mood::Meltdown, 0));
  TEST_ASSERT_EQUAL_STRING("gpu {gpu_temp} at {gpu_w}. i am literally melting.",
                           pet::templateFor(pet::Mood::Meltdown, 1));
  TEST_ASSERT_EQUAL_STRING("fans screaming at {fan}. pls let me rest.",
                           pet::templateFor(pet::Mood::Meltdown, 2));
}

// ============================================================================
// §3.5 & §8: Page auto advance and wrap
// ============================================================================

void test_pet_pages_auto_advance_and_wrap() {
  s_engine.begin(1000, 0);

  feed::clear(s_live);
  s_live.cpu = 40;
  s_live.cpu_temp = 65; // Vibing (3 pages)

  s_engine.tick(&s_live, feed::Link::Ok, 0);
  TEST_ASSERT_EQUAL_UINT8(1, s_engine.page());
  TEST_ASSERT_EQUAL_UINT8(3, s_engine.pages());
  TEST_ASSERT_EQUAL_STRING("cpu 40%, gpu --. steady vibes, no cap.", s_engine.message());

  // 1 ms before PAGE_MS (29999 ms): page does not advance (§8)
  s_engine.tick(&s_live, feed::Link::Ok, 29999);
  TEST_ASSERT_EQUAL_UINT8(1, s_engine.page());

  // Exactly at PAGE_MS (30000 ms): advances to page 2 (§3.5, §8)
  s_engine.tick(&s_live, feed::Link::Ok, 30000);
  TEST_ASSERT_EQUAL_UINT8(2, s_engine.page());
  TEST_ASSERT_EQUAL_STRING("temps 65C / --. all good fr.", s_engine.message());

  // At 60000 ms: advances to page 3
  s_engine.tick(&s_live, feed::Link::Ok, 60000);
  TEST_ASSERT_EQUAL_UINT8(3, s_engine.page());
  TEST_ASSERT_EQUAL_STRING("fans at --. smooth sailing.", s_engine.message());

  // At 90000 ms: wraps to page 1 (§3.5, §8)
  s_engine.tick(&s_live, feed::Link::Ok, 90000);
  TEST_ASSERT_EQUAL_UINT8(1, s_engine.page());
  TEST_ASSERT_EQUAL_STRING("cpu 40%, gpu --. steady vibes, no cap.", s_engine.message());

  // Wrap check for Asleep (2 pages: 1 -> 2 -> 1)
  s_engine.begin(1000, 0);
  s_engine.tick(&s_live, feed::Link::Lost, 0); // Asleep
  TEST_ASSERT_EQUAL_UINT8(1, s_engine.page());
  TEST_ASSERT_EQUAL_UINT8(2, s_engine.pages());

  s_engine.tick(&s_live, feed::Link::Lost, 30000);
  TEST_ASSERT_EQUAL_UINT8(2, s_engine.page());

  s_engine.tick(&s_live, feed::Link::Lost, 60000);
  TEST_ASSERT_EQUAL_UINT8(1, s_engine.page()); // wrapped to 1

  // Wrap check for Waiting (1 page: 1 -> 1)
  s_engine.begin(1000, 0);
  s_engine.tick(&s_live, feed::Link::Waiting, 0);
  TEST_ASSERT_EQUAL_UINT8(1, s_engine.page());
  s_engine.tick(&s_live, feed::Link::Waiting, 30000);
  TEST_ASSERT_EQUAL_UINT8(1, s_engine.page());
}

// ============================================================================
// §3.5 & §8: tap advances page and wraps
// ============================================================================

void test_pet_pages_tap() {
  s_engine.begin(1000, 0);

  feed::clear(s_live);
  s_live.cpu = 40;
  s_live.cpu_temp = 65; // Vibing (3 pages)

  s_engine.tick(&s_live, feed::Link::Ok, 0);
  TEST_ASSERT_EQUAL_UINT8(1, s_engine.page());

  // tap() immediately moves to next page (§3.5, §8)
  s_engine.tap();
  TEST_ASSERT_EQUAL_UINT8(2, s_engine.page());
  TEST_ASSERT_EQUAL_STRING("temps 65C / --. all good fr.", s_engine.message());

  s_engine.tap();
  TEST_ASSERT_EQUAL_UINT8(3, s_engine.page());
  TEST_ASSERT_EQUAL_STRING("fans at --. smooth sailing.", s_engine.message());

  // tap() wraps to page 1
  s_engine.tap();
  TEST_ASSERT_EQUAL_UINT8(1, s_engine.page());
  TEST_ASSERT_EQUAL_STRING("cpu 40%, gpu --. steady vibes, no cap.", s_engine.message());
}

// ============================================================================
// §3.5, §8 & §11 P2A-6: tap priority over auto advance on next tick
// ============================================================================

void test_pet_pages_tap_priority_over_auto_advance() {
  // Source: §8 & §11 P2A-6: "a tap 1 ms before PAGE_MS is due. On the next tick,
  // the page stays as the tap set it and the timer restarts there."
  s_engine.begin(1000, 0);

  feed::clear(s_live);
  s_live.cpu = 40;
  s_live.cpu_temp = 65; // Vibing

  s_engine.tick(&s_live, feed::Link::Ok, 0); // page 1, timer starts at 0

  // At 29999 ms (1 ms before PAGE_MS): user taps!
  s_engine.tap(); // moves to page 2 immediately
  TEST_ASSERT_EQUAL_UINT8(2, s_engine.page());

  // Tick at 30000 ms:
  // "The page timer restarts at the next tick's nowMs. On that tick, the reset
  // happens instead of an auto advance: no auto advance on that tick." (§3.5)
  s_engine.tick(&s_live, feed::Link::Ok, 30000);
  TEST_ASSERT_EQUAL_UINT8(2, s_engine.page()); // stays 2, does NOT advance to 3!

  // Next auto advance occurs at 30000 + PAGE_MS = 60000 ms
  s_engine.tick(&s_live, feed::Link::Ok, 59999);
  TEST_ASSERT_EQUAL_UINT8(2, s_engine.page());

  s_engine.tick(&s_live, feed::Link::Ok, 60000);
  TEST_ASSERT_EQUAL_UINT8(3, s_engine.page()); // auto advances to 3
}

// ============================================================================
// §3.5 & §8: Mood change resets page to 1
// ============================================================================

void test_pet_pages_mood_change_resets_page_to_1() {
  s_engine.begin(1000, 0);

  feed::clear(s_live);
  s_live.cpu = 40;
  s_live.cpu_temp = 65; // Vibing

  s_engine.tick(&s_live, feed::Link::Ok, 0);
  s_engine.tap(); // advance to page 2
  TEST_ASSERT_EQUAL_UINT8(2, s_engine.page());

  // Link becomes Lost at 1000 ms: immediate mood change to Asleep!
  // Source: §3.2 & §3.5: "On every mood change: page becomes 1..."
  s_engine.tick(&s_live, feed::Link::Lost, 1000);
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Asleep);
  TEST_ASSERT_EQUAL_UINT8(1, s_engine.page());
}

// ============================================================================
// §3.5 & §8: Message is frozen between page and mood changes
// ============================================================================

void test_pet_pages_message_frozen_between_changes() {
  // Source: §3.5 & §8: "The message is frozen between page and mood changes. It is not
  // re-rendered when values change. This stops the typewriter from restarting every second."
  s_engine.begin(1000, 0);

  feed::clear(s_live);
  s_live.cpu = 30;
  s_live.cpu_temp = 65; // Vibing

  s_engine.tick(&s_live, feed::Link::Ok, 0);
  char initial_msg[pet::MSG_LEN];
  strncpy(initial_msg, s_engine.message(), sizeof(initial_msg));
  TEST_ASSERT_EQUAL_STRING("cpu 30%, gpu --. steady vibes, no cap.", initial_msg);

  // Next tick: cpu value changes to 50, but mood is still Vibing and no page change
  s_live.cpu = 50;
  s_engine.tick(&s_live, feed::Link::Ok, 1000);

  // Message must remain frozen!
  TEST_ASSERT_EQUAL_STRING(initial_msg, s_engine.message());
}

// ============================================================================
// §2, §8 & §11 P2A-2: Snapshot from engine's own Live copy
// ============================================================================

void test_pet_snapshot_live_copy() {
  // Source: §8 & §11 P2A-2: "after tick(&live, Ok, …), change the static live object,
  // then tap(). The new page must render the values as they were at the tick."
  s_engine.begin(1000, 0);

  feed::clear(s_live);
  s_live.cpu = 35;
  s_live.cpu_temp = 48;
  s_live.gpu_temp = 52; // Vibing

  s_engine.tick(&s_live, feed::Link::Ok, 0); // engine captures its own copy

  // Mutate s_live outside the engine
  s_live.cpu_temp = 99;
  s_live.gpu_temp = 99;

  // tap() advances to page 2: "temps {cpu_temp} / {gpu_temp}. all good fr."
  // It must render using the engine's snapshot (48C / 52C), NOT the mutated values!
  s_engine.tap();
  TEST_ASSERT_EQUAL_UINT8(2, s_engine.page());
  TEST_ASSERT_EQUAL_STRING("temps 48C / 52C. all good fr.", s_engine.message());
}

// ============================================================================
// §3.2, §8 & §11 P2A-19: Null live after data preserves mood
// ============================================================================

void test_pet_null_live_after_data_preserves_mood() {
  // Source: §8 & §11 P2A-19: "tick with a Cooking live, then tick with nullptr (link Ok)
  // for 6000 ms. The mood stays Cooking."
  s_engine.begin(1000, 0);

  feed::clear(s_live);
  s_live.cpu_temp = 80; // Cooking

  s_engine.tick(&s_live, feed::Link::Ok, 0);
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Cooking);

  // Ticks with live == nullptr over 6000 ms: mood remains Cooking using engine's copy
  for (uint32_t t = 1000; t <= 6000; t += 1000) {
    s_engine.tick(nullptr, feed::Link::Ok, t);
    TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Cooking);
  }
}

// ============================================================================
// §3.6 & §8: Saving (needsSave and markSaved)
// ============================================================================

void test_pet_saving_logic() {
  // Source: §3.6 & §8:
  // - begin records nowMs as last save time and given AURA as saved value
  // - needsSave is false before SAVE_MS (60000 ms)
  // - needsSave is false when AURA is unchanged
  // - needsSave is true after both conditions hold
  // - markSaved clears it
  s_engine.begin(1000, 1000);

  // 1. Time diff = 0, aura unchanged -> false
  TEST_ASSERT_FALSE(s_engine.needsSave(1000));

  // 2. Time diff >= SAVE_MS (61000 - 1000 = 60000), but aura unchanged -> false
  TEST_ASSERT_FALSE(s_engine.needsSave(61000));

  // 3. Trigger an AURA change
  feed::clear(s_live);
  s_live.cpu = 40;
  s_live.cpu_temp = 65; // Vibing (+1)
  // Ticks spaced <= 2000 ms to satisfy §3.3 cap: 1000 adds 0 ms (first tick), then 2000..11000 adds 10x1000 ms = 10000 ms
  for (uint32_t t = 1000; t <= 11000; t += 1000) {
    s_engine.tick(&s_live, feed::Link::Ok, t);
  }
  TEST_ASSERT_EQUAL_INT32(1001, s_engine.aura());

  // Aura changed (1001 != 1000), but time diff < SAVE_MS (20000 - 1000 = 19000 < 60000) -> false
  TEST_ASSERT_FALSE(s_engine.needsSave(20000));

  // 1 ms before SAVE_MS (60999 - 1000 = 59999 < 60000) -> false
  TEST_ASSERT_FALSE(s_engine.needsSave(60999));

  // Exactly at SAVE_MS (61000 - 1000 = 60000) AND aura differs -> TRUE!
  TEST_ASSERT_TRUE(s_engine.needsSave(61000));

  // 4. markSaved(61000) stores 1001 as saved value and 61000 as last save time
  s_engine.markSaved(61000);
  TEST_ASSERT_FALSE(s_engine.needsSave(61000));

  // Later time with no new AURA change -> false
  TEST_ASSERT_FALSE(s_engine.needsSave(125000));

  // 5. Inspector B item d: Change AURA again after markSaved:
  // Step AURA to 1002 with 10 ticks (10000 ms of Ok time) from 62000 to 71000
  for (uint32_t t = 62000; t <= 71000; t += 1000) {
    s_engine.tick(&s_live, feed::Link::Ok, t);
  }
  TEST_ASSERT_EQUAL_INT32(1002, s_engine.aura());

  // needsSave false at markSavedMs + 59999 (61000 + 59999 = 120999 ms)
  TEST_ASSERT_FALSE(s_engine.needsSave(120999));

  // needsSave true at markSavedMs + 60000 (61000 + 60000 = 121000 ms)
  TEST_ASSERT_TRUE(s_engine.needsSave(121000));

  // 6. Inspector B item d: Repeat after a second begin
  s_engine.begin(2000, 200000);
  TEST_ASSERT_FALSE(s_engine.needsSave(200000));
  TEST_ASSERT_FALSE(s_engine.needsSave(260000)); // unchanged aura

  // Change AURA after second begin: tick 200000 (adds 0 ms), then 201000..210000 (adds 10000 ms)
  s_engine.tick(&s_live, feed::Link::Ok, 200000);
  for (uint32_t t = 201000; t <= 210000; t += 1000) {
    s_engine.tick(&s_live, feed::Link::Ok, t);
  }
  TEST_ASSERT_EQUAL_INT32(2001, s_engine.aura());

  // needsSave false before SAVE_MS (200000 + 59999 = 259999 ms)
  TEST_ASSERT_FALSE(s_engine.needsSave(259999));
  // needsSave true at SAVE_MS (200000 + 60000 = 260000 ms)
  TEST_ASSERT_TRUE(s_engine.needsSave(260000));

  // markSaved at 260000
  s_engine.markSaved(260000);
  TEST_ASSERT_FALSE(s_engine.needsSave(260000));

  // Change AURA again: tick 261000..270000 (adds 10000 ms) -> AURA becomes 2002
  for (uint32_t t = 261000; t <= 270000; t += 1000) {
    s_engine.tick(&s_live, feed::Link::Ok, t);
  }
  TEST_ASSERT_EQUAL_INT32(2002, s_engine.aura());

  // needsSave false at markSavedMs + 59999 (260000 + 59999 = 319999 ms)
  TEST_ASSERT_FALSE(s_engine.needsSave(319999));
  // needsSave true at markSavedMs + 60000 (260000 + 60000 = 320000 ms)
  TEST_ASSERT_TRUE(s_engine.needsSave(320000));
}

// ============================================================================
// §2, §8 & §11 P2A-20, P2A-24 & Inspector B item e: Second begin resets all state
// ============================================================================

void test_pet_second_begin_resets_all_state() {
  // Source: §8 & §11 P2A-20, P2A-24 & Inspector B item e:
  // "make stale candidate or pending-tap state observable (e.g. tap pending and candidate held
  // just before the second begin, then show the next ticks behave like a fresh object, incl.
  // page timer from the first tick)."

  // Step 1: Build up accumulated state
  s_engine.begin(1000, 0);

  feed::clear(s_live);
  s_live.cpu = 40;
  s_live.cpu_temp = 65; // Vibing

  s_engine.tick(&s_live, feed::Link::Ok, 0);

  // Run to 10000 ms to produce a step (lastDelta = 1, lastDeltaMs = 10000)
  for (uint32_t t = 1000; t <= 10000; t += 1000) {
    s_engine.tick(&s_live, feed::Link::Ok, t);
  }
  TEST_ASSERT_EQUAL_INT32(1001, s_engine.aura());
  TEST_ASSERT_EQUAL_INT32(1, s_engine.lastDelta());

  // Add 1000 ms partial Ok-time counter
  s_engine.tick(&s_live, feed::Link::Ok, 11000);

  // Start candidate Cooking and hold it for 3000 ms (12000 to 15000)
  feed::Live live_cooking;
  feed::clear(live_cooking);
  live_cooking.cpu_temp = 80;
  s_engine.tick(&live_cooking, feed::Link::Ok, 12000);
  s_engine.tick(&live_cooking, feed::Link::Ok, 15000); // held 3000 ms out of 5000 ms

  // Tap to page 2 (tap pending state held just before second begin)
  s_engine.tap();
  TEST_ASSERT_EQUAL_UINT8(2, s_engine.page());

  // Step 2: Call begin again with new aura and nowMs (§2, §8)
  s_engine.begin(2500, 50000);

  // Step 3: Verify all values in §2 list:
  // - AURA is the clamped value (2500)
  TEST_ASSERT_EQUAL_INT32(2500, s_engine.aura());

  // - saved value is that AURA, last save time is nowMs (needsSave is false)
  TEST_ASSERT_FALSE(s_engine.needsSave(50000));
  TEST_ASSERT_FALSE(s_engine.needsSave(120000)); // unchanged aura

  // - mood is Waiting
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Waiting);

  // - page and pages are 0
  TEST_ASSERT_EQUAL_UINT8(0, s_engine.page());
  TEST_ASSERT_EQUAL_UINT8(0, s_engine.pages());

  // - message is ""
  TEST_ASSERT_EQUAL_STRING("", s_engine.message());

  // - lastDelta and lastDeltaMs are 0
  TEST_ASSERT_EQUAL_INT32(0, s_engine.lastDelta());
  TEST_ASSERT_EQUAL_UINT32(0, s_engine.lastDeltaMs());

  // Step 4: Show next ticks behave like a fresh object (Inspector B item e):
  // 4a. First tick at 50000 with Vibing live:
  // - rawMood Vibing -> immediate mood Vibing!
  // - page becomes 1, pages becomes 3, message rendered
  // - page timer starts at 50000
  // - first tick adds no time to Ok-time counter (§3.3)
  s_engine.tick(&s_live, feed::Link::Ok, 50000);
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Vibing);
  TEST_ASSERT_EQUAL_UINT8(1, s_engine.page());
  TEST_ASSERT_EQUAL_UINT8(3, s_engine.pages());
  TEST_ASSERT_EQUAL_STRING("cpu 40%, gpu --. steady vibes, no cap.", s_engine.message());

  // 4b. Observable stale candidate check:
  // If candidate Cooking (held 3000 ms before begin) had leaked across begin(),
  // holding Cooking for 2000 ms more (e.g. 50000 to 52000) would promote it (3000 + 2000 = 5000).
  // Because begin() cleared candidate state, Cooking candidate starts fresh at 51000!
  s_engine.tick(&live_cooking, feed::Link::Ok, 51000); // Cooking candidate begins at 51000
  s_engine.tick(&live_cooking, feed::Link::Ok, 54000); // held 3000 ms < MOOD_HOLD_MS 5000
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Vibing); // STILL Vibing!

  s_engine.tick(&live_cooking, feed::Link::Ok, 55999); // held 4999 ms < MOOD_HOLD_MS 5000
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Vibing); // STILL Vibing!

  s_engine.tick(&live_cooking, feed::Link::Ok, 56000); // held 5000 ms == MOOD_HOLD_MS 5000
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Cooking); // Changes to Cooking!

  // 4c. Observable page timer from the first tick (and no stale tap suppression):
  s_engine.begin(3000, 100000);
  // Put a pending tap before first tick (under §3.5 tap before first tick does nothing)
  s_engine.tap();
  // First tick at 100000 starts page timer at 100000, page is 1
  s_engine.tick(&s_live, feed::Link::Ok, 100000);
  TEST_ASSERT_EQUAL_UINT8(1, s_engine.page());

  // 1 ms before PAGE_MS (100000 + 29999 = 129999 ms) -> page is still 1
  s_engine.tick(&s_live, feed::Link::Ok, 129999);
  TEST_ASSERT_EQUAL_UINT8(1, s_engine.page());

  // Exactly at PAGE_MS (100000 + 30000 = 130000 ms) -> auto advances to page 2!
  // Proves page timer measured from first tick (100000) and auto-advance was not suppressed
  s_engine.tick(&s_live, feed::Link::Ok, 130000);
  TEST_ASSERT_EQUAL_UINT8(2, s_engine.page());
}

// ============================================================================
// §2, §3.2, §3.3, §3.5, §3.6 & Inspector B item f: Wraparound tests
// ============================================================================

// f1. Mood hold timer wraparound (MOOD_HOLD_MS = 5000 ms)
// Window crosses 0xFFFFFFFF -> 0
void test_pet_wraparound_mood_hold() {
  s_engine.begin(1000, 0xFFFFFF00UL); // 2^32 - 256

  feed::Live live_vibing;
  feed::clear(live_vibing);
  live_vibing.cpu = 40;
  live_vibing.cpu_temp = 65; // Vibing

  feed::Live live_cooking;
  feed::clear(live_cooking);
  live_cooking.cpu_temp = 80; // Cooking

  // First tick at 0xFFFFFF00UL establishes Vibing mood
  s_engine.tick(&live_vibing, feed::Link::Ok, 0xFFFFFF00UL);
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Vibing);

  // Candidate Cooking begins at 0xFFFFFF00UL
  s_engine.tick(&live_cooking, feed::Link::Ok, 0xFFFFFF00UL);

  // Check just before threshold: 4999 ms held across wrap
  // nowMs = 0xFFFFFF00UL + 4999UL = 4743UL (0x00001287UL)
  // Hand calc: (uint32_t)(4743 - 0xFFFFFF00) = 4743 - (2^32 - 256) = 4743 + 256 = 4999 ms < 5000 ms
  s_engine.tick(&live_cooking, feed::Link::Ok, 4743UL);
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Vibing);

  // Check exactly at threshold: 5000 ms held across wrap
  // nowMs = 0xFFFFFF00UL + 5000UL = 4744UL (0x00001288UL)
  // Hand calc: (uint32_t)(4744 - 0xFFFFFF00) = 4744 + 256 = 5000 ms == MOOD_HOLD_MS
  s_engine.tick(&live_cooking, feed::Link::Ok, 4744UL);
  TEST_ASSERT_TRUE(s_engine.mood() == pet::Mood::Cooking);
}

// f2. AURA step timer wraparound (AURA_STEP_MS = 10000 ms)
// Ok-time accumulation crossing 0xFFFFFFFF -> 0
void test_pet_wraparound_aura_step() {
  const uint32_t anchor = 0xFFFFDA00UL; // 2^32 - 9728
  s_engine.begin(1000, anchor);

  feed::clear(s_live);
  s_live.cpu = 40;
  s_live.cpu_temp = 65; // Vibing

  // First tick at anchor (adds 0 ms)
  s_engine.tick(&s_live, feed::Link::Ok, anchor);

  // 9 ticks of 1000 ms each = 9000 ms Ok time accumulated
  for (uint32_t i = 1; i <= 9; ++i) {
    uint32_t t = anchor + i * 1000UL;
    s_engine.tick(&s_live, feed::Link::Ok, t);
    TEST_ASSERT_EQUAL_INT32(1000, s_engine.aura());
  }

  // Tick 10: 999 ms later, crossing 0xFFFFFFFF to 271UL (0x0000010FUL)
  // Hand calc: (uint32_t)(271 - (2^32 - 9728 + 9000)) = 271 + 728 = 999 ms <= 2000 ms cap
  // Total Ok counter = 9000 + 999 = 9999 ms < 10000 ms (just before threshold)
  s_engine.tick(&s_live, feed::Link::Ok, 271UL);
  TEST_ASSERT_EQUAL_INT32(1000, s_engine.aura());

  // Tick 11: 1 ms later, at 272UL (0x00000110UL)
  // Hand calc: (uint32_t)(272 - 271) = 1 ms
  // Total Ok counter = 9999 + 1 = 10000 ms == AURA_STEP_MS!
  // AURA steps to 1001!
  s_engine.tick(&s_live, feed::Link::Ok, 272UL);
  TEST_ASSERT_EQUAL_INT32(1001, s_engine.aura());
  TEST_ASSERT_EQUAL_INT32(1, s_engine.lastDelta());
  TEST_ASSERT_EQUAL_UINT32(272UL, s_engine.lastDeltaMs());
}

// f3. Page advance timer wraparound (PAGE_MS = 30000 ms)
// Window crosses 0xFFFFFFFF -> 0
void test_pet_wraparound_page_advance() {
  const uint32_t anchor = 0xFFFF9000UL; // 2^32 - 28672
  s_engine.begin(1000, anchor);

  feed::clear(s_live);
  s_live.cpu = 40;
  s_live.cpu_temp = 65; // Vibing

  // First tick starts page timer at anchor, page is 1
  s_engine.tick(&s_live, feed::Link::Ok, anchor);
  TEST_ASSERT_EQUAL_UINT8(1, s_engine.page());

  // Check just before threshold: 29999 ms elapsed across wrap
  // nowMs = 0xFFFF9000UL + 29999UL = (2^32 - 28672) + 29999 = 1327UL (0x0000052FUL)
  // Hand calc: (uint32_t)(1327 - 0xFFFF9000) = 1327 + 28672 = 29999 ms < 30000 ms
  s_engine.tick(&s_live, feed::Link::Ok, 1327UL);
  TEST_ASSERT_EQUAL_UINT8(1, s_engine.page());

  // Check exactly at threshold: 30000 ms elapsed across wrap
  // nowMs = 0xFFFF9000UL + 30000UL = 1328UL (0x00000530UL)
  // Hand calc: (uint32_t)(1328 - 0xFFFF9000) = 1328 + 28672 = 30000 ms == PAGE_MS
  s_engine.tick(&s_live, feed::Link::Ok, 1328UL);
  TEST_ASSERT_EQUAL_UINT8(2, s_engine.page()); // auto advances to page 2!
}

// f4. Save timer wraparound (SAVE_MS = 60000 ms)
// Window crosses 0xFFFFFFFF -> 0
void test_pet_wraparound_save() {
  const uint32_t anchor = 0xFFFF5000UL; // 2^32 - 45056
  s_engine.begin(1000, anchor); // saved aura 1000, save time anchor

  feed::clear(s_live);
  s_live.cpu = 40;
  s_live.cpu_temp = 65; // Vibing

  // Step AURA to 1001 with 10 ticks of 1000 ms (anchor to anchor + 10000)
  s_engine.tick(&s_live, feed::Link::Ok, anchor);
  for (uint32_t i = 1; i <= 10; ++i) {
    s_engine.tick(&s_live, feed::Link::Ok, anchor + i * 1000UL);
  }
  TEST_ASSERT_EQUAL_INT32(1001, s_engine.aura());

  // Check just before threshold: 59999 ms elapsed across wrap
  // nowMs = 0xFFFF5000UL + 59999UL = (2^32 - 45056) + 59999 = 14943UL (0x00003A5FUL)
  // Hand calc: (uint32_t)(14943 - 0xFFFF5000) = 14943 + 45056 = 59999 ms < 60000 ms
  TEST_ASSERT_FALSE(s_engine.needsSave(14943UL));

  // Check exactly at threshold: 60000 ms elapsed across wrap
  // nowMs = 0xFFFF5000UL + 60000UL = 14944UL (0x00003A60UL)
  // Hand calc: (uint32_t)(14944 - 0xFFFF5000) = 14944 + 45056 = 60000 ms == SAVE_MS
  TEST_ASSERT_TRUE(s_engine.needsSave(14944UL));
}

// ============================================================================
// Unity test runner
// ============================================================================
// ============================================================================
// PHASE14 §2, §5, §11.7: pet::Scale / pet::scaled
// (the drawing code that uses them needs TFT_eSPI and is not native-testable)
// ============================================================================

void test_pet_scaled_identity() {
  const pet::Scale one = {1, 1};
  for (int32_t v = -200; v <= 200; ++v) TEST_ASSERT_EQUAL_INT32(v, pet::scaled(v, one));
  const int32_t edges[] = {INT32_MIN, INT32_MIN + 1, -1000000, 1000000, INT32_MAX};
  for (int32_t v : edges) TEST_ASSERT_EQUAL_INT32(v, pet::scaled(v, one));
}

void test_pet_scaled_home_values() {
  // §5 table for {4,5}; §4: 160x140 becomes the 128x112 pet box
  const pet::Scale home = {4, 5};
  const int32_t table[][2] = {{0, 0},    {1, 1},    {2, 2},     {14, 11},   {-14, -11},
                              {74, 59},  {80, 64},  {60, 48},   {140, 112}, {160, 128},
                              {-1, -1},  {-2, -2},  {-74, -59}, {-160, -128}};
  for (const auto& row : table) TEST_ASSERT_EQUAL_INT32(row[1], pet::scaled(row[0], home));
}

void test_pet_scaled_rounds_half_away_from_zero() {
  const pet::Scale half = {1, 2};
  TEST_ASSERT_EQUAL_INT32(3, pet::scaled(5, half));
  TEST_ASSERT_EQUAL_INT32(-3, pet::scaled(-5, half));
  TEST_ASSERT_EQUAL_INT32(1, pet::scaled(1, half));
  TEST_ASSERT_EQUAL_INT32(-1, pet::scaled(-1, half));
  TEST_ASSERT_EQUAL_INT32(2, pet::scaled(3, half));
  TEST_ASSERT_EQUAL_INT32(-2, pet::scaled(-3, half));
  const pet::Scale third = {1, 3};            // odd den: below and above one half
  TEST_ASSERT_EQUAL_INT32(0, pet::scaled(1, third));
  TEST_ASSERT_EQUAL_INT32(0, pet::scaled(-1, third));
  TEST_ASSERT_EQUAL_INT32(1, pet::scaled(2, third));
  TEST_ASSERT_EQUAL_INT32(-1, pet::scaled(-2, third));
  const pet::Scale up = {3, 2};               // enlarging: 4.5 -> 5
  TEST_ASSERT_EQUAL_INT32(5, pet::scaled(3, up));
  TEST_ASSERT_EQUAL_INT32(-5, pet::scaled(-3, up));
}

void test_pet_scaled_is_symmetric_and_nearest() {
  const pet::Scale scales[] = {{1, 1}, {4, 5}, {1, 2}, {1, 3}, {2, 3}, {3, 2}, {5, 4}, {7, 8}};
  for (const pet::Scale& k : scales) {
    for (int32_t v = -200; v <= 200; ++v) {
      const int32_t r = pet::scaled(v, k);
      TEST_ASSERT_EQUAL_INT32(-r, pet::scaled(-v, k));
      // |r - v*num/den| <= 1/2, and an exact half goes away from zero
      const int32_t mag = v < 0 ? -v : v;
      TEST_ASSERT_EQUAL_INT32((2 * mag * k.num + k.den) / (2 * k.den), r < 0 ? -r : r);
      TEST_ASSERT_TRUE(v >= 0 ? r >= 0 : r <= 0);
    }
  }
}

void test_pet_scaled_invalid_scale_is_identity() {
  // §2: num <= 0 or den <= 0 means {1,1}; §11.7: a field left out of brace init is {0,0}
  const pet::Scale bad[] = {{0, 0},  {0, 5},   {4, 0},         {-4, 5},
                            {4, -5}, {-4, -5}, {INT32_MIN, 1}, {1, INT32_MIN}};
  const int32_t values[] = {INT32_MIN, -160, -5, -1, 0, 1, 5, 160, INT32_MAX};
  for (const pet::Scale& k : bad)
    for (int32_t v : values) TEST_ASSERT_EQUAL_INT32(v, pet::scaled(v, k));
  const pet::Scale omitted = {};
  TEST_ASSERT_EQUAL_INT32(160, pet::scaled(160, omitted));
  const pet::Scale partial = {4};
  TEST_ASSERT_EQUAL_INT32(160, pet::scaled(160, partial));
}

void test_pet_scaled_large_values_do_not_overflow() {
  // §11.7: int64 intermediate
  const pet::Scale home = {4, 5};
  TEST_ASSERT_EQUAL_INT32(800000, pet::scaled(1000000, home));
  TEST_ASSERT_EQUAL_INT32(-800000, pet::scaled(-1000000, home));
  // v * num no longer fits in int32 from here on
  TEST_ASSERT_EQUAL_INT32(1600000000, pet::scaled(2000000000, home));
  TEST_ASSERT_EQUAL_INT32(-1600000000, pet::scaled(-2000000000, home));
  TEST_ASSERT_EQUAL_INT32(1717986918, pet::scaled(INT32_MAX, home));   // .6 -> up
  TEST_ASSERT_EQUAL_INT32(-1717986918, pet::scaled(INT32_MIN, home));  // .4 -> toward zero
  const pet::Scale same = {100000, 100000};
  TEST_ASSERT_EQUAL_INT32(INT32_MAX, pet::scaled(INT32_MAX, same));
  TEST_ASSERT_EQUAL_INT32(-160, pet::scaled(-160, same));
}


static int runAllTests() {
  UNITY_BEGIN();

  // §3.1 & §8: moodWord, rawMood rules, boundaries
  RUN_TEST(test_pet_mood_word);
  RUN_TEST(test_pet_raw_mood_rules);
  RUN_TEST(test_pet_raw_mood_boundaries);

  // §3.4 & §8: level and rank
  RUN_TEST(test_pet_level_and_rank);

  // §3.3: auraDelta
  RUN_TEST(test_pet_aura_deltas);

  // §2 & §8: begin clamping
  RUN_TEST(test_pet_begin_clamping);

  // §2, §3.2 & §3.5: Initial state
  RUN_TEST(test_pet_engine_initial_state);
  RUN_TEST(test_pet_first_tick_waiting);

  // §3.2 & §8: Hysteresis
  RUN_TEST(test_pet_hysteresis_example_table);
  RUN_TEST(test_pet_hysteresis_immediate_transitions);
  RUN_TEST(test_pet_hysteresis_candidate_restart_on_different_mood);

  // §3.3 & §8: AURA stepping, clamping, cap, lost, reconnect
  RUN_TEST(test_pet_aura_vibing_step);
  RUN_TEST(test_pet_aura_cooking_step);
  RUN_TEST(test_pet_aura_cap_per_tick);
  RUN_TEST(test_pet_aura_clamping_limits);
  RUN_TEST(test_pet_aura_no_step_while_lost);
  RUN_TEST(test_pet_aura_mood_after_change_used_for_step);
  RUN_TEST(test_pet_aura_reconnect_preserves_counter);

  // §4.1 & §8: render tokens
  RUN_TEST(test_pet_render_tokens_with_values);
  RUN_TEST(test_pet_render_tokens_missing_values);
  RUN_TEST(test_pet_render_tokens_null_live);
  RUN_TEST(test_pet_render_fan_rules);
  RUN_TEST(test_pet_render_unknown_tokens_and_lone_brace);
  RUN_TEST(test_pet_render_cap_truncation);

  // §4.2 & §8: Templates
  RUN_TEST(test_pet_templates_count_and_text);

  // §3.5 & §8: Pages
  RUN_TEST(test_pet_pages_auto_advance_and_wrap);
  RUN_TEST(test_pet_pages_tap);
  RUN_TEST(test_pet_pages_tap_priority_over_auto_advance);
  RUN_TEST(test_pet_pages_mood_change_resets_page_to_1);
  RUN_TEST(test_pet_pages_message_frozen_between_changes);

  // §8 & §11: Snapshots and second begin
  RUN_TEST(test_pet_snapshot_live_copy);
  RUN_TEST(test_pet_null_live_after_data_preserves_mood);
  RUN_TEST(test_pet_saving_logic);
  RUN_TEST(test_pet_second_begin_resets_all_state);

  // Inspector B item f: Wraparound tests
  RUN_TEST(test_pet_wraparound_mood_hold);
  RUN_TEST(test_pet_wraparound_aura_step);
  RUN_TEST(test_pet_wraparound_page_advance);
  RUN_TEST(test_pet_wraparound_save);

  // PHASE14
  RUN_TEST(test_pet_scaled_identity);
  RUN_TEST(test_pet_scaled_home_values);
  RUN_TEST(test_pet_scaled_rounds_half_away_from_zero);
  RUN_TEST(test_pet_scaled_is_symmetric_and_nearest);
  RUN_TEST(test_pet_scaled_invalid_scale_is_identity);
  RUN_TEST(test_pet_scaled_large_values_do_not_overflow);

  return UNITY_END();
}

#ifdef ARDUINO
void setup() {
  delay(2000);
  runAllTests();
}

void loop() {}
#else
int main(int, char**) { return runAllTests(); }
#endif
