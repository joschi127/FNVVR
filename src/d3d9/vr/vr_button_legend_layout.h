#pragma once

#include <array>
#include <cstdint>

#include "vr_types.h"

namespace dxvk {

  /**
   * \brief Size and place of the legend of the controllers' face buttons
   */
  struct VrButtonLegendLayout {
    /// The image: two buttons stacked, the upper one first
    constexpr static uint32_t ImageWidth  = 64;
    constexpr static uint32_t ImageHeight = 116;
    /// Each button's square in the image, and the space between them:
    /// negative, as the game's button pictures fill only the middle 32 of
    /// the 60 pixels, so that 22 pixels are left between the two buttons
    constexpr static float    ButtonSize  = 60.0f;
    constexpr static float    ButtonGap   = -6.0f;
    /// How far above the controller's grip the legend's centre is, in metres
    constexpr static float    Lift        = 0.075f;
    /// Steepest the legend tilts to face the eyes, in radians (70 degrees)
    constexpr static float    MaxPitch    = 1.22f;
    /// Default width in the room, in metres (d3d9.vrButtonLegendSize)
    constexpr static float    DefaultWidth = 0.026f;
  };

  /**
   * \brief The face buttons of a hand's controller, upper one first
   *
   * Left: Y above X. Right: B above A.
   */
  struct VrButtonLegendButtons {
    char upper;
    char lower;
  };

  VrButtonLegendButtons vrButtonLegendButtons(VrHand hand);

  /**
   * \brief Where the legend of a hand stands: just above the controller,
   *    upright and facing the head
   */
  VrPose vrComputeButtonLegendPose(const VrControllerState& hand, const VrPose& head);

  /**
   * \brief Chooses the hand whose legend is shown: the one looked at
   *
   * A legend is looked at when it is within \ref MaxAngle of the view's
   * centre and \ref MaxDistance of the head. Of two, the one nearer the
   * centre counts. It appears after \ref ShowDelay and disappears once it
   * has not been looked at for \ref HideDelay, so that a glance past it or a
   * shaking hand does not make it flicker.
   */
  class VrButtonLegendGaze {

  public:

    /// Largest angle between the view's centre and the legend, in radians (20 degrees)
    constexpr static float MaxAngle    = 0.349f;
    /// Largest distance between the head and the legend, in metres
    constexpr static float MaxDistance = 1.0f;
    /// How long a legend is looked at before it appears, in seconds
    constexpr static float ShowDelay   = 0.15f;
    /// How long the player looks away before it disappears, in seconds
    constexpr static float HideDelay   = 0.4f;

    /**
     * \brief Updates the choice for a frame
     *
     * \param [in] head Head pose, \c nullptr if it is not tracked
     * \param [in] legends Each hand's legend pose, by VrHand, \c nullptr
     *    for a hand that is not tracked
     * \param [in] dt Time since the previous frame, in seconds
     * \returns The hand whose legend is shown, or -1 for none
     */
    int32_t update(const VrPose* head, const std::array<const VrPose*, VrHandCount>& legends, float dt);

    void reset();

    int32_t shown() const {
      return m_shown;
    }

  private:

    int32_t m_shown     = -1;
    int32_t m_candidate = -1;
    float   m_lookTime  = 0.0f;
    float   m_awayTime  = 0.0f;

  };

}
