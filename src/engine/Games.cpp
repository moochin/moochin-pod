// The two games: Territory and Last pod standing. Both keep several pods lit
// at once, so they run on their own state instead of the "one round, one
// target" loop in DrillEngine.cpp.
//
// Lights: pods stay lit when tapped (no "off on tap"). Whatever a pod should
// show comes from gameColour(); paintGame() writes it, and writes it again
// if the write failed or the pod dropped out and came back.

#include "DrillEngine.h"

namespace {
bool due(uint32_t now, uint32_t at) { return (int32_t)(now - at) >= 0; }
uint8_t bit(uint8_t p) { return (uint8_t)(1u << p); }

constexpr Rgb kAliveColour{0, 0, 255};     // Last pod: still in
constexpr Rgb kCallColourA{255, 255, 255};  // Last pod: the pod to tap flashes
constexpr Rgb kCallColourB{255, 0, 0};      // between these two
constexpr uint32_t kFlashMs = 200;
constexpr uint32_t kFirstCallMs = 1000;    // see all the pods lit before the first call
constexpr uint8_t kLimitKeepPercent = 94;  // each call allows 6% less time
constexpr uint32_t kLimitFloorMs = 300;
constexpr uint32_t kAllLostMs = 10000;     // every pod still in has dropped out
}  // namespace

Rgb DrillEngine::gameColour(uint8_t p) const {
  if (cfg_.mode == RoundMode::Territory) return (redMask_ & bit(p)) ? kTeamRed : kTeamBlue;
  if (target_ == (int8_t)p) return flashOn_ ? kCallColourA : kCallColourB;
  return kAliveColour;
}

void DrillEngine::paintGame() {
  for (uint8_t p = 0; p < 8; p++) {
    if (!(gameMask_ & bit(p))) continue;
    if (pods_.status(p) != PodStatus::Connected) {
      paintMask_ |= bit(p);  // light it again when it comes back
    } else if ((paintMask_ & bit(p)) && pods_.setColour(p, gameColour(p), false)) {
      paintMask_ &= (uint8_t)~bit(p);
      litMask_ |= bit(p);
    }
  }
}

void DrillEngine::gameStart(uint32_t now) {
  gameMask_ = paintMask_ = connectedMask();
  gameTickAt_ = now;
  target_ = -1;
  if (cfg_.mode == RoundMode::Territory) {
    // An even split in a random order. With an odd number of pods, chance
    // decides who starts with the extra one.
    redMask_ = 0;
    uint8_t left = gameMask_;
    bool red = rand32() & 1;
    while (left) {
      const int8_t p = pickPod(left, -1);
      if (p < 0) break;
      if (red) redMask_ |= bit(p);
      red = !red;
      left &= (uint8_t)~bit(p);
    }
    for (uint32_t& t : ownedSince_) t = now;
  } else {
    limitMs_ = cfg_.timeoutMs;
    allLost_ = false;
    nextLightAt_ = now + kFirstCallMs;
  }
  paintGame();
}

void DrillEngine::gameTick(uint32_t now) {
  if (cfg_.mode == RoundMode::Territory)
    territoryTick(now);
  else
    lastPodTick(now);
}

void DrillEngine::gameTap(const PodTap& tap, uint32_t now) {
  const uint8_t p = tap.slot;
  if (p >= 8 || !(gameMask_ & bit(p))) return;
  if (cfg_.mode == RoundMode::Territory)
    territoryTap(p, now);
  else
    lastPodTap(p, now);
}

// ------------------------------------------------------------------ territory
//
// Every pod is always red or blue, and each tap swaps it. The pods can't
// tell who tapped, so tapping your own pod gives it away. A pod earns its
// owner a point per second. A pod that has dropped out earns nothing.

