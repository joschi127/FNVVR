#include "test.h"

#include "../vr_sprint_rules.h"

using namespace dxvk;

namespace {

  constexpr float Frame = 1.0f / 90.0f;

  VrSprintInput forwardInput(float ap = 80.0f, bool pressed = false) {
    VrSprintInput in;
    in.buttonPressed = pressed;
    in.move          = { 0.0f, 1.0f };
    in.allowed       = true;
    in.actionPoints  = ap;
    in.dt            = Frame;
    return in;
  }

}


TEST_CASE(right_stick_sneak_triggers_once_per_down_pull) {
  VrRightStickSneak sneak;

  // Neutral and slight deflection do not trigger
  CHECK(!sneak.update({ 0.0f, 0.0f }, true, Frame));
  CHECK(!sneak.update({ 0.0f, -0.5f }, true, Frame));

  // Pulling straight down triggers a pulse of PulseDuration
  int held = 0;

  while (sneak.update({ 0.0f, -0.8f }, true, Frame))
    held++;

  CHECK(held >= int(VrRightStickSneak::PulseDuration / Frame) - 1);
  CHECK(held <= int(VrRightStickSneak::PulseDuration / Frame) + 2);

  // Holding down does not re-trigger
  for (int i = 0; i < 30; i++)
    CHECK(!sneak.update({ 0.0f, -0.9f }, true, Frame));

  // Releasing past hysteresis re-arms it
  CHECK(!sneak.update({ 0.0f, -0.4f }, true, Frame));
  CHECK(!sneak.update({ 0.0f, -0.8f }, true, Frame));
  CHECK(!sneak.update({ 0.0f, -0.2f }, true, Frame));
  CHECK(sneak.update({ 0.0f, -0.8f }, true, Frame));
}


TEST_CASE(right_stick_sneak_ignores_diagonal_turns_and_disallowed_pulls) {
  VrRightStickSneak sneak;

  // Diagonal turn must not trigger sneak
  CHECK(!sneak.update({ 0.7f, -0.7f }, true, Frame));
  CHECK(!sneak.update({ -0.6f, -0.8f }, true, Frame));

  // Pulling down while disallowed (e.g. menu scrolling) must not fire when
  // gameplay resumes until the stick is released first
  CHECK(!sneak.update({ 0.0f, -0.9f }, false, Frame));
  CHECK(!sneak.update({ 0.0f, -0.9f }, true, Frame));
  CHECK(!sneak.update({ 0.0f, 0.0f }, true, Frame));
  CHECK(sneak.update({ 0.0f, -0.9f }, true, Frame));
}


TEST_CASE(right_stick_jump_triggers_once_per_up_push_and_ignores_down_pulls) {
  VrRightStickFlick jump(true);

  // Pulling down, slight deflection and diagonal turns do not jump
  CHECK(!jump.update({ 0.0f, -0.9f }, true, Frame));
  CHECK(!jump.update({ 0.0f, 0.0f }, true, Frame));
  CHECK(!jump.update({ 0.0f, 0.5f }, true, Frame));
  CHECK(!jump.update({ 0.7f, 0.7f }, true, Frame));
  CHECK(!jump.update({ 0.0f, 0.0f }, true, Frame));

  // Pushing straight up holds the control for one pulse
  int held = 0;

  while (jump.update({ 0.0f, 0.8f }, true, Frame))
    held++;

  CHECK(held >= int(VrRightStickFlick::PulseDuration / Frame) - 1);
  CHECK(held <= int(VrRightStickFlick::PulseDuration / Frame) + 2);

  for (int i = 0; i < 30; i++)
    CHECK(!jump.update({ 0.0f, 0.9f }, true, Frame));

  // Released past the hysteresis it jumps again
  CHECK(!jump.update({ 0.0f, 0.2f }, true, Frame));
  CHECK(jump.update({ 0.0f, 0.8f }, true, Frame));

  // A push while not allowed waits for the stick to come back
  VrRightStickFlick other(true);
  CHECK(!other.update({ 0.0f, 0.9f }, false, Frame));
  CHECK(!other.update({ 0.0f, 0.9f }, true, Frame));
  CHECK(!other.update({ 0.0f, 0.0f }, true, Frame));
  CHECK(other.update({ 0.0f, 0.9f }, true, Frame));

  // The sneak flick ignores pushes up
  VrRightStickSneak sneak;
  CHECK(!sneak.update({ 0.0f, 0.9f }, true, Frame));
}


