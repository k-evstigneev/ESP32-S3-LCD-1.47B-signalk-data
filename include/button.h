#pragma once
#include <stdint.h>

// Tells short presses from holds. Update it on every edge, when the contact has settled and when
// wait() has passed.
class ButtonLogic {
 public:
  enum class Action { NONE, SHORT_PRESS, STEP, HOLD_END };
  static const uint32_t HOLD_MS = 700;
  static const uint32_t STEP_MS = 800;

  Action update(bool isDown, bool settled, uint32_t now) {
    down = isDown;
    if (down && !pressed) {
      pressed = true;
      stepped = false;
      nextStepAt = now + HOLD_MS;
    } else if (pressed && !down && settled) {  // unsettled, it may be a brief loss of contact
      pressed = false;
      return stepped ? Action::HOLD_END : Action::SHORT_PRESS;
    } else if (wait(now) == 0) {
      stepped = true;
      nextStepAt = now + STEP_MS;
      return Action::STEP;
    }
    return Action::NONE;
  }

  // Milliseconds until the next step, UINT32_MAX if none is coming
  uint32_t wait(uint32_t now) const {
    if (!pressed || !down) return UINT32_MAX;
    const int32_t left = nextStepAt - now;
    return left > 0 ? left : 0;
  }

 private:
  bool pressed = false;
  bool down = false;
  bool stepped = false;
  uint32_t nextStepAt = 0;
};

// Brightness levels in percent
static const int BRIGHTNESS_LEVELS[] = {10, 40, 70, 100};
static const int DEFAULT_BRIGHTNESS = 70;

inline int validBrightness(int percent) {
  for (int level : BRIGHTNESS_LEVELS) {
    if (level == percent) return percent;
  }
  return DEFAULT_BRIGHTNESS;
}

inline int nextBrightness(int percent) {
  for (int level : BRIGHTNESS_LEVELS) {
    if (level > percent) return level;
  }
  return BRIGHTNESS_LEVELS[0];
}
