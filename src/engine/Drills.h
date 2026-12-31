// The drill catalogue. Defaults are for a U12-U14 player; the drill length
// comes from Settings so it can be changed on the Dial or phone.
#pragma once

#include "DrillConfig.h"

namespace drills {

// Reaction (default): one random pod, hit it, the next lights after a
// random 0.5-2 s. Never the same pod twice in a row. 3 s to hit or it's a miss.
inline DrillConfig reaction(uint32_t durationMs) {
  return DrillConfig{"reaction", "Reaction", DrillIcon::Target, durationMs, 0, 500, 2000, 3000,
                     PickMode::Random, Rgb{255, 255, 255}, PbMetric::LowestAverage};
}

// Sprint count: as many hits as possible, the next pod lights immediately.
inline DrillConfig sprint(uint32_t durationMs) {
  return DrillConfig{"sprint", "Sprint", DrillIcon::Sprint, durationMs, 0, 0, 0, 3000,
                     PickMode::Random, Rgb{0, 255, 0}, PbMetric::MostHits};
}

// Fixed sequence: pods light in order 1, 2, 3... for conditioning circuits.
inline DrillConfig sequence(uint32_t durationMs) {
  return DrillConfig{"sequence", "Sequence", DrillIcon::Sequence, durationMs, 0, 0, 0, 3000,
                     PickMode::Sequence, Rgb{255, 140, 0}, PbMetric::MostHits};
}

// Colour call: green and red light together. Hit green; red is a decoy and
// counts as a mistake. Simulates reading the defence.
inline DrillConfig colourCall(uint32_t durationMs) {
  DrillConfig c{"colour", "Colour call", DrillIcon::ColourCall, durationMs, 0, 500, 2000, 3000,
                PickMode::Random, Rgb{0, 255, 0}, PbMetric::LowestAverage};
  c.mode = RoundMode::ColourCall;
  c.decoyColour = Rgb{255, 0, 0};
  return c;
}

// Left / right: one pod on each side lights. Blue = go left, yellow = go
// right. `leftMask` says which pods are on the left (set up on the Dial).
inline DrillConfig leftRight(uint32_t durationMs, uint8_t leftMask) {
  DrillConfig c{"leftright", "Left / right", DrillIcon::LeftRight, durationMs, 0, 500, 2000, 3000,
                PickMode::Random, kCueLeft, PbMetric::LowestAverage};
  c.mode = RoundMode::LeftRight;
  c.leftMask = leftMask;
  return c;
}

// Beep test: two pods 20 m apart. At each beep the pod to run to lights;
// it gets faster every level. The pod goes blue, amber (half time), then
// flashes red (last quarter). taps = true: tap the lit pod to count each
// shuttle, two late in a row ends it. taps = false: group mode, no taps,
// press Stop when done. Score = shuttles completed (shown as level.shuttle).
inline DrillConfig beepTest(bool taps) {
  DrillConfig c{"beeptest", "Beep test", DrillIcon::BeepTest, 0, 0, 0, 0, 0,
                PickMode::Sequence, Rgb{0, 160, 255}, PbMetric::MostHits};
  c.mode = RoundMode::BeepTest;
  c.beepTaps = taps;
  c.minPods = 2;
  return c;
}

// Territory: red v blue. Every tap swaps a pod's colour; each pod earns its
// owner a point per second. Most points when the time runs out wins.
inline DrillConfig territory(uint32_t durationMs) {
  DrillConfig c{"territory", "Territory", DrillIcon::Territory, durationMs, 0, 0, 0, 0,
                PickMode::Random, Rgb{255, 255, 255}, PbMetric::None};
  c.mode = RoundMode::Territory;
  c.minPods = 2;
  return c;
}

// Last pod standing: all pods lit, one flashes: tap it within 5 s or it's
// out for good. The limit shrinks every time. Score = how long you last.
inline DrillConfig lastPod() {
  DrillConfig c{"lastpod", "Last pod standing", DrillIcon::LastPod, 0, 0, 300, 900, 5000,
                PickMode::Random, Rgb{255, 140, 0}, PbMetric::LongestTime};
  c.mode = RoundMode::LastPod;
  c.minPods = 2;
  return c;
}

// Feet then hit: tap 2 or 3 pods, then tackle the bag with the shoulder the
// last one calls. 12 reps, 6 a shoulder; 20 s to get back to the start pod.
// The personal best is for the footwork, so nobody rushes the contact.
inline DrillConfig feetThenHit() {
  DrillConfig c{"tackle", "Feet then hit", DrillIcon::Tackle, 0, 12, 500, 1500, 20000,
                PickMode::Random, Rgb{255, 255, 255}, PbMetric::FastestFeet};
  c.mode = RoundMode::Tackle;
  c.minPods = 3;
  return c;
}

constexpr uint8_t kCount = 9;
constexpr uint8_t kLeftRightIndex = 4;
constexpr uint8_t kBeepTestIndex = 5;
constexpr uint8_t kTerritoryIndex = 6;
constexpr uint8_t kTackleIndex = 8;

// Default split when no groups have been set: first half of the pods left.
inline uint8_t defaultLeftMask(uint8_t pods) {
  uint8_t m = 0;
  for (uint8_t i = 0; i < pods / 2; i++) m |= (uint8_t)(1u << i);
  return m ? m : 1;
}

inline DrillConfig byIndex(uint8_t i, uint32_t durationMs, uint8_t leftMask = 0x03, bool beepTaps = true) {
  switch (i % kCount) {
    case 8: return feetThenHit();
    case 7: return lastPod();
    case 6: return territory(durationMs);
    case 5: return beepTest(beepTaps);
    case 1: return sprint(durationMs);
    case 2: return sequence(durationMs);
    case 3: return colourCall(durationMs);
    case 4: return leftRight(durationMs, leftMask);
    default: return reaction(durationMs);
  }
}

// One line for the phone page's drill tiles.
inline const char* description(uint8_t i) {
  switch (i % kCount) {
    case 1: return "As many hits as you can. Next pod lights straight away.";
    case 2: return "Pods light in order 1, 2, 3... for circuits.";
    case 3: return "Green and red light together. Hit green. Red is a decoy.";
    case 4: return "Blue = hit the left pod, yellow = hit the right pod.";
    case 5: return "20 m shuttles between two pods. Beat the beep; it gets faster every level.";
    case 6: return "Red v blue. Tap a pod to steal it. A point for every second you hold each pod.";
    case 7: return "Tap the flashing pod in time or it goes out for good. It gets faster. How long can you last?";
    case 8: return "Quick feet, then tackle the bag. Last pod blue = left shoulder, red = right. Get up and tap the start pod.";
    default: return "Hit the pod that lights. Random gaps, never the same pod twice.";
  }
}

// How to play, shown on the Dial before a drill starts: four short lines
// that fit the round screen (at most kHowToChars each).
constexpr uint8_t kHowToLines = 4;
constexpr uint8_t kHowToChars = 23;
inline const char* howTo(uint8_t i, uint8_t line) {
  static const char* const text[kCount][kHowToLines] = {
      {"One pod lights up.", "Hit it fast. Another", "one lights after", "a random wait."},
      {"Hit the lit pod.", "The next one lights", "straight away. Get as", "many as you can."},
      {"Pods light in order:", "1, 2, 3 and so on.", "Hit each one and", "move to the next."},
      {"Two pods light up.", "Hit the green one.", "Red is a trap, so", "leave it alone."},
      {"Two pods light up.", "Blue: hit the left.", "Yellow: hit the right.", "Set sides in the menu."},
      {"Put 2 pods 20 m apart.", "Beat the beep to the", "lit pod. Amber: half", "time. Red: hurry up!"},
      {"Red v blue. Tap a pod", "to steal it. You score", "every second for", "each pod you hold."},
      {"All pods start lit.", "Tap the flashing one", "in time or it goes out.", "It keeps speeding up."},
      {"Tap start, then each", "light. Last one blue:", "left shoulder, red:", "right. Hit, tap start."},
  };
  return text[i % kCount][line % kHowToLines];
}

// Drills that have decoys, so "wrong pod" mistakes are worth showing.
inline bool hasDecoys(const DrillConfig& c) {
  return c.mode == RoundMode::ColourCall || c.mode == RoundMode::LeftRight;
}

}  // namespace drills