void DrillEngine::territoryTick(uint32_t now) {
  const bool over = due(now, endsAt_);
  const uint32_t until = over ? endsAt_ : now;
  const uint32_t dt = until - gameTickAt_;
  gameTickAt_ = until;
  const uint8_t conn = connectedMask();
  for (uint8_t p = 0; p < 8; p++)
    if (gameMask_ & conn & bit(p)) teamMs_[teamOf(p)] += dt;
  if (over) {
    finish(now, false);
    return;
  }
  paintGame();
}

void DrillEngine::territoryTap(uint8_t p, uint32_t now) {
  // One slap can register twice, which would swap the pod straight back.
  if (now - ownedSince_[p] < kStealLockMs) return;
  territoryTick(now);  // the old owner keeps the time up to this tap
  if (phase_ != DrillPhase::Running) return;
  const uint32_t held = now - ownedSince_[p];
  redMask_ ^= bit(p);
  ownedSince_[p] = now;
  steals_[teamOf(p)]++;
  if (p < DrillResult::kMaxPods) result_.podHits[p]++;
  logShot(p, Shot::Hit, held);
  paintMask_ |= bit(p);
  paintGame();
  emit(DrillEventType::Hit, p, held, teamOf(p));
}

// ------------------------------------------------------------------ last pod standing
//
// All pods start lit. One at a time flashes and must be tapped within the
// limit, which shrinks after every call. Too late and that pod is out. The
// score is the time until the last one goes out (result_.durationMs).
//
// Reaction times here are measured by the hub, not the pod: rewriting the
// colour to make it flash may restart the pod's own timer.

uint32_t DrillEngine::callRemainingMs(uint32_t now) const {
  if (phase_ != DrillPhase::Running || target_ < 0 || due(now, litAt_ + limitMs_)) return 0;
  return litAt_ + limitMs_ - now;
}

void DrillEngine::nextCall(uint32_t now) {
  target_ = -1;
  limitMs_ = limitMs_ * kLimitKeepPercent / 100;
  if (limitMs_ < kLimitFloorMs) limitMs_ = kLimitFloorMs;
  scheduleNext(now);
}

void DrillEngine::lastPodTick(uint32_t now) {
  if (target_ >= 0) {
    const uint8_t p = target_;
    if (pods_.status(p) != PodStatus::Connected) {
      target_ = -1;  // dropped out: not the player's fault, call another
      scheduleNext(now);
    } else if (due(now, litAt_ + limitMs_)) {
      pods_.setColour(p, Rgb{0, 0, 0});
      gameMask_ &= (uint8_t)~bit(p);
      paintMask_ &= (uint8_t)~bit(p);
      result_.misses++;
      if (p < DrillResult::kMaxPods) result_.podMisses[p]++;
      logShot(p, Shot::Miss, 0);
      emit(DrillEventType::Miss, p);
      nextCall(now);
      if (!gameMask_) {
        finish(now, false);
        return;
      }
    } else if (due(now, flashAt_)) {
      flashAt_ = now + kFlashMs;
      flashOn_ = !flashOn_;
      paintMask_ |= bit(p);
    }
  } else if (due(now, nextLightAt_)) {
    const int8_t p = pickPod(gameMask_, lastPod_);
    if (p >= 0) {
      allLost_ = false;
      target_ = lastPod_ = p;
      litAt_ = now;
      flashAt_ = now + kFlashMs;
      flashOn_ = true;
      paintMask_ |= bit(p);
      emit(DrillEventType::Lit, p);
    } else if (!allLost_) {
      allLost_ = true;
      allLostAt_ = now;
    } else if (due(now, allLostAt_ + kAllLostMs)) {
      finish(now, true);
      return;
    }
  }
  paintGame();
}

void DrillEngine::lastPodTap(uint8_t p, uint32_t now) {
  if (target_ != (int8_t)p) {
    result_.wrongTaps++;
    return;
  }
  if (due(now, litAt_ + limitMs_)) return;  // too late: the next tick puts it out
  scoreHit(p, now - litAt_);
  nextCall(now);
  paintMask_ |= bit(p);
  paintGame();
}
