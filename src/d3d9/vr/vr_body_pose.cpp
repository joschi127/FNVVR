#include <algorithm>
#include <cstring>
#include <mutex>

#include "vr_body_pose.h"

namespace dxvk {

  namespace {

    std::mutex       g_bodyPoseMutex;
    VrBodyPoseExport g_bodyPose = { sizeof(VrBodyPoseExport) };

    void put(float (&to)[9], const VrGameCameraPose& pose) {
      const VrVector3 parts[3] = { pose.position, pose.forward, pose.up };

      for (uint32_t i = 0; i < 3; i++) {
        to[i * 3 + 0] = parts[i].x;
        to[i * 3 + 1] = parts[i].y;
        to[i * 3 + 2] = parts[i].z;
      }
    }

  }


  void vrSetBodyPose(
    const VrGameCameraPose* head,
    const VrGameCameraPose* leftHand,
    const VrGameCameraPose* rightHand,
    const float*            bodyHeading) {
    std::lock_guard lock(g_bodyPoseMutex);

    g_bodyPose.frame += 1;
    g_bodyPose.valid  = 0;

    if (head) {
      put(g_bodyPose.head, *head);
      g_bodyPose.valid |= VrBodyPoseHead;
    }

    if (leftHand) {
      put(g_bodyPose.hands[0], *leftHand);
      g_bodyPose.valid |= VrBodyPoseLeftHand;
    }

    if (rightHand) {
      put(g_bodyPose.hands[1], *rightHand);
      g_bodyPose.valid |= VrBodyPoseRightHand;
    }

    if (bodyHeading) {
      g_bodyPose.bodyHeading = *bodyHeading;
      g_bodyPose.valid |= VrBodyPoseBody;
    }
  }


  int32_t vrReadBodyPose(VrBodyPoseExport* out) {
    if (!out || out->size < VrBodyPoseFirstSize)
      return -1;

    std::lock_guard lock(g_bodyPoseMutex);

    // A reader of an earlier version gets its part (and no bit for what it
    // does not know); a larger structure of a later version keeps the rest
    uint32_t size = std::min<uint32_t>(out->size, sizeof(VrBodyPoseExport));
    std::memcpy(reinterpret_cast<char*>(out) + sizeof(out->size),
      reinterpret_cast<const char*>(&g_bodyPose) + sizeof(g_bodyPose.size),
      size - sizeof(out->size));

    if (size < sizeof(VrBodyPoseExport))
      out->valid &= ~VrBodyPoseBody;

    return out->valid ? 1 : 0;
  }

}
