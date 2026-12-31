// Territory and Last pod standing, run natively against MockPodDriver.
#include <unity.h>

#include <string.h>

#include "engine/DrillEngine.h"
#include "engine/Drills.h"
#include "pods/MockPodDriver.h"

void setUp() {}
void tearDown() {}

static bool sameRgb(Rgb a, Rgb b) { return a.r == b.r && a.g == b.g && a.b == b.b; }

static PodTap tapOn(uint8_t slot) {
  PodTap t;
  t.slot = slot;
  t.kind = TapKind::LitStayedOn;
  t.podMs = 0;
  t.hubMillis = 0;
  return t;
}

// Four connected pods that never tap themselves.
struct Rig {
  MockPodDriver pods;
  DrillEngine e;
  uint32_t t = 1000;
  explicit Rig(uint32_t seed = 5) : e(pods, seed) {
    pods.setAutoTap(false);
    pods.begin(4);
    pods.connectAllNow();
  }
  void start(const DrillConfig& cfg) {
    TEST_ASSERT_TRUE(e.start(cfg, t));
    run(3000);
    TEST_ASSERT_EQUAL(DrillPhase::Running, e.phase());
  }
  void run(uint32_t ms) {
    for (const uint32_t end = t + ms; t < end;) e.tick(t += 10);
  }
  // Waits for a pod to start flashing. Returns it, or -1 if the game ended.
  int8_t nextCall() {
    while (e.phase() == DrillPhase::Running && e.litPod() < 0) run(10);
    return e.phase() == DrillPhase::Running ? e.litPod() : (int8_t)-1;
  }
  uint8_t litCount() {
    uint8_t n = 0;
    for (uint8_t i = 0; i < 4; i++) n += pods.lit(i);
    return n;
  }
  uint8_t podOf(uint8_t team) {
    for (uint8_t i = 0; i < 4; i++)
      if (e.teamOf(i) == team) return i;
    TEST_FAIL_MESSAGE("team holds no pod");
    return 0;
  }
};

// ---------------------------------------------------------------- both

static void test_games_need_two_pods() {
  MockPodDriver pods;
  pods.setAutoTap(false);
  pods.begin(4);
  pods.setConnected(2, true);
  DrillEngine e(pods);
  TEST_ASSERT_FALSE(e.start(drills::territory(60000), 0));
  TEST_ASSERT_FALSE(e.start(drills::lastPod(), 0));
  pods.setConnected(0, true);
  TEST_ASSERT_TRUE(e.start(drills::territory(60000), 0));
}

static void test_catalogue_finds_the_games() {
  TEST_ASSERT_EQUAL_STRING("territory", drills::byIndex(drills::kTerritoryIndex, 60000).id);
  TEST_ASSERT_EQUAL_STRING("lastpod", drills::byIndex(7, 60000).id);
  TEST_ASSERT_EQUAL_STRING("reaction", drills::byIndex(0, 60000).id);
}

static void test_every_drill_has_how_to_text_that_fits() {
  for (uint8_t i = 0; i < drills::kCount; i++)
    for (uint8_t l = 0; l < drills::kHowToLines; l++) {
      const size_t n = strlen(drills::howTo(i, l));
      TEST_ASSERT_TRUE(n > 0 && n <= drills::kHowToChars);
    }
}

// ---------------------------------------------------------------- territory

static void test_territory_starts_two_each_and_untouched_is_a_draw() {
  for (uint32_t seed = 1; seed < 30; seed++) {
    Rig g(seed);
    g.start(drills::territory(60000));
    uint8_t red = 0;
    for (uint8_t i = 0; i < 4; i++) {
      red += g.e.teamOf(i) == 0;
      TEST_ASSERT_TRUE(sameRgb(g.pods.colour(i), g.e.teamOf(i) == 0 ? kTeamRed : kTeamBlue));
    }
    TEST_ASSERT_EQUAL(2, red);
    g.run(60000);
    TEST_ASSERT_EQUAL(DrillPhase::Finished, g.e.phase());
    TEST_ASSERT_FALSE(g.e.result().aborted);
    TEST_ASSERT_EQUAL(120, g.e.teamPoints(0));
    TEST_ASSERT_EQUAL(120, g.e.teamPoints(1));
    TEST_ASSERT_EQUAL(0, g.litCount());
  }
}

