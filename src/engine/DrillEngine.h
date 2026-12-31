// Runs one drill as a non-blocking state machine.
//
// Call tick(now) every loop and feed every tap through onTap(). The engine
// lights pods through the PodDriver and reports what happened as events
// (for beeps and screen updates). No Arduino dependencies: unit tested
// natively against MockPodDriver.
//
// Each "round" lights a target pod and, for some drills, decoys. Hitting the
// target scores the pod's own reaction time (PodTap::podMs), so BLE latency
// never affects scores. Hitting a decoy is a mistake and ends the round.
#pragma once

#include <stdint.h>

#include "../pods/PodDriver.h"
#include "BeepTest.h"
#include "DrillConfig.h"

enum class DrillPhase : uint8_t { Idle, Countdown, Running, Finished };

enum class DrillEventType : uint8_t {
  CountdownBeat,  // n = 3, 2, 1
  Go,
  Lit,       // slot = target lit
  Hit,       // slot hit, ms = pod reaction time
  Miss,      // slot (target) timed out
  Mistake,   // slot = decoy that was hit
  WrongTap,  // an unlit pod was tapped
  LevelUp,   // beep test: n = new level
  Finished,
};

struct DrillEvent {
  DrillEventType type;
  uint8_t slot;
  uint8_t n;
  uint32_t ms;
};

// One entry per round outcome, for the session log.
struct Shot {
  enum Kind : uint8_t { Hit = 'h', Miss = 'm', Mistake = 'd' };
  uint8_t pod;
  Kind kind;
  uint16_t ms;  // reaction time for hits (pod-measured), else 0
};

struct DrillResult {
  static constexpr uint8_t kMaxPods = 6;
  static constexpr uint16_t kMaxShots = 400;
  uint16_t hits = 0, misses = 0, mistakes = 0, wrongTaps = 0;
  uint32_t sumMs = 0, bestMs = 0, worstMs = 0;
  uint16_t podHits[kMaxPods] = {0};
  uint16_t podMisses[kMaxPods] = {0};
  uint16_t podMistakes[kMaxPods] = {0};
  uint32_t podSumMs[kMaxPods] = {0};
  uint32_t podBestMs[kMaxPods] = {0};
  uint32_t feetSumMs = 0;  // Feet then hit: footwork time and taps, scored reps only
  uint16_t feetTaps = 0;
  uint32_t durationMs = 0;
  bool aborted = false;
  Shot shots[kMaxShots];
  uint16_t shotCount = 0;

  uint32_t averageMs() const { return hits ? sumMs / hits : 0; }
  uint32_t feetAverageMs() const { return feetTaps ? feetSumMs / feetTaps : 0; }
  uint32_t podAverageMs(uint8_t p) const { return p < kMaxPods && podHits[p] ? podSumMs[p] / podHits[p] : 0; }
};

class DrillEngine {
 public:
  static constexpr uint32_t kCountdownStepMs = 1000;

  explicit DrillEngine(PodDriver& pods, uint32_t seed = 0x5eed) : pods_(pods), rng_(seed ? seed : 1) {}

  // Starts the 3-2-1 countdown. Returns false if no pod is connected.
  bool start(const DrillConfig& cfg, uint32_t now);
  // Stops early: lights off, result marked aborted, phase -> Finished.
  void stop(uint32_t now);
  // Back to Idle after the results have been shown.
  void reset() { phase_ = DrillPhase::Idle; }

  void tick(uint32_t now);
  void onTap(const PodTap& tap, uint32_t now);
  bool pollEvent(DrillEvent& out);

  DrillPhase phase() const { return phase_; }
  const DrillConfig& config() const { return cfg_; }
  const DrillResult& result() const { return result_; }
  int8_t litPod() const { return target_; }     // the target, -1 if none
  uint8_t litMask() const { return litMask_; }  // target + decoys
  uint8_t countdown() const { return countdownN_; }  // 3, 2, 1 during Countdown
  uint32_t elapsedMs(uint32_t now) const;
  uint32_t remainingMs(uint32_t now) const;  // time-based drills
  uint32_t lastHitMs() const { return lastHitMs_; }

  // Beep test progress (RoundMode::BeepTest).
  bool isBeepTest() const { return cfg_.mode == RoundMode::BeepTest; }
  uint8_t beepLevel() const { return beepLevel_; }
  uint8_t beepShuttle() const { return beepShuttle_; }    // 1-based, the shuttle being run
  uint16_t beepRun() const { return beepRun_; }           // shuttles run (completed or not)
  uint32_t shuttleRemainingMs(uint32_t now) const;
  uint32_t shuttleDurationMs() const;
  beeptest::Pace shuttlePace(uint32_t now) const {
    return beeptest::paceFor(shuttleRemainingMs(now), shuttleDurationMs());
  }
  bool shuttleReached() const { return beepTapped_; }

  // Territory and Last pod standing (see Games.cpp).
  bool isTerritory() const { return cfg_.mode == RoundMode::Territory; }
  bool isLastPod() const { return cfg_.mode == RoundMode::LastPod; }
  bool isGame() const { return isTerritory() || isLastPod(); }
  uint8_t gameMask() const { return gameMask_; }  // pods in play (Last pod: still in)

