#pragma once

#include <cstddef>
#include <cstdint>

#include "vr_game_space.h"

namespace dxvk {

  /**
   * \brief Head and hands of the player in the game world, for other mods
   *
   * FNVVR does nothing with it. A mod that shows the player to others, such
   * as a co-op mod, may read it through the export FNVVR_BodyPose of
   * d3d9.dll (see docs/body-pose.md) to move the arms and the head of the
   * character the others see. Without such a mod nothing reads it.
   *
   * The layout is the export's: it only grows at its end, and a reader
   * passes the size it knows.
   */
  struct VrBodyPoseExport {
    /// Set by the reader: the size of the structure it knows
    uint32_t size;
    /// Changes whenever FNVVR writes the pose (at least once per frame)
    uint32_t frame;
    /// Which parts are valid: bit 0 head, bit 1 left hand, bit 2 right hand
    uint32_t valid;
    /// Head: position, then the direction it looks and its up, game units
    float    head[9];
    /// Left, then right hand: the grip's position, then the direction the
    /// controller points and its up, game units
    float    hands[2][9];
    /// The body's heading without the head's yaw, radians as the game's
    /// heading (the player's heading is it plus the head's yaw); since the
    /// second version
    float    bodyHeading;
  };

  /// The size of the first version (without bodyHeading)
  constexpr uint32_t VrBodyPoseFirstSize = 3 * sizeof(uint32_t) + 27 * sizeof(float);

  // The layout other mods read: only ever grows at the end
  static_assert(sizeof(VrBodyPoseExport) == 124, "FNVVR_BodyPose layout changed");
  static_assert(offsetof(VrBodyPoseExport, bodyHeading) == VrBodyPoseFirstSize, "FNVVR_BodyPose layout changed");

  constexpr uint32_t VrBodyPoseHead      = 1u << 0;
  constexpr uint32_t VrBodyPoseLeftHand  = 1u << 1;
  constexpr uint32_t VrBodyPoseRightHand = 1u << 2;
  constexpr uint32_t VrBodyPoseBody      = 1u << 3;

  /**
   * \brief Sets the pose of this frame
   *
   * Called once per frame on the game's main thread. \c nullptr leaves a
   * part out (not tracked, or not in the game).
   */
  void vrSetBodyPose(
    const VrGameCameraPose* head,
    const VrGameCameraPose* leftHand,
    const VrGameCameraPose* rightHand,
    const float*            bodyHeading = nullptr);

  /**
   * \brief Reads the pose of the last frame, from any thread
   *
   * \param [in,out] out The reader's structure, its size set
   * \returns 1 with a valid part, 0 without one, -1 for a size this
   *    version cannot fill (smaller than the first version's). A reader of
   *    the first version gets that part only.
   */
  int32_t vrReadBodyPose(VrBodyPoseExport* out);

}
