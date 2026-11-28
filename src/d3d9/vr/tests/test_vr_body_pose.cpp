#include "test.h"

#include "../vr_body_pose.h"

using namespace dxvk;

namespace {

  VrGameCameraPose pose(float x) {
    VrGameCameraPose p;
    p.position = { x, x + 1.0f, x + 2.0f };
    p.forward  = { 0.0f, 1.0f, 0.0f };
    p.up       = { 0.0f, 0.0f, 1.0f };
    return p;
  }

}


TEST_CASE(body_pose_export_gives_the_parts_of_the_last_frame) {
  VrGameCameraPose head = pose(10.0f), right = pose(30.0f);

  vrSetBodyPose(&head, nullptr, &right);

  VrBodyPoseExport out = { sizeof(VrBodyPoseExport) };
  CHECK(vrReadBodyPose(&out) == 1);
  CHECK(out.size == sizeof(VrBodyPoseExport));
  CHECK(out.valid == (VrBodyPoseHead | VrBodyPoseRightHand));
  CHECK(out.head[0] == 10.0f && out.head[2] == 12.0f && out.head[4] == 1.0f && out.head[8] == 1.0f);
  CHECK(out.hands[1][0] == 30.0f && out.hands[1][1] == 31.0f);
  uint32_t frame = out.frame;

  // Nothing tracked: nothing valid, and the frame still counts
  vrSetBodyPose(nullptr, nullptr, nullptr);
  CHECK(vrReadBodyPose(&out) == 0);
  CHECK(out.valid == 0);
  CHECK(out.frame == frame + 1);
}


TEST_CASE(body_pose_export_refuses_a_smaller_structure) {
  VrBodyPoseExport out = { 8 };
  CHECK(vrReadBodyPose(&out) == -1);
  CHECK(vrReadBodyPose(nullptr) == -1);
}
