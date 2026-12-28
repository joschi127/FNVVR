#include <cmath>

#include "test.h"

#include "../vr_button_legend_layout.h"
#include "../vr_math.h"

using namespace dxvk;

namespace {

  constexpr float Frame = 1.0f / 90.0f;

  // Head at 1.7 m looking along -Z, level
  VrPose headAhead() {
    VrPose head;
    head.position = { 0.0f, 1.7f, 0.0f };
    return head;
  }

  VrControllerState controllerAt(const VrVector3& position) {
    VrControllerState controller;
    controller.isActive          = true;
    controller.gripPose.position = position;
    controller.aimPose.position  = position;
    return controller;
  }

  int32_t run(VrButtonLegendGaze& gaze, const VrPose& head, const VrPose* left, const VrPose* right, float seconds) {
    int32_t shown = -1;

    for (float t = 0.0f; t < seconds; t += Frame)
      shown = gaze.update(&head, { left, right }, Frame);

    return shown;
  }

}


TEST_CASE(button_legend_names_each_hands_face_buttons_upper_first) {
  VrButtonLegendButtons left  = vrButtonLegendButtons(VrHand::Left);
  VrButtonLegendButtons right = vrButtonLegendButtons(VrHand::Right);
  CHECK(left.upper == 'Y' && left.lower == 'X');
  CHECK(right.upper == 'B' && right.lower == 'A');
}


TEST_CASE(button_legend_holds_both_buttons_close_together) {
  float both = 2.0f * VrButtonLegendLayout::ButtonSize + VrButtonLegendLayout::ButtonGap;
  CHECK(both <= float(VrButtonLegendLayout::ImageHeight));
  CHECK(VrButtonLegendLayout::ButtonSize <= float(VrButtonLegendLayout::ImageWidth));
  // The game's button pictures fill the middle 32 pixels of their square: between
  // them, in the room, two thirds of the 13.8 mm of before (0.022 m wide, gap 12)
  float metres = VrButtonLegendLayout::DefaultWidth / float(VrButtonLegendLayout::ImageWidth);
  float space  = (VrButtonLegendLayout::ButtonSize + VrButtonLegendLayout::ButtonGap - 32.0f) * metres;
  CHECK(space > 0.007f && space < 0.010f);
}


TEST_CASE(button_legend_stands_above_the_controller_facing_the_head) {
  VrPose head = headAhead();
  VrControllerState hand = controllerAt({ 0.2f, 1.2f, -0.4f });

  VrPose pose = vrComputeButtonLegendPose(hand, head);
  CHECK_NEAR(pose.position.x, 0.2f, 1e-5f);
  CHECK_NEAR(pose.position.y, 1.2f + VrButtonLegendLayout::Lift, 1e-5f);
  CHECK_NEAR(pose.position.z, -0.4f, 1e-5f);

  // Its front (+Z) points back towards the head
  VrVector3 normal = vrRotate(pose.orientation, { 0.0f, 0.0f, 1.0f });
  VrVector3 toHead = head.position - pose.position;
  CHECK(vrDot(normal, toHead) > 0.9f * vrLength(toHead));
}


TEST_CASE(button_legend_shows_the_hand_looked_at_after_a_moment_and_hides_after_looking_away) {
  VrPose head = headAhead();

  // Left legend right in the view's centre, right one far to the side
  VrPose left;
  left.position = { 0.0f, 1.7f, -0.5f };
  VrPose right;
  right.position = { 0.6f, 1.0f, -0.1f };

  VrButtonLegendGaze gaze;
  CHECK(gaze.update(&head, { &left, &right }, Frame) == -1);
  CHECK(run(gaze, head, &left, &right, 0.5f * VrButtonLegendGaze::ShowDelay) == -1);
  CHECK(run(gaze, head, &left, &right, VrButtonLegendGaze::ShowDelay) == int32_t(VrHand::Left));

  // A short glance away keeps it, a longer one hides it
  VrPose away;
  away.position = { 0.0f, 0.2f, 0.6f };
  CHECK(run(gaze, head, &away, &right, 0.5f * VrButtonLegendGaze::HideDelay) == int32_t(VrHand::Left));
  CHECK(run(gaze, head, &away, &right, VrButtonLegendGaze::HideDelay) == -1);

  // Looking at the right hand shows its legend instead
  right.position = { 0.05f, 1.6f, -0.45f };
  CHECK(run(gaze, head, &away, &right, 2.0f * VrButtonLegendGaze::ShowDelay) == int32_t(VrHand::Right));

  // Too far away, or not tracked, it is not looked at
  VrButtonLegendGaze far;
  VrPose distant;
  distant.position = { 0.0f, 1.7f, -1.5f };
  CHECK(run(far, head, &distant, nullptr, 1.0f) == -1);
  CHECK(far.update(nullptr, { &left, &right }, Frame) == -1);
}


TEST_CASE(button_legend_prefers_the_hand_nearer_the_view_centre) {
  VrPose head = headAhead();
  VrPose left;
  left.position = { -0.08f, 1.65f, -0.5f };
  VrPose right;
  right.position = { 0.02f, 1.69f, -0.5f };

  VrButtonLegendGaze gaze;
  CHECK(run(gaze, head, &left, &right, 1.0f) == int32_t(VrHand::Right));
}