TEST_CASE(quick_wheel_opens_up_while_down_sneaks_and_not_at_all_when_up_jumps) {
  CHECK(vrChooseQuickWheelStick(false, false) == VrQuickWheelStick::Down);
  CHECK(vrChooseQuickWheelStick(false, true)  == VrQuickWheelStick::Down);
  CHECK(vrChooseQuickWheelStick(true,  false) == VrQuickWheelStick::Up);
  CHECK(vrChooseQuickWheelStick(true,  true)  == VrQuickWheelStick::None);

  // Closed: only the chosen way opens it
  CHECK(vrQuickWheelStickHeld({ 0.0f, 0.7f }, VrQuickWheelStick::Up, false, 0.6f, 0.3f));
  CHECK(!vrQuickWheelStickHeld({ 0.0f, -0.7f }, VrQuickWheelStick::Up, false, 0.6f, 0.3f));
  CHECK(vrQuickWheelStickHeld({ 0.0f, -0.7f }, VrQuickWheelStick::Down, false, 0.6f, 0.3f));
  CHECK(!vrQuickWheelStickHeld({ 0.0f, 0.7f }, VrQuickWheelStick::Down, false, 0.6f, 0.3f));
  CHECK(!vrQuickWheelStickHeld({ 0.0f, 1.0f }, VrQuickWheelStick::None, false, 0.6f, 0.3f));
  CHECK(!vrQuickWheelStickHeld({ 0.0f, -1.0f }, VrQuickWheelStick::None, false, 0.6f, 0.3f));

  // Open: held any way past the keeping deflection, to pick a cell
  CHECK(vrQuickWheelStickHeld({ 0.0f, -0.4f }, VrQuickWheelStick::Up, true, 0.6f, 0.3f));
  CHECK(vrQuickWheelStickHeld({ 0.35f, 0.0f }, VrQuickWheelStick::Up, true, 0.6f, 0.3f));
  CHECK(!vrQuickWheelStickHeld({ 0.1f, 0.1f }, VrQuickWheelStick::Up, true, 0.6f, 0.3f));
}


TEST_CASE(sprint_toggle_starts_drains_ap_and_stops_on_release_or_second_press) {
  VrSprintRules sprint;

  // Moving forward without pressing L3 does not sprint
  VrSprintOutput out = sprint.update(forwardInput(80.0f, false));
  CHECK(!out.sprinting);
  CHECK_NEAR(out.speedMult, 1.0f, 1e-6);
  CHECK_NEAR(out.apDrain, 0.0f, 1e-6);

  // Pressing L3 starts toggle sprint
  out = sprint.update(forwardInput(80.0f, true));
  CHECK(out.sprinting);
  CHECK_NEAR(out.speedMult, 1.45f, 1e-6);
  CHECK_NEAR(out.apDrain, 12.0f * Frame, 1e-5);

  // Releasing L3 keeps sprinting while pushing forward
  out = sprint.update(forwardInput(79.0f, false));
  CHECK(out.sprinting);

  // Hysteresis keeps sprint between Keep and Start thresholds
  VrSprintInput partial = forwardInput(78.0f, false);
  partial.move.y = 0.35f;
  CHECK(sprint.update(partial).sprinting);

  // Pulling stick back stops sprint
  partial.move.y = 0.1f;
  CHECK(!sprint.update(partial).sprinting);

  // Second press toggles off
  CHECK(sprint.update(forwardInput(75.0f, true)).sprinting);
  CHECK(sprint.update(forwardInput(75.0f, false)).sprinting);
  CHECK(!sprint.update(forwardInput(75.0f, true)).sprinting);
}


TEST_CASE(sprint_respects_ap_limits_and_zero_ap_mode) {
  VrSprintRules sprint;

  // Below minStartAp refuses to start
  CHECK(!sprint.update(forwardInput(5.0f, true)).sprinting);
  CHECK(!sprint.update(forwardInput(5.0f, false)).sprinting);

  // Above minStartAp starts and runs until AP hits 0
  CHECK(sprint.update(forwardInput(15.0f, true)).sprinting);
  CHECK(sprint.update(forwardInput(2.0f, false)).sprinting);
  CHECK(!sprint.update(forwardInput(0.0f, false)).sprinting);

  // Zero AP drain allows sprinting even at 0 AP
  VrSprintConfig freeConfig;
  freeConfig.apPerSecond = 0.0f;
  sprint.setConfig(freeConfig);
  VrSprintOutput out = sprint.update(forwardInput(0.0f, true));
  CHECK(out.sprinting);
  CHECK_NEAR(out.apDrain, 0.0f, 1e-6);

  // Positive AP drain with minStartAp = 0 must still refuse to start at 0 AP
  VrSprintConfig zeroMinConfig;
  zeroMinConfig.hold       = true;
  zeroMinConfig.minStartAp = 0.0f;
  sprint.setConfig(zeroMinConfig);
  sprint.reset();
  CHECK(!sprint.update(forwardInput(0.0f, true)).sprinting);
  CHECK(!sprint.update(forwardInput(0.0f, true)).sprinting);
}


