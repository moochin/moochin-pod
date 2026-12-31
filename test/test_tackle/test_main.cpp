// Feet then hit, run natively against MockPodDriver.
#include <unity.h>

#include "engine/DrillEngine.h"
#include "engine/Drills.h"
#include "pods/MockPodDriver.h"

void setUp() {}
void tearDown() {}

using Step = DrillEngine::TackleStep;
static bool sameRgb(Rgb a, Rgb b) { return a.r == b.r && a.g == b.g && a.b == b.b; }

struct Rig {
  MockPodDriver pods;
  DrillEngine e;
  uint32_t t = 1000;
  explicit Rig(uint32_t seed = 5, uint8_t n = 4) : e(pods, seed) {
    pods.setAutoTap(false);
    pods.begin(4);
    for (uint8_t i = 0; i < n; i++) pods.setConnected(i, true);
    TEST_ASSERT_TRUE(e.start(drills::feetThenHit(), t));
    run(3000);
    TEST_ASSERT_EQUAL(DrillPhase::Running, e.phase());
  }
  void run(uint32_t ms) {
    for (const uint32_t end = t + ms; t < end;) e.tick(t += 10);
  }
  void waitLit() {
    for (int i = 0; i < 500 && e.litPod() < 0; i++) run(10);
    TEST_ASSERT_TRUE(e.litPod() >= 0);
  }
  void tap(uint8_t slot, TapKind kind = TapKind::LitTurnedOff) {
    PodTap p{};
    p.slot = slot;
    p.kind = kind;
    e.onTap(p, t);
  }
  // Start pod and footwork, `footMs` per tap, up to the call being tapped.
  // Returns the number of arc taps.
  uint8_t toHit(uint32_t footMs = 700) {
    waitLit();
    TEST_ASSERT_EQUAL(Step::Ready, e.tackleStep());
    TEST_ASSERT_EQUAL(e.startPod(), e.litPod());
    tap(e.litPod());
    TEST_ASSERT_EQUAL(-1, e.litPod());
    waitLit();
    uint8_t n = 0;
    while (e.tackleStep() != Step::Hit) {
      const int8_t p = e.litPod();
      TEST_ASSERT_TRUE(p >= 0 && p != e.startPod());
      const bool call = e.tackleStep() == Step::Call;
      TEST_ASSERT_TRUE(sameRgb(pods.colour(p), !call ? Rgb{255, 255, 255} : e.tackleSide() ? kTackleRight : kTackleLeft));
      run(footMs);
      tap(p);
      n++;
      TEST_ASSERT_TRUE(e.litPod() != p);
    }
    TEST_ASSERT_TRUE(n == 2 || n == 3);
    TEST_ASSERT_EQUAL(e.startPod(), e.litPod());
    return n;
  }
};

static void test_needs_three_pods() {
  MockPodDriver pods;
  pods.begin(4);
  pods.setConnected(0, true);
  pods.setConnected(1, true);
  DrillEngine e(pods);
  TEST_ASSERT_FALSE(e.start(drills::feetThenHit(), 0));
  TEST_ASSERT_EQUAL_STRING("tackle", drills::byIndex(drills::kTackleIndex, 30000).id);
}

static void test_full_session_is_six_a_side_with_separate_times() {
  for (uint32_t seed = 1; seed <= 50; seed++) {
    Rig g(seed);
    TEST_ASSERT_EQUAL(3, g.e.startPod());
    for (int i = 0; i < 12; i++) {
      g.toHit();
      g.run(g.e.tackleSide() ? 5000 : 4000);
      g.tap(3);
    }
    const DrillResult& r = g.e.result();
    TEST_ASSERT_EQUAL(DrillPhase::Finished, g.e.phase());
    TEST_ASSERT_FALSE(r.aborted);
    TEST_ASSERT_EQUAL(12, r.hits);
    TEST_ASSERT_EQUAL(6, r.podHits[0]);
    TEST_ASSERT_EQUAL(6, r.podHits[1]);
    TEST_ASSERT_EQUAL(4000, r.podAverageMs(0));
    TEST_ASSERT_EQUAL(5000, r.podAverageMs(1));
    TEST_ASSERT_EQUAL(700, r.feetAverageMs());
    for (uint8_t p = 0; p < 4; p++) TEST_ASSERT_FALSE(g.pods.lit(p));
  }
}