static void test_territory_steal_moves_points() {
  Rig g;
  g.start(drills::territory(60000));
  g.run(10000);  // 20 each
  const uint8_t p = g.podOf(1);
  g.e.onTap(tapOn(p), g.t);
  TEST_ASSERT_EQUAL(0, g.e.teamOf(p));
  TEST_ASSERT_TRUE(sameRgb(g.pods.colour(p), kTeamRed));
  TEST_ASSERT_EQUAL(1, g.e.steals(0));
  g.run(50000);  // red 3 pods, blue 1
  TEST_ASSERT_EQUAL(DrillPhase::Finished, g.e.phase());
  TEST_ASSERT_EQUAL(20 + 150, g.e.result().hits);
  TEST_ASSERT_EQUAL(20 + 50, g.e.result().misses);
  TEST_ASSERT_EQUAL(1, g.e.result().shotCount);
  TEST_ASSERT_EQUAL(p, g.e.result().shots[0].pod);
  TEST_ASSERT_EQUAL(10000, g.e.result().shots[0].ms);
}

static void test_territory_double_registered_slap_swaps_once() {
  Rig g;
  g.start(drills::territory(60000));
  g.run(2000);
  const uint8_t p = g.podOf(1);
  g.e.onTap(tapOn(p), g.t);
  g.e.onTap(tapOn(p), g.t + 80);
  TEST_ASSERT_EQUAL(0, g.e.teamOf(p));
  g.run(1000);
  g.e.onTap(tapOn(p), g.t);  // a real steal back
  TEST_ASSERT_EQUAL(1, g.e.teamOf(p));
}

static void test_territory_dropped_pod_earns_nothing_and_relights() {
  Rig g;
  g.start(drills::territory(60000));
  const uint8_t p = g.podOf(0);
  g.pods.setConnected(p, false);
  g.run(30000);
  TEST_ASSERT_EQUAL(30, g.e.teamPoints(0));
  TEST_ASSERT_EQUAL(60, g.e.teamPoints(1));
  g.pods.setConnected(p, true);
  g.run(20);
  TEST_ASSERT_TRUE(g.pods.lit(p));
  TEST_ASSERT_TRUE(sameRgb(g.pods.colour(p), kTeamRed));
}

static void test_territory_stop_is_aborted() {
  Rig g;
  g.start(drills::territory(60000));
  g.run(5000);
  g.e.stop(g.t);
  TEST_ASSERT_TRUE(g.e.result().aborted);
  TEST_ASSERT_EQUAL(0, g.litCount());
}

// ---------------------------------------------------------------- last pod standing

static void test_last_pod_all_lit_then_one_flashes() {
  Rig g;
  g.start(drills::lastPod());
  TEST_ASSERT_EQUAL(4, g.litCount());
  TEST_ASSERT_EQUAL(-1, g.e.litPod());
  const int8_t p = g.nextCall();
  TEST_ASSERT_TRUE(p >= 0);
  const Rgb first = g.pods.colour(p);
  g.run(210);
  TEST_ASSERT_FALSE(sameRgb(first, g.pods.colour(p)));  // flashing
  TEST_ASSERT_EQUAL(4, g.litCount());
}

static void test_last_pod_tap_keeps_it_in_and_shrinks_limit() {
  Rig g;
  g.start(drills::lastPod());
  TEST_ASSERT_EQUAL_UINT32(5000, g.e.callLimitMs());
  const int8_t p = g.nextCall();
  const Rgb other = g.pods.colour((p + 1) % 4);
  g.run(1200);
  g.e.onTap(tapOn(p), g.t);
  TEST_ASSERT_EQUAL(1, g.e.result().hits);
  TEST_ASSERT_EQUAL_UINT32(1200, g.e.result().bestMs);
  TEST_ASSERT_EQUAL(4, g.e.podsLeft());
  TEST_ASSERT_TRUE(sameRgb(other, g.pods.colour(p)));  // back to the steady colour
  TEST_ASSERT_EQUAL_UINT32(4700, g.e.callLimitMs());
  TEST_ASSERT_NOT_EQUAL(p, g.nextCall());  // never the same pod twice running
}

