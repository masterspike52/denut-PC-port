#include "input.h"

#include <algorithm>
#include <cmath>
#include <iterator>

#include "imgui.h"

namespace rexglue_guide {
namespace {

constexpr float kRepeatDelay = 0.35f;
constexpr float kRepeatRate = 0.09f;
constexpr float kStick = 0.5f;

void Merge(PadState& into, const PadState& pad) {
  for (int b = 0; b < kPadButtonCount; ++b) into.buttons[b] |= pad.buttons[b];
  if (std::abs(pad.lx) > std::abs(into.lx)) into.lx = pad.lx;
  if (std::abs(pad.ly) > std::abs(into.ly)) into.ly = pad.ly;
  into.lt = std::max(into.lt, pad.lt);
  into.rt = std::max(into.rt, pad.rt);
}

bool Touched(const PadState& pad) {
  return std::abs(pad.lx) > kStick || std::abs(pad.ly) > kStick ||
         std::any_of(std::begin(pad.buttons), std::end(pad.buttons), [](bool down) { return down; });
}

}  // namespace

bool Input::Repeat::Tick(bool down, float dt) {
  if (!down) {
    held = -1.0f;
    return false;
  }
  if (held < 0.0f) {
    held = 0.0f;
    next = kRepeatDelay;
    return true;
  }
  held += dt;
  if (held >= next) {
    next += kRepeatRate;
    return true;
  }
  return false;
}

NavInput Input::Poll(float dt, bool text_entry, int controller) {
  NavInput in;
  PadState pad;
  for (int c = 0; c < 4; ++c) {
    PadState one;
    PadStyle style;
    const bool there = read && read(c, &one, &style);
    if (!there) one = {};
    const bool guide = one.buttons[kPadGuide];
    if (guide && !prev_guide_[c] && in.guide_from < 0) in.guide_from = c;
    prev_guide_[c] = guide;
    if (!there || (controller >= 0 && c != controller)) continue;
    if (Touched(one)) style_ = style;
    Merge(pad, one);
  }
  const bool* now = pad.buttons;
  auto pressed = [&](PadButton b) { return now[b] && !prev_[b]; };

  in.accept = pressed(kPadSouth);
  in.back = pressed(kPadEast);
  in.x = pressed(kPadWest);
  in.y = pressed(kPadNorth);
  in.lb = pressed(kPadLeftShoulder);
  in.rb = pressed(kPadRightShoulder);
  in.lb_held = now[kPadLeftShoulder];
  in.rb_held = now[kPadRightShoulder];
  in.start = pressed(kPadStart);
  in.ls = pressed(kPadLeftStick);
  in.lt = pad.lt > 0.5f && prev_lt_ <= 0.5f;

  const bool pad_dir[4] = {now[kPadUp] || pad.ly < -kStick, now[kPadDown] || pad.ly > kStick,
                           now[kPadLeft] || pad.lx < -kStick, now[kPadRight] || pad.lx > kStick};
  const bool pad_any = Touched(pad);

  // Keyboard. Letters only navigate when nothing is being typed.
  auto key = [](ImGuiKey k) { return ImGui::IsKeyDown(k); };
  auto key_pressed = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, false); };
  const bool kb_dir[4] = {key(ImGuiKey_UpArrow), key(ImGuiKey_DownArrow), key(ImGuiKey_LeftArrow),
                          key(ImGuiKey_RightArrow)};
  if (key_pressed(ImGuiKey_Escape)) in.back = true;
  if (!text_entry) {
    if (key_pressed(ImGuiKey_Enter) || key_pressed(ImGuiKey_KeypadEnter)) in.accept = true;
    if (key_pressed(ImGuiKey_Backspace)) in.back = true;
    if (key_pressed(ImGuiKey_PageUp) || key_pressed(ImGuiKey_Q)) in.lb = true;
    if (key_pressed(ImGuiKey_PageDown) || key_pressed(ImGuiKey_E)) in.rb = true;
    if (key_pressed(ImGuiKey_X)) in.x = true;
    if (key_pressed(ImGuiKey_Y)) in.y = true;
  }
  const bool kb_held = std::any_of(std::begin(kb_dir), std::end(kb_dir), [](bool b) { return b; }) ||
                       key(ImGuiKey_Enter) || key(ImGuiKey_KeypadEnter) || key(ImGuiKey_Escape) ||
                       key(ImGuiKey_Backspace);
  if (pad_any) pad_used_ = true;
  if ((kb_held || ImGui::GetIO().InputQueueCharacters.Size > 0) && !pad_any) pad_used_ = false;
  if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) pad_used_ = false;

  in.up = up_.Tick(pad_dir[0] || kb_dir[0], dt);
  in.down = down_.Tick(pad_dir[1] || kb_dir[1], dt);
  in.left = left_.Tick(pad_dir[2] || kb_dir[2], dt);
  in.right = right_.Tick(pad_dir[3] || kb_dir[3], dt);
  in.pad_used = pad_used_;
  // Held keys keep the game's input held too, so a key that closed the Guide
  // doesn't reach the game.
  in.pad_held = pad_any || kb_held || pad.lt > 0.3f || pad.rt > 0.3f;
  in.pad = pad;
  in.pad_style = style_;

  std::copy(now, now + kPadButtonCount, std::begin(prev_));
  prev_lt_ = pad.lt;
  return in;
}

}  // namespace rexglue_guide
