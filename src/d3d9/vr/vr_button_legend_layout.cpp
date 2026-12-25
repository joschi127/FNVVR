#include <cmath>

#include "vr_button_legend_layout.h"
#include "vr_math.h"

namespace dxvk {

  VrButtonLegendButtons vrButtonLegendButtons(VrHand hand) {
    return hand == VrHand::Left
      ? VrButtonLegendButtons { 'Y', 'X' }
      : VrButtonLegendButtons { 'B', 'A' };
  }


  VrPose vrComputeButtonLegendPose(const VrControllerState& hand, const VrPose& head) {
    VrVector3 centre = hand.gripPose.position + VrVector3 { 0.0f, VrButtonLegendLayout::Lift, 0.0f };

    VrPose pose = vrComputePanelPoseTowards(head, centre,
      vrLength(centre - head.position), VrButtonLegendLayout::MaxPitch);
    pose.position = centre;
    return pose;
  }


  int32_t VrButtonLegendGaze::update(const VrPose* head,
      const std::array<const VrPose*, VrHandCount>& legends, float dt) {
    int32_t looked = -1;
    float   best   = std::cos(MaxAngle);

    if (head) {
      VrVector3 forward = vrRotate(head->orientation, { 0.0f, 0.0f, -1.0f });

      for (uint32_t i = 0; i < VrHandCount; i++) {
        if (!legends[i])
          continue;

        VrVector3 to = legends[i]->position - head->position;
        float distance = vrLength(to);

        if (distance <= 1e-4f || distance > MaxDistance)
          continue;

        float cosine = vrDot(forward, to) / distance;

        if (cosine >= best) {
          best   = cosine;
          looked = int32_t(i);
        }
      }
    }

    if (looked >= 0 && looked == m_shown) {
      m_awayTime  = 0.0f;
      m_candidate = -1;
      m_lookTime  = 0.0f;
      return m_shown;
    }

    // The legend shown is not looked at: it goes after a while
    if (m_shown >= 0) {
      m_awayTime += dt;

      if (m_awayTime >= HideDelay)
        m_shown = -1;
    }

    // Another one looked at long enough takes its place
    if (looked < 0 || looked != m_candidate) {
      m_candidate = looked;
      m_lookTime  = 0.0f;
    } else {
      m_lookTime += dt;
    }

    if (m_candidate >= 0 && m_lookTime >= ShowDelay) {
      m_shown     = m_candidate;
      m_candidate = -1;
      m_lookTime  = 0.0f;
      m_awayTime  = 0.0f;
    }

    return m_shown;
  }


  void VrButtonLegendGaze::reset() {
    m_shown     = -1;
    m_candidate = -1;
    m_lookTime  = 0.0f;
    m_awayTime  = 0.0f;
  }

}
