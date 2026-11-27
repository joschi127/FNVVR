#include "test.h"

#include "../vr_action_filter.h"
#include "../vr_voice_gesture.h"

using namespace dxvk;

namespace {

  constexpr float Frame = 1.0f / 90.0f;

  VrActionState withA(bool down) {
    VrActionState actions;
    actions.setPressed(VrAction::Activate, down);
    return actions;
  }

}


TEST_CASE(voice_gesture_takes_a_at_the_pip_boy_only) {
  VrActionFilter filter;

  // Away from the Pip-Boy, A activates as always
  VrActionState out = filter.update(withA(true), VrInputContext::Game, Frame);
  CHECK(out.isPressed(VrAction::Activate));
  CHECK(!filter.voicePressed());
  filter.update(withA(false), VrInputContext::Game, Frame);

  // At the Pip-Boy, A is the gesture's and never reaches the game
  filter.setActivateVoice(true);
  out = filter.update(withA(true), VrInputContext::Game, Frame);
  CHECK(!out.isPressed(VrAction::Activate));
  CHECK(filter.voicePressed());
  CHECK(filter.voiceHeld());

  // Decided when the press starts: the hand moving away changes nothing
  filter.setActivateVoice(false);
  out = filter.update(withA(true), VrInputContext::Game, Frame);
  CHECK(!out.isPressed(VrAction::Activate));
  CHECK(!filter.voicePressed());
  CHECK(filter.voiceHeld());

  out = filter.update(withA(false), VrInputContext::Game, Frame);
  CHECK(!filter.voiceHeld());

  // A press started away from the Pip-Boy stays the game's when the hand gets there
  out = filter.update(withA(true), VrInputContext::Game, Frame);
  filter.setActivateVoice(true);
  out = filter.update(withA(true), VrInputContext::Game, Frame);
  CHECK(out.isPressed(VrAction::Activate));
  CHECK(!filter.voiceHeld());
}


TEST_CASE(voice_gesture_toggles_or_holds) {
  VrVoiceGesture gesture;
  CHECK(vrVoiceGestureState() == -1 || vrVoiceGestureState() == 0 || vrVoiceGestureState() == 1);

  gesture.setMode(VrVoiceGestureMode::Off);
  CHECK(vrVoiceGestureState() == -1);
  gesture.update(true, true);
  CHECK(!gesture.talking());
  CHECK(vrVoiceGestureState() == -1);

  gesture.setMode(VrVoiceGestureMode::Toggle);
  CHECK(vrVoiceGestureState() == 0);
  gesture.update(true, true);
  CHECK(gesture.talking() && vrVoiceGestureState() == 1);
  gesture.update(false, true);
  gesture.update(false, false);
  CHECK(gesture.talking());                 // stays on after the release
  gesture.update(true, true);
  CHECK(!gesture.talking() && vrVoiceGestureState() == 0);

  gesture.setMode(VrVoiceGestureMode::Hold);
  gesture.update(true, true);
  CHECK(gesture.talking() && vrVoiceGestureState() == 1);
  gesture.update(false, true);
  CHECK(gesture.talking());
  gesture.update(false, false);
  CHECK(!gesture.talking() && vrVoiceGestureState() == 0);

  VrVoiceGestureMode mode = VrVoiceGestureMode::Off;
  CHECK(vrParseVoiceGestureMode("toggle", mode) && mode == VrVoiceGestureMode::Toggle);
  CHECK(vrParseVoiceGestureMode("hold", mode) && mode == VrVoiceGestureMode::Hold);
  CHECK(!vrParseVoiceGestureMode("push", mode) && mode == VrVoiceGestureMode::Hold);
  gesture.setMode(VrVoiceGestureMode::Off);
}
