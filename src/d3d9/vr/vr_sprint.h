#pragma once

#include <memory>

#include "vr_sprint_rules.h"

namespace dxvk {

  /**
   * \brief Drives VR sprinting from the player's state and action points
   *
   * Checks the game's movement constraints (alive, not sitting, not
   * knocked out, not overencumbered, not swimming, movement controls
   * enabled), drains action points while sprinting (unless in god mode),
   * and exposes the horizontal speed multiplier for VrRoomscale's
   * MobileObject::Move hook. Never writes to the SpeedMult actor value, so
   * savegames are never affected.
   *
   * Only used on the game's main thread.
   */
  class VrSprint {

  public:

    /**
     * \brief Verifies the game functions used to check state and drain AP
     *
     * \returns \c nullptr if the executable is not the supported version
     */
    static std::unique_ptr<VrSprint> install();

    void setConfig(const VrSprintConfig& config);

    bool enabled() const {
      return m_rules.config().enabled;
    }

    /**
     * \brief Updates sprinting for one frame
     *
     * \param [in] buttonPressed Whether the sprint button (L3) is held
     * \param [in] move Left stick position in [-1, 1]
     * \param [in] inGame Whether gameplay input is active and movement is not held
     * \param [in] physicalSneak Whether physical crouch controls sneaking
     * \param [in] dt Duration of the frame in seconds
     */
    void update(
            bool                  buttonPressed,
      const VrVector2&            move,
            bool                  inGame,
            bool                  physicalSneak,
            float                 dt);

    bool sprinting() const {
      return m_output.sprinting;
    }

    float speedMult() const {
      return m_output.speedMult;
    }

    bool holdsStandUp() const {
      return m_output.standUp;
    }

  private:

    VrSprint() = default;

    bool           m_canDrainAp = false;
    bool           m_loggedMode = false;
    VrSprintRules  m_rules;
    VrSprintOutput m_output;

  };

}
