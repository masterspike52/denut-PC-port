#pragma once

#include <functional>

namespace rexglue_guide {

// The kind of controller in use, for its button icons.
enum class PadFamily { kXbox, kPlayStation, kSwitch, kSteamDeck };
enum class PadLabel { kNone, kA, kB, kX, kY, kCross, kCircle, kSquare, kTriangle };
struct PadStyle {
  PadFamily family = PadFamily::kXbox;
  int generation = 0;  // of PlayStation: 3, 4 or 5; of Xbox: 360 for one with a Start button
  PadLabel face_labels[4] = {};  // of south, east, west, north; kNone: the family's usual one
};

// A pad's buttons, the face ones by where they are.
enum PadButton {
  kPadSouth,
  kPadEast,
  kPadWest,
  kPadNorth,
  kPadBack,
  kPadGuide,
  kPadStart,
  kPadLeftStick,
  kPadRightStick,
  kPadLeftShoulder,
  kPadRightShoulder,
  kPadUp,
  kPadDown,
  kPadLeft,
  kPadRight,
  kPadButtonCount,
};

// The pads together as one: buttons held, the left stick (y down) and the
// triggers (0..1).
struct PadState {
  bool buttons[kPadButtonCount] = {};
  float lx = 0.0f, ly = 0.0f, lt = 0.0f, rt = 0.0f;
};

// One frame of menu input from the pad and the keyboard. Directions repeat
// while held; everything else fires once per press.
struct NavInput {
  bool up = false, down = false, left = false, right = false;
  bool accept = false;  // A / Enter
  bool back = false;    // B / Escape
  bool x = false;       // X
  bool y = false;       // Y
  bool lb = false, rb = false;
  bool lt = false;  // pressed this frame
  bool start = false;
  bool ls = false;  // left stick click
  // The controller whose Guide button was pressed this frame (0-3), or -1.
  int guide_from = -1;
  bool lb_held = false, rb_held = false;
  bool pad_used = false;  // the pad was the last device touched
  bool pad_held = false;  // any pad button or direction is down
  // As held, for the on-screen keyboard's own presses and repeats.
  PadState pad;
  PadStyle pad_style;  // of the pad touched last; Xbox when there's none
};

class Input {
 public:
  // A controller (0-3) as it is now; false when it isn't there.
  std::function<bool(int controller, PadState* state, PadStyle* style)> read;

  // text_entry: the keyboard is typing, so letter keys aren't navigation.
  // controller: the one driving the Guide (as in NavInput::guide_from), whose
  // pad alone navigates; -1: every pad.
  NavInput Poll(float dt, bool text_entry, int controller = -1);

 private:
  struct Repeat {
    float held = -1.0f;
    float next = 0.0f;
    bool Tick(bool down, float dt);
  };
  bool prev_[kPadButtonCount] = {};
  bool prev_guide_[4] = {};
  float prev_lt_ = 0.0f;
  Repeat up_, down_, left_, right_;
  bool pad_used_ = false;
  PadStyle style_;
};

}  // namespace rexglue_guide
