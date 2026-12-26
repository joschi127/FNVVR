#include <algorithm>
#include <cmath>

#include "vr_sprint_rules.h"

namespace dxvk {

  bool VrRightStickFlick::update(const VrVector2& stick, bool allowed, float dt) {
    float step = std::max(dt, 0.0f);
    // Deflection along the flick's direction, and across it
    float along = m_sign * stick.y;

    if (!allowed) {
      m_pulseTime = 0.0f;

      if (along >= PressThreshold)
        m_armed = false;
      else if (along <= ReleaseThreshold)
        m_armed = true;

      return false;
    }

    if (m_armed
     && along >= PressThreshold
     && along >= ConeRatio * std::abs(stick.x)) {
      m_armed     = false;
      m_pulseTime = PulseDuration;
    } else if (!m_armed && along <= ReleaseThreshold) {
      m_armed = true;
    }

    if (m_pulseTime > 0.0f) {
      m_pulseTime = std::max(0.0f, m_pulseTime - step);
      return true;
    }

    return false;
  }


  void VrRightStickFlick::reset() {
    m_armed     = true;
    m_pulseTime = 0.0f;
  }


  VrQuickWheelStick vrChooseQuickWheelStick(bool downSneaks, bool upJumps) {
    if (!downSneaks)
      return VrQuickWheelStick::Down;

    return upJumps ? VrQuickWheelStick::None : VrQuickWheelStick::Up;
  }


  bool vrQuickWheelStickHeld(const VrVector2& stick, VrQuickWheelStick way, bool open,
      float openDeflection, float keep) {
    if (open)
      return std::sqrt(stick.x * stick.x + stick.y * stick.y) >= keep;

    switch (way) {
      case VrQuickWheelStick::Down: return stick.y <= -openDeflection;
      case VrQuickWheelStick::Up:   return stick.y >=  openDeflection;
      case VrQuickWheelStick::None: break;
    }

    return false;
  }


  void VrSprintRules::setConfig(const VrSprintConfig& config) {
    m_config = config;

    if (!m_config.enabled)
      stop();
  }


  void VrSprintRules::stop() {
    m_active       = false;
    m_standingUp   = false;
    m_standUpTime  = 0.0f;
    m_standUpPulse = 0.0f;
  }


  void VrSprintRules::reset() {
    m_wasPressed   = false;
    m_pendingPress = 0.0f;
    stop();
  }


  VrSprintOutput VrSprintRules::update(const VrSprintInput& input) {
    VrSprintOutput output;
    float dt = std::clamp(input.dt, 0.0f, MaxStepTime);

    bool justPressed = input.buttonPressed && !m_wasPressed;
    m_wasPressed = input.buttonPressed;

    float forwardThreshold = (m_active || m_standingUp)
      ? ForwardKeepThreshold
      : ForwardStartThreshold;
    bool pushingForward = input.move.y >= forwardThreshold;

    // A toggle press before the stick is forward is kept for a moment, so
    // clicking first and then pushing forward also starts the sprint
    m_pendingPress = std::max(0.0f, m_pendingPress - dt);

    if (justPressed && !m_config.hold && m_config.enabled && input.allowed
     && !m_active && !m_standingUp && !pushingForward)
      m_pendingPress = PressLatchTime;

    if (!m_config.enabled || !input.allowed || !pushingForward) {
      stop();
      return output;
    }

    if (input.sneaking && input.physicalSneak) {
      stop();
      return output;
    }

    bool usesAp     = m_config.apPerSecond > 0.0f;
    bool hasKeepAp  = !usesAp || input.actionPoints > 0.0f;
    bool hasStartAp = !usesAp || (hasKeepAp && input.actionPoints >= m_config.minStartAp);

    if (m_config.hold) {
      if (!input.buttonPressed) {
        stop();
        return output;
      }

      if (!m_active && !m_standingUp) {
        if (!hasStartAp)
          return output;

        if (input.sneaking) {
          m_standingUp   = true;
          m_standUpTime  = StandUpGraceTime;
          m_standUpPulse = StandUpPulseTime;
        } else {
          m_active = true;
        }
      } else if (m_active && !hasKeepAp) {
        stop();
        return output;
      }
    } else {
      if (justPressed && (m_active || m_standingUp)) {
        stop();
        return output;
      }

      if ((justPressed || m_pendingPress > 0.0f) && !m_active && !m_standingUp) {
        m_pendingPress = 0.0f;

        if (hasStartAp) {
          if (input.sneaking) {
            m_standingUp   = true;
            m_standUpTime  = StandUpGraceTime;
            m_standUpPulse = StandUpPulseTime;
          } else {
            m_active = true;
          }
        }
      }

      if (m_active && !hasKeepAp) {
        stop();
        return output;
      }
    }

    if (m_standingUp) {
      if (!input.sneaking) {
        m_standingUp   = false;
        m_standUpTime  = 0.0f;
        m_standUpPulse = 0.0f;

        if (hasKeepAp)
          m_active = true;
      } else {
        m_standUpTime = std::max(0.0f, m_standUpTime - dt);

        if (m_standUpTime <= 0.0f) {
          stop();
        } else if (m_standUpPulse > 0.0f) {
          output.standUp = true;
          m_standUpPulse = std::max(0.0f, m_standUpPulse - dt);
        }

        return output;
      }
    }

    // If the player started sneaking while sprinting (e.g. via right stick down),
    // sneaking takes precedence and ends the sprint.
    if (m_active && input.sneaking) {
      stop();
      return output;
    }

    if (m_active) {
      output.sprinting = true;
      output.speedMult = std::max(1.0f, m_config.speedMult);
      output.apDrain   = usesAp ? m_config.apPerSecond * dt : 0.0f;
    }

    return output;
  }

}