TEST_CASE(sprint_toggle_press_before_pushing_forward_starts_sprint) {
  VrSprintRules sprint;

  // Clicking while standing, then pushing forward within PressLatchTime
  VrSprintInput still = forwardInput(80.0f, true);
  still.move = { 0.0f, 0.0f };
  CHECK(!sprint.update(still).sprinting);

  still.buttonPressed = false;
  for (int i = 0; i < 10; i++)
    CHECK(!sprint.update(still).sprinting);

  CHECK(sprint.update(forwardInput(80.0f, false)).sprinting);

  // A second click still toggles off, and the stick staying forward does not restart it
  CHECK(!sprint.update(forwardInput(79.0f, true)).sprinting);
  CHECK(!sprint.update(forwardInput(79.0f, false)).sprinting);

  // Half forward (below the start threshold), then fully forward
  sprint.reset();
  VrSprintInput half = forwardInput(80.0f, true);
  half.move.y = 0.4f;
  CHECK(!sprint.update(half).sprinting);
  half.buttonPressed = false;
  CHECK(!sprint.update(half).sprinting);
  CHECK(sprint.update(forwardInput(80.0f, false)).sprinting);
}


TEST_CASE(sprint_toggle_press_expires_after_latch_time) {
  VrSprintRules sprint;

  VrSprintInput still = forwardInput(80.0f, true);
  still.move = { 0.0f, 0.0f };
  CHECK(!sprint.update(still).sprinting);

  // About 0.5 s later the click no longer counts
  still.buttonPressed = false;
  for (int i = 0; i < 45; i++)
    CHECK(!sprint.update(still).sprinting);

  CHECK(!sprint.update(forwardInput(80.0f, false)).sprinting);

  // A click while stopped after a sprint does not count as a latch once it expired either
  CHECK(sprint.update(forwardInput(80.0f, true)).sprinting);
  VrSprintInput released = forwardInput(80.0f, false);
  released.move = { 0.0f, 0.0f };
  CHECK(!sprint.update(released).sprinting);
  for (int i = 0; i < 45; i++)
    CHECK(!sprint.update(released).sprinting);
  CHECK(!sprint.update(forwardInput(80.0f, false)).sprinting);
}


TEST_CASE(sprint_hold_mode_sprints_only_while_held) {
  VrSprintConfig config;
  config.hold = true;
  VrSprintRules sprint(config);

  CHECK(sprint.update(forwardInput(50.0f, true)).sprinting);
  CHECK(sprint.update(forwardInput(49.0f, true)).sprinting);
  CHECK(!sprint.update(forwardInput(48.0f, false)).sprinting);
}


TEST_CASE(sprint_stands_up_from_button_sneak_but_not_physical_crouch) {
  VrSprintRules sprint;

  // Physical crouch blocks sprint without pulsing stand-up
  VrSprintInput phys = forwardInput(80.0f, true);
  phys.sneaking      = true;
  phys.physicalSneak = true;
  VrSprintOutput out = sprint.update(phys);
  CHECK(!out.sprinting);
  CHECK(!out.standUp);

  // Release button
  phys.buttonPressed = false;
  sprint.update(phys);

  // Button sneak: pressing L3 pulses standUp, then transitions to sprint once game stands up
  VrSprintInput btn = forwardInput(80.0f, true);
  btn.sneaking      = true;
  btn.physicalSneak = false;
  out = sprint.update(btn);
  CHECK(!out.sprinting);
  CHECK(out.standUp);

  btn.buttonPressed = false;
  btn.sneaking      = false;
  out = sprint.update(btn);
  CHECK(out.sprinting);
  CHECK(!out.standUp);

  // Entering sneak while sprinting cancels sprint
  btn.sneaking = true;
  out = sprint.update(btn);
  CHECK(!out.sprinting);
  CHECK(!out.standUp);
}
