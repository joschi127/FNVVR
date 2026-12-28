#include "test.h"

#include "../vr_status_window_rules.h"

using namespace dxvk;


TEST_CASE(status_window_only_when_the_game_has_no_window_on_the_desktop) {
  CHECK(vrStatusWindowWanted(true, true, false, false));
  // Off by the option
  CHECK(!vrStatusWindowWanted(false, true, false, false));
  // The game's own window is shown (d3d9.vrHideGameWindow = False, the emulator)
  CHECK(!vrStatusWindowWanted(true, false, false, false));
  // The preview or the spectator is a window already
  CHECK(!vrStatusWindowWanted(true, true, true, false));
  CHECK(!vrStatusWindowWanted(true, true, false, true));
}


TEST_CASE(desktop_windows_button_opens_the_spectator_and_closing_it_leads_back) {
  using Step = VrDesktopWindows::Step;
  VrDesktopWindows windows;
  CHECK(windows.start());
  CHECK(windows.statusShown());
  CHECK(windows.step(false) == Step::None);

  // Twice: it can be opened and closed as often as wanted
  for (int i = 0; i < 2; i++) {
    CHECK(windows.requestSpectator());
    CHECK(!windows.statusShown());
    // A second click before the next frame changes nothing
    CHECK(!windows.requestSpectator());
    // Waits until the main thread has opened it
    CHECK(windows.step(false) == Step::Open);
    CHECK(windows.step(false) == Step::Open);
    CHECK(windows.step(true) == Step::None);

    // Closing asks nothing, also when closed again before it is gone
    CHECK(windows.closeSpectator());
    CHECK(windows.closeSpectator());
    CHECK(windows.statusShown());
    CHECK(windows.step(true) == Step::Close);
    CHECK(windows.step(false) == Step::None);
  }
}


TEST_CASE(desktop_windows_spectator_from_the_start_is_not_managed) {
  VrDesktopWindows windows;
  // d3d9.vrSpectator = True: closing it asks whether to quit, no button
  CHECK(!windows.closeSpectator());
  CHECK(!windows.requestSpectator());
  CHECK(!windows.statusShown());
  CHECK(windows.step(true) == VrDesktopWindows::Step::None);
  CHECK(windows.step(false) == VrDesktopWindows::Step::None);
}


TEST_CASE(desktop_windows_failed_spectator_leads_back_and_can_be_tried_again) {
  VrDesktopWindows windows;
  CHECK(windows.start());
  CHECK(windows.requestSpectator());
  windows.spectatorFailed();
  CHECK(windows.statusShown());
  // Not tried again by itself each frame
  CHECK(windows.step(false) == VrDesktopWindows::Step::None);
  CHECK(windows.requestSpectator());
}


TEST_CASE(desktop_windows_start_once_and_again_after_stop) {
  VrDesktopWindows windows;
  CHECK(windows.start());
  CHECK(!windows.start());
  CHECK(windows.requestSpectator());
  // The start's leftovers do not take the player's spectator away
  CHECK(!windows.start());
  CHECK(windows.step(true) == VrDesktopWindows::Step::None);
  // No VR session: neither window
  windows.stop();
  CHECK(!windows.statusShown());
  CHECK(!windows.requestSpectator());
  CHECK(windows.start());
  CHECK(windows.statusShown());
}


TEST_CASE(quit_answer_waits_until_it_is_taken) {
  VrQuitRequest request;
  CHECK(!request.pending());
  CHECK(request.begin());
  CHECK(!request.pending());
  request.answer(true);
  // Said while the game still loads: kept, however often it is looked at
  CHECK(request.pending());
  CHECK(request.pending());
  CHECK(request.take());
  CHECK(!request.pending());
}


TEST_CASE(quit_question_is_asked_once_at_a_time) {
  VrQuitRequest request;
  CHECK(!request.asking());
  CHECK(request.begin());
  CHECK(request.asking());
  // Closing a window again while the question is open asks nothing more
  CHECK(!request.begin());
  request.answer(false);
  CHECK(!request.asking());
  CHECK(!request.take());
  // No: it can be asked again
  CHECK(request.begin());
}


TEST_CASE(quit_answer_yes_is_taken_once_and_ends_the_questions) {
  VrQuitRequest request;
  CHECK(request.begin());
  request.answer(true);
  CHECK(!request.asking());
  CHECK(request.take());
  CHECK(!request.take());
  // The game is quitting: no further question
  CHECK(!request.begin());
}


TEST_CASE(quit_answer_yes_before_it_is_taken_asks_nothing_more) {
  VrQuitRequest request;
  CHECK(request.begin());
  request.answer(true);
  CHECK(!request.begin());
  CHECK(request.take());
}