  // Territory. Teams: 0 = red, 1 = blue. When it ends, result().hits holds
  // red's points and result().misses blue's.
  static constexpr uint32_t kStealLockMs = 500;
  uint8_t teamOf(uint8_t p) const { return (redMask_ >> p) & 1 ? 0 : 1; }
  uint8_t redMask() const { return redMask_; }  // pods red holds; the rest are blue's
  uint16_t teamPoints(uint8_t team) const { return (uint16_t)((teamMs_[team & 1] + 500) / 1000); }
  uint16_t steals(uint8_t team) const { return steals_[team & 1]; }

  // Last pod standing.
  uint8_t podsLeft() const {
    uint8_t n = 0;
    for (uint8_t m = gameMask_; m; m >>= 1) n += m & 1;
    return n;
  }
  uint32_t callLimitMs() const { return limitMs_; }            // time allowed per call
  uint32_t callRemainingMs(uint32_t now) const;                // 0 when nothing is flashing

  // Feet then hit (see Tackle.cpp). In result(), "pod" 0 is the left shoulder
  // and 1 the right.
  enum class TackleStep : uint8_t {
    Ready,  // start pod white: tap it to begin the rep
    Set,    // random wait
    Feet,   // tapping the arc
    Call,   // the last arc pod is showing the shoulder
    Hit,    // hit the bag, then tap the start pod
  };
  bool isTackle() const { return cfg_.mode == RoundMode::Tackle; }
  TackleStep tackleStep() const { return tackleStep_; }
  uint8_t tackleSide() const { return tackleSide_; }  // 0 left, 1 right; valid from Call
  int8_t startPod() const { return startPod_; }

 private:
  void beginRunning(uint32_t now);
  void finish(uint32_t now, bool aborted);
  void startRound(uint32_t now);
  void endRound();  // all lit pods off
  void scheduleNext(uint32_t now);
  bool roundSingle(Rgb colour);
  bool roundColourCall();
  bool roundLeftRight();
  int8_t pickPod(uint8_t allowedMask, int8_t avoid);
  void beepStart(uint32_t at);
  void beepShuttleStart(uint32_t at);
  void beepTick(uint32_t now);
  void beepPaint(uint32_t now);
  void beepTap(const PodTap& tap, uint32_t now);
  void scoreHit(uint8_t pod, uint32_t ms);
  Rgb gameColour(uint8_t p) const;
  void paintGame();
  void gameStart(uint32_t now);
  void gameTick(uint32_t now);
  void gameTap(const PodTap& tap, uint32_t now);
  void territoryTick(uint32_t now);
  void territoryTap(uint8_t p, uint32_t now);
  void lastPodTick(uint32_t now);
  void lastPodTap(uint8_t p, uint32_t now);
  void nextCall(uint32_t now);
  void tackleStart(uint32_t now);
  void tackleReady(uint32_t at);
  bool tackleLight(int8_t p, Rgb c, uint32_t now);
  bool tackleNextFoot(uint32_t now);
  void tackleTick(uint32_t now);
  void tackleTap(const PodTap& tap, uint32_t now);
  void tackleRepDone(uint32_t now);
  uint8_t connectedMask() const;
  bool repsDone() const;
  void logShot(uint8_t pod, Shot::Kind kind, uint32_t ms);
  void emit(DrillEventType t, uint8_t slot = 0, uint32_t ms = 0, uint8_t n = 0);
  uint32_t rand32();

  PodDriver& pods_;
  DrillConfig cfg_{};
  DrillPhase phase_ = DrillPhase::Idle;
  DrillResult result_;
  uint32_t rng_;

  uint32_t countdownAt_ = 0;  // when the current countdown step started
  uint8_t countdownN_ = 0;
  uint32_t startedAt_ = 0;    // start of Running
  uint32_t endsAt_ = 0;
  uint32_t nextLightAt_ = 0;
  uint32_t litAt_ = 0;
  int8_t target_ = -1;
  uint8_t litMask_ = 0;
  int8_t lastPod_ = -1;
  uint32_t lastHitMs_ = 0;

  // Beep test state.
  int8_t beepEnds_[2] = {-1, -1};  // the two pods
  uint8_t beepDest_ = 0;           // index into beepEnds_: the pod being run to
  uint8_t beepLevel_ = 1;
  uint8_t beepShuttle_ = 1;
  uint16_t beepRun_ = 0;
  uint32_t shuttleStart_ = 0, shuttleEnd_ = 0;
  bool beepTapped_ = false;
  uint8_t beepShown_ = 0;     // which colour step the lit pod is showing
  uint8_t beepWarnings_ = 0;  // in a row

  // Territory / Last pod standing state.
  uint8_t gameMask_ = 0;   // pods in play
  uint8_t paintMask_ = 0;  // pods whose light needs writing
  uint8_t redMask_ = 0;
  uint32_t ownedSince_[8] = {0};
  uint32_t teamMs_[2] = {0, 0};
  uint16_t steals_[2] = {0, 0};
  uint32_t gameTickAt_ = 0;
  uint32_t limitMs_ = 0;
  uint32_t flashAt_ = 0;
  bool flashOn_ = false;
  bool allLost_ = false;
  uint32_t allLostAt_ = 0;

  // Feet then hit state.
  TackleStep tackleStep_ = TackleStep::Ready;
  int8_t startPod_ = -1;
  uint8_t tackleSide_ = 0;
  uint8_t feetLeft_ = 0, feetCount_ = 0;  // arc taps in this rep
  uint16_t sideReps_[2] = {0, 0};
  uint32_t feetStartAt_ = 0, feetMs_ = 0;
  uint32_t tackleTapAt_ = 0;  // last useful tap

  DrillEvent events_[16];
  uint8_t evHead_ = 0, evLen_ = 0;
};