static void test_last_pod_tapping_a_steady_pod_does_nothing() {
  Rig g;
  g.start(drills::lastPod());
  const int8_t p = g.nextCall();
  g.e.onTap(tapOn((p + 1) % 4), g.t);
  TEST_ASSERT_EQUAL(p, g.e.litPod());
  TEST_ASSERT_EQUAL(0, g.e.result().hits);
  TEST_ASSERT_EQUAL(4, g.e.podsLeft());
}

static void test_last_pod_missed_pods_stay_out_until_none_left() {
  Rig g;
  g.start(drills::lastPod());
  uint8_t out = 0;
  for (uint8_t left = 4; left > 0; left--) {
    const int8_t p = g.nextCall();
    TEST_ASSERT_TRUE(p >= 0);
    TEST_ASSERT_FALSE(out & (1u << p));  // a pod that's out is never called
    out |= 1u << p;
    while (g.e.litPod() == p) g.run(10);
    TEST_ASSERT_FALSE(g.pods.lit(p));
    TEST_ASSERT_EQUAL(left - 1, g.e.podsLeft());
  }
  TEST_ASSERT_EQUAL(DrillPhase::Finished, g.e.phase());
  TEST_ASSERT_FALSE(g.e.result().aborted);
  TEST_ASSERT_EQUAL(4, g.e.result().misses);
  // 5 + 4.7 + 4.4 + 4.1 s of calls, 1 s lead-in, three gaps of 0.3-0.9 s.
  TEST_ASSERT_TRUE(g.e.result().durationMs > 19000 && g.e.result().durationMs < 23000);
}

static void test_last_pod_always_ends_even_for_a_quick_player() {
  Rig g;
  g.start(drills::lastPod());
  while (g.nextCall() >= 0) {
    const int8_t p = g.e.litPod();
    for (int i = 0; i < 60 && g.e.litPod() == p; i++) g.run(10);
    if (g.e.litPod() == p) g.e.onTap(tapOn(p), g.t);  // 600 ms every time
  }
  TEST_ASSERT_EQUAL(DrillPhase::Finished, g.e.phase());
  TEST_ASSERT_TRUE(g.e.result().durationMs > 30000 && g.e.result().durationMs < 90000);
}

static void test_last_pod_dropout_is_not_a_miss() {
  Rig g;
  g.start(drills::lastPod());
  const int8_t p = g.nextCall();
  g.pods.setConnected(p, false);
  g.run(20);
  TEST_ASSERT_EQUAL(0, g.e.result().misses);
  TEST_ASSERT_EQUAL(4, g.e.podsLeft());
  TEST_ASSERT_NOT_EQUAL(p, g.nextCall());
  g.pods.setConnected(p, true);
  g.run(20);
  TEST_ASSERT_TRUE(g.pods.lit(p));  // still in, so lit again
}

static void test_last_pod_stops_if_every_pod_is_lost() {
  Rig g;
  g.start(drills::lastPod());
  for (uint8_t i = 0; i < 4; i++) g.pods.setConnected(i, false);
  g.run(12000);
  TEST_ASSERT_EQUAL(DrillPhase::Finished, g.e.phase());
  TEST_ASSERT_TRUE(g.e.result().aborted);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_games_need_two_pods);
  RUN_TEST(test_catalogue_finds_the_games);
  RUN_TEST(test_every_drill_has_how_to_text_that_fits);
  RUN_TEST(test_territory_starts_two_each_and_untouched_is_a_draw);
  RUN_TEST(test_territory_steal_moves_points);
  RUN_TEST(test_territory_double_registered_slap_swaps_once);
  RUN_TEST(test_territory_dropped_pod_earns_nothing_and_relights);
  RUN_TEST(test_territory_stop_is_aborted);
  RUN_TEST(test_last_pod_all_lit_then_one_flashes);
  RUN_TEST(test_last_pod_tap_keeps_it_in_and_shrinks_limit);
  RUN_TEST(test_last_pod_tapping_a_steady_pod_does_nothing);
  RUN_TEST(test_last_pod_missed_pods_stay_out_until_none_left);
  RUN_TEST(test_last_pod_always_ends_even_for_a_quick_player);
  RUN_TEST(test_last_pod_dropout_is_not_a_miss);
  RUN_TEST(test_last_pod_stops_if_every_pod_is_lost);
  return UNITY_END();
}
