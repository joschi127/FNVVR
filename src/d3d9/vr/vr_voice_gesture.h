#pragma once

#include <cstdint>

namespace dxvk {

  /**
   * \brief What the voice gesture does
   */
  enum class VrVoiceGestureMode : uint32_t {
    /// No gesture: A at the Pip-Boy activates as anywhere else
    Off,
    /// Each press switches talking on or off
    Toggle,
    /// Talking while the press is held (push to talk)
    Hold,
  };

  /**
   * \brief Talking switched by a gesture: the right hand at the Pip-Boy on
   *    the left forearm and A
   *
   * FNVVR has no voice chat of its own. A mod that has one (such as a co-op
   * mod) may ask whether the player wants to talk through the export
   * FNVVR_VoiceGesture of d3d9.dll (see docs/voice-gesture.md); without
   * such a mod the gesture changes nothing but keeps A at the Pip-Boy from
   * the game. A press is decided when it starts (see VrActionFilter).
   */
  class VrVoiceGesture {

  public:

    void setMode(VrVoiceGestureMode mode);

    VrVoiceGestureMode mode() const {
      return m_mode;
    }

    /**
     * \brief Updates the state for a frame
     *
     * \param [in] pressed A press of the gesture started this frame
     * \param [in] held The press of the gesture is still held
     */
    void update(bool pressed, bool held);

    /**
     * \brief Whether the player wants to talk
     */
    bool talking() const {
      return m_talking;
    }

  private:

    VrVoiceGestureMode m_mode    = VrVoiceGestureMode::Off;
    bool               m_talking = false;

  };

  /**
   * \brief What the export reports: -1 without the gesture, 0 not talking,
   *    1 talking
   *
   * Read from any thread; set by the gesture on the game's main thread.
   */
  int32_t vrVoiceGestureState();

  void vrSetVoiceGestureState(int32_t state);

  /**
   * \brief Parses the mode's name: off, toggle or hold
   *
   * \returns \c false for an unknown name, \c mode unchanged
   */
  bool vrParseVoiceGestureMode(const char* name, VrVoiceGestureMode& mode);

}
