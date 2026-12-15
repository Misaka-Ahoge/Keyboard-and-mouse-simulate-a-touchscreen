#pragma once
#include <math.h>
#include <stdint.h>
#include "MappingOptions.h"

// The USB report cadence stays fixed. Direction and radius targets change at
// random intervals and are interpolated continuously, producing a rounded,
// slightly irregular joystick path instead of an eight-sided polygon.
class JoystickMotion {
 public:
  struct Offset { float x, y; };

  void begin(uint32_t now, uint32_t phase, const mapping::Motion &settings) {
    options = settings;
    from = target = {};
    changedAt = sampledAt = now;
    randomState = phase ^ (now * 747796405u) ^ 0x9e3779b9u;
    if (!randomState) randomState = 0x6d2b79f5u;
    radialFrom = radialTarget = radialScale = 0.f;
    angleFrom = angleTarget = angleOffset = 0.f;
    holding = false;
    jitterAt = now;
    jitterDuration = randomBetween(JitterTransitionMinMs, JitterTransitionMaxMs);
    nextJitterAt = now + randomBetween(options.joyInterval.low, options.joyInterval.high);
  }

  void aim(Offset next, uint32_t now) {
    if (next.x == target.x && next.y == target.y) return;
    from = baseline(now);
    // S takes priority even during the transition out of a forward sprint.
    if (next.y > 0.f && from.y < 0.f) from.y = 0.f;
    duration = randomBetween(options.turnDuration.low, options.turnDuration.high);
    target = next;
    changedAt = now;
  }

  bool sampleDue(uint32_t now) {
    if (now - sampledAt < 8) return false;
    sampledAt = now;
    return true;
  }

  Offset position(uint32_t now, bool sprint) {
    Offset offset = baseline(now);
    if (offset.x == 0.f && offset.y == 0.f) return offset;
    updateJitter(now, now - changedAt >= duration);

    const float length = sqrtf(offset.x * offset.x + offset.y * offset.y);
    if (length <= 0.0001f) return offset;
    const float radial = 1.f + radialScale;
    const float angle = angleOffset * (sprint ? 0.5f : 1.f);
    const float c = cosf(angle), s = sinf(angle);
    const float x = offset.x * radial;
    const float y = offset.y * radial;
    return {x * c - y * s, x * s + y * c};
  }

 private:
  static constexpr uint32_t JitterTransitionMinMs = 24;
  static constexpr uint32_t JitterTransitionMaxMs = 72;

  mapping::Motion options;
  Offset from = {}, target = {};
  uint32_t changedAt = 0, sampledAt = 0;
  uint32_t jitterAt = 0, nextJitterAt = 0, randomState = 1;
  uint32_t jitterDuration = JitterTransitionMinMs;
  float radialFrom = 0.f, radialTarget = 0.f, radialScale = 0.f;
  float angleFrom = 0.f, angleTarget = 0.f, angleOffset = 0.f;
  uint16_t duration = 50;
  bool holding = false;

  uint32_t nextRandom() {
    // Xorshift32 keeps the motion independent of USB report timing.
    randomState ^= randomState << 13;
    randomState ^= randomState >> 17;
    randomState ^= randomState << 5;
    return randomState;
  }

  uint32_t randomBetween(uint32_t low, uint32_t high) {
    return low + nextRandom() % (high - low + 1);
  }

  float randomSigned(float amplitude) {
    const float unit = float(nextRandom() & 0xffffu) / 65535.f;
    return (unit * 2.f - 1.f) * amplitude;
  }

  static float wrapAngle(float angle) {
    while (angle > 3.14159265358979323846f) angle -= 6.28318530717958647692f;
    while (angle < -3.14159265358979323846f) angle += 6.28318530717958647692f;
    return angle;
  }

  void updateJitter(uint32_t now, bool atTarget) {
    const auto amplitude = atTarget ? options.joyHoldAmplitude : options.joyAmplitude;
    const auto angle = atTarget ? options.joyHoldAngle : options.joyAngle;
    const auto interval = atTarget ? options.joyHoldInterval : options.joyInterval;
    if (holding != atTarget || ((amplitude || angle) && int32_t(now - nextJitterAt) >= 0)) {
      holding = atTarget;
      radialFrom = radialScale;
      radialTarget = randomSigned(amplitude * .01f);
      angleFrom = angleOffset;
      angleTarget = randomSigned(angle * 0.01745329251994329577f);
      angleTarget = wrapAngle(angleTarget);
      jitterAt = now;
      jitterDuration = randomBetween(JitterTransitionMinMs, JitterTransitionMaxMs);
      nextJitterAt = now + randomBetween(interval.low, interval.high);
    }
    const uint32_t elapsed = now - jitterAt;
    if (elapsed >= jitterDuration) {
      radialScale = radialTarget;
      angleOffset = angleTarget;
      return;
    }
    const float t = float(elapsed) / jitterDuration;
    const float blend = t * t * (3.f - 2.f * t);
    radialScale = radialFrom + (radialTarget - radialFrom) * blend;
    const float delta = wrapAngle(angleTarget - angleFrom);
    angleOffset = wrapAngle(angleFrom + delta * blend);
  }

  Offset baseline(uint32_t now) const {
    const uint32_t elapsed = now - changedAt;
    if (elapsed >= duration) return target;
    const float t = float(elapsed) / duration;
    const float remaining = 1.f - t;
    const float blend = t * t * (3.f - 2.f * t) + 0.55f * t * remaining * remaining;
    return {from.x + (target.x - from.x) * blend, from.y + (target.y - from.y) * blend};
  }
};
