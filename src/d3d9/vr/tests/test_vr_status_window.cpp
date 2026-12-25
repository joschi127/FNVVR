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
