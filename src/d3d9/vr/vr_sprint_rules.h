#pragma once

#include "vr_types.h"

namespace dxvk {

  /**
   * \brief Configuration of VR sprinting on the left stick click
   */
  struct VrSprintConfig {
    /// Left stick click sprints instead of sneaking
    bool  enabled     = true;
    /// Hold left stick click to sprint instead of toggling
    bool  hold        = false;
    /// Horizontal movement multiplier while sprinting
    float speedMult   = 1.45f;
    /// Action points drained per second while sprinting (0 = no drain)
    float apPerSecond = 12.0f;
    /// Minimum action points required to start sprinting when apPerSecond > 0
    float minStartAp  = 10.0f;
  };

  /**
   * \brief Detects a vertical flick of the right stick
   *
   * The right stick only turns left and right during gameplay, so pulling
   * it straight down (sneak) or pushing it straight up (jump, see
   * d3d9.vrStickUpJump) is free as a shortcut. A cone check keeps diagonal
   * turns from triggering it, and release hysteresis ensures one pulse per
   * flick. Disallowed flicks (such as menu scrolling) disarm the detector
   * until the stick returns near centre.
   */
  class VrRightStickFlick {

  public:

    /// Deflection that triggers a pulse (stick.y <= -PressThreshold when down)
    static constexpr float PressThreshold   = 0.65f;
    /// Deflection under which the stick counts as released (stick.y >= -ReleaseThreshold when down)
    static constexpr float ReleaseThreshold = 0.35f;
    /// Minimum ratio |y| / |x| so diagonal turning does not trigger
    static constexpr float ConeRatio        = 1.5f;
    /// How long the game's control is held on each trigger, in seconds
    static constexpr float PulseDuration    = 0.1f;

    /**
     * \param [in] up Whether the flick goes up instead of down
     */
    explicit VrRightStickFlick(bool up = false)
    : m_sign(up ? 1.0f : -1.0f) { }

    /**
     * \brief Updates the detector for one frame
     *
     * \param [in] stick Right stick position in [-1, 1]
     * \param [in] allowed Whether the flick may trigger in this frame
     * \param [in] dt Frame duration in seconds
     * \returns Whether the game's control should be held this frame
     */
    bool update(const VrVector2& stick, bool allowed, float dt);

    void reset();

  private:

    float m_sign      = -1.0f;
    bool  m_armed     = true;
    float m_pulseTime = 0.0f;

  };

  /// Right stick pulled down sneaks (always, unless crouching physically)
  using VrRightStickSneak = VrRightStickFlick;

  /**
   * \brief Which way the right stick opens the quick wheel
   */
  enum class VrQuickWheelStick {
    /// Pulled down, the wheel's way before the sneak shortcut
    Down,
    /// Pushed up, while pulling down sneaks
    Up,
    /// Not at all: down sneaks and up jumps
    None,
  };

  /**
   * \brief Chooses the way the right stick opens the quick wheel
   *
   * Pulling the stick down sneaks unless the player sneaks by crouching, and
   * the wheel then opens with the stick pushed up instead, unless pushing it
   * up jumps (d3d9.vrStickUpJump): then the stick has no way left for it.
   *
   * \param [in] downSneaks Whether pulling the right stick down sneaks
   * \param [in] upJumps Whether pushing it up jumps
   */
  VrQuickWheelStick vrChooseQuickWheelStick(bool downSneaks, bool upJumps);

  /**
   * \brief Whether the right stick holds the quick wheel's control
   *
   * \param [in] stick Right stick position in [-1, 1]
   * \param [in] way Way the stick opens the wheel
   * \param [in] open Whether the wheel is open: it then stays open while
   *    the stick is pushed at least \c keep any way
   * \param [in] openDeflection Deflection the given way that opens it
   * \param [in] keep Deflection any way that keeps it open
   */
  bool vrQuickWheelStickHeld(const VrVector2& stick, VrQuickWheelStick way, bool open,
    float openDeflection, float keep);

  /**
   * \brief Inputs to the sprint state machine for a single frame
   */
  struct VrSprintInput {
    /// Whether the sprint button (left stick click) is currently held
    bool      buttonPressed = false;
    /// Left stick position in [-1, 1]
    VrVector2 move;
    /// Whether sprinting is allowed by game state (in-game, alive, not overencumbered/swimming/etc.)
    bool      allowed       = false;
    /// Whether the player is currently sneaking
    bool      sneaking      = false;
    /// Whether physical crouch controls sneaking (do not auto-stand on sprint)
    bool      physicalSneak = false;
    /// Current player action points
    float     actionPoints  = 0.0f;
    /// Frame duration in seconds
    float     dt            = 0.0f;
  };

  /**
   * \brief Result of the sprint state machine for a single frame
   */
  struct VrSprintOutput {
    /// Whether the player is actively sprinting this frame
    bool  sprinting = false;
    /// Horizontal movement multiplier to apply (1.0 when not sprinting)
    float speedMult = 1.0f;
    /// Action points to drain this frame
    float apDrain   = 0.0f;
    /// Whether to press the sneak control to stand up from button sneaking
    bool  standUp   = false;
  };

  /**
   * \brief Pure state machine for VR sprinting
   *
   * Supports toggle (default) and hold modes, forward-stick thresholds with
   * hysteresis, action-point drain with a minimum start threshold, and
   * automatic standing up when starting a sprint from button sneaking. In
   * toggle mode a press made shortly before the stick is pushed forward
   * (PressLatchTime) still starts the sprint, so the order does not matter.
   */
  class VrSprintRules {

  public:

    /// Forward stick deflection required to start sprinting
    static constexpr float ForwardStartThreshold = 0.5f;
    /// Forward stick deflection below which an active sprint stops
    static constexpr float ForwardKeepThreshold  = 0.25f;
    /// How long the sneak control is held to stand up from button sneak, in seconds
    static constexpr float StandUpPulseTime      = 0.1f;
    /// Maximum time to wait for the game to exit sneak before cancelling, in seconds
    static constexpr float StandUpGraceTime      = 0.5f;
    /// Maximum frame step used for action-point drain, in seconds
    static constexpr float MaxStepTime           = 0.1f;
    /// In toggle mode, how long a press made before the stick is forward still starts a sprint, in seconds
    static constexpr float PressLatchTime        = 0.3f;

    explicit VrSprintRules(const VrSprintConfig& config = VrSprintConfig())
    : m_config(config) { }

    void setConfig(const VrSprintConfig& config);

    const VrSprintConfig& config() const {
      return m_config;
    }

    /**
     * \brief Advances the sprint state for one frame
     */
    VrSprintOutput update(const VrSprintInput& input);

    bool sprinting() const {
      return m_active;
    }

    void reset();

  private:

    void stop();

    VrSprintConfig m_config;
    bool           m_wasPressed   = false;
    bool           m_active       = false;
    bool           m_standingUp   = false;
    float          m_standUpTime  = 0.0f;
    float          m_standUpPulse = 0.0f;
    float          m_pendingPress = 0.0f;

  };

}