static void test_ready_waits_without_a_clock() {
  Rig g;
  g.run(120000);  // standing the bag back up
  TEST_ASSERT_EQUAL(Step::Ready, g.e.tackleStep());
  TEST_ASSERT_EQUAL(0, g.e.result().misses);
}

static void test_other_and_unlit_taps_are_ignored() {
  Rig g;
  g.toHit();
  g.tap(0);
  g.tap(3, TapKind::WhileOff);
  TEST_ASSERT_EQUAL(Step::Hit, g.e.tackleStep());
  TEST_ASSERT_EQUAL(0, g.e.result().hits);
}

static void test_too_slow_is_a_miss_for_that_side() {
  Rig g;
  g.toHit();
  const uint8_t side = g.e.tackleSide();
  g.run(20100);
  TEST_ASSERT_EQUAL(1, g.e.result().misses);
  TEST_ASSERT_EQUAL(1, g.e.result().podMisses[side]);
  TEST_ASSERT_EQUAL(0, g.e.result().feetTaps);
  TEST_ASSERT_EQUAL(Step::Ready, g.e.tackleStep());
}

static void test_dropout_restarts_the_rep_unscored() {
  Rig g;
  g.toHit();
  g.pods.setConnected(3, false);
  g.run(5000);
  TEST_ASSERT_EQUAL(Step::Ready, g.e.tackleStep());
  TEST_ASSERT_EQUAL(0, g.e.result().misses);
  g.pods.setConnected(3, true);
  g.toHit();  // the start pod lights again and the rep can be done
  g.run(3000);
  g.tap(3);
  TEST_ASSERT_EQUAL(1, g.e.result().hits);
}

static void test_arc_dropout_carries_on_with_the_rest() {
  Rig g;
  g.waitLit();
  g.tap(3);
  g.waitLit();
  g.pods.setConnected(g.e.litPod(), false);
  g.run(100);
  g.toHit();
}

static void test_three_pods_use_the_third_as_start() {
  Rig g(9, 3);
  TEST_ASSERT_EQUAL(2, g.e.startPod());
  g.toHit();
}

static void test_stop_keeps_the_hits_so_far() {
  Rig g;
  g.toHit();
  g.run(4000);
  g.tap(3);
  g.e.stop(g.t);
  TEST_ASSERT_FALSE(g.e.result().aborted);
  Rig none;
  none.e.stop(none.t);
  TEST_ASSERT_TRUE(none.e.result().aborted);
}

static void test_left_alone_it_ends() {
  Rig g;
  g.run(5 * 60000 + 1000);
  TEST_ASSERT_EQUAL(DrillPhase::Finished, g.e.phase());
  TEST_ASSERT_TRUE(g.e.result().aborted);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_needs_three_pods);
  RUN_TEST(test_full_session_is_six_a_side_with_separate_times);
  RUN_TEST(test_ready_waits_without_a_clock);
  RUN_TEST(test_other_and_unlit_taps_are_ignored);
  RUN_TEST(test_too_slow_is_a_miss_for_that_side);
  RUN_TEST(test_dropout_restarts_the_rep_unscored);
  RUN_TEST(test_arc_dropout_carries_on_with_the_rest);
  RUN_TEST(test_three_pods_use_the_third_as_start);
  RUN_TEST(test_stop_keeps_the_hits_so_far);
  RUN_TEST(test_left_alone_it_ends);
  return UNITY_END();
}
