// Feet then hit: footwork into a tackle on a bag (part of DrillEngine).
//
// Setup: the start pod (the highest-numbered pod connected at "Go") is where
// the player begins. The others sit in an arc between it and the bag.
//
// One rep: the start pod glows white until it's tapped, so there's no rush
// while the bag is stood up again. Then two or three arc pods light in turn.
// The last one is the call: blue = left shoulder, red = right. After hitting
// the bag the player gets up and taps the start pod, now green.
//
// Nothing can sit on or near the bag, so the hit itself isn't sensed. The hit
// time runs from tapping the call to being back at the start pod. The start
// pod is on the centre line, so left and right are the same distance.
//
// In the result, "pod" 0 is the left shoulder and 1 the right: podHits,
// podSumMs, podMisses and the shot log all use that. Times are measured by
// the hub, because a pod that drops out and is lit again restarts its timer.

#include "DrillEngine.h"

namespace {
bool due(uint32_t now, uint32_t at) { return (int32_t)(now - at) >= 0; }
uint8_t bit(uint8_t p) { return (uint8_t)(1u << p); }
constexpr Rgb kFinishColour{0, 255, 0};
constexpr uint32_t kBetweenRepsMs = 1500;
constexpr uint32_t kIdleMs = 5 * 60000;  // nobody has tapped anything
}  // namespace

void DrillEngine::tackleStart(uint32_t now) {
  startPod_ = -1;
  for (uint8_t p = 0; p < 8; p++)
    if (connectedMask() & bit(p)) startPod_ = p;
  sideReps_[0] = sideReps_[1] = 0;
  tackleSide_ = 0;
  tackleTapAt_ = now;
  tackleReady(now);
}

// Lights `p` as the next pod to tap. False if it can't be lit right now.
bool DrillEngine::tackleLight(int8_t p, Rgb c, uint32_t now) {
  endRound();
  if (p < 0 || !pods_.setColour(p, c, true)) return false;
  target_ = p;
  litMask_ = bit(p);
  litAt_ = now;
  emit(DrillEventType::Lit, p);
  return true;
}

// Back to waiting at the start pod. Also how a rep is dropped, unscored,
// when a pod disconnects in the middle of it.
void DrillEngine::tackleReady(uint32_t at) {
  endRound();
  tackleStep_ = TackleStep::Ready;
  nextLightAt_ = at;
}

// Lights the next arc pod. The last of the rep carries the call.
bool DrillEngine::tackleNextFoot(uint32_t now) {
  const int8_t p = pickPod((uint8_t)~bit(startPod_), lastPod_);
  if (p < 0) return false;
  Rgb c = cfg_.colour;
  if (feetLeft_ == 1) {
    // Random, but the session always comes out even: weighted by what's left.
    const uint16_t each = cfg_.reps / 2;
    const uint16_t l = each - sideReps_[0], r = each - sideReps_[1];
    tackleSide_ = l + r ? rand32() % (l + r) >= l : rand32() & 1;
    c = tackleSide_ ? kTackleRight : kTackleLeft;
  }
  if (!tackleLight(p, c, now)) return false;
  tackleStep_ = feetLeft_ == 1 ? TackleStep::Call : TackleStep::Feet;
  lastPod_ = p;
  return true;
}

void DrillEngine::tackleTick(uint32_t now) {
  if (due(now, tackleTapAt_ + kIdleMs)) {
    finish(now, !result_.hits);
    return;
  }
  if (target_ >= 0 && pods_.status(target_) != PodStatus::Connected) {
    tackleReady(now);  // dropped out: not the player's fault, start the rep again
    return;
  }
  switch (tackleStep_) {
    case TackleStep::Ready:
      if (target_ < 0 && due(now, nextLightAt_) && !tackleLight(startPod_, cfg_.colour, now))
        nextLightAt_ = now + 250;
      break;
    case TackleStep::Set:
      if (!due(now, nextLightAt_)) break;
      feetStartAt_ = now;
      if (!tackleNextFoot(now)) tackleReady(now);
      break;
    case TackleStep::Hit:
      if (due(now, litAt_ + cfg_.timeoutMs)) {
        result_.misses++;
        result_.podMisses[tackleSide_]++;
        logShot(tackleSide_, Shot::Miss, 0);
        emit(DrillEventType::Miss, tackleSide_);
        tackleRepDone(now);
      }
      break;
    default: break;
  }
}

void DrillEngine::tackleTap(const PodTap& tap, uint32_t now) {
  if (target_ < 0 || tap.slot != (uint8_t)target_ || tap.kind == TapKind::WhileOff) return;
  tackleTapAt_ = now;
  switch (tackleStep_) {
    case TackleStep::Ready:
      endRound();
      feetLeft_ = feetCount_ = 2 + (rand32() & 1);
      tackleStep_ = TackleStep::Set;
      scheduleNext(now);  // a random wait, so the first light can't be guessed
      break;
    case TackleStep::Feet:
      feetLeft_--;
      if (!tackleNextFoot(now)) tackleReady(now);
      break;
    case TackleStep::Call:
      feetMs_ = now - feetStartAt_;
      if (tackleLight(startPod_, kFinishColour, now))
        tackleStep_ = TackleStep::Hit;
      else
        tackleReady(now);
      break;
    case TackleStep::Hit:
      if (now - litAt_ >= cfg_.timeoutMs) return;  // too late: the next tick scores it
      result_.feetSumMs += feetMs_;
      result_.feetTaps += feetCount_;
      scoreHit(tackleSide_, now - litAt_);
      tackleRepDone(now);
      break;
    default: break;
  }
}

void DrillEngine::tackleRepDone(uint32_t now) {
  sideReps_[tackleSide_]++;
  if (repsDone())
    finish(now, false);
  else
    tackleReady(now + kBetweenRepsMs);
}
