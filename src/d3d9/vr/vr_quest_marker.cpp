#include <algorithm>
#include <cmath>

#include "../../util/log/log.h"

#include "vr_math.h"
#include "vr_quest_marker.h"

namespace dxvk {

  namespace {

    constexpr char QuestPicture[] = "interface\\hud\\glow_hud_compass_objective_marker.dds";

    // Placed anew when it moved by more than this share of its distance or
    // turned at all, as the tiles anchored in the world
    constexpr float    MoveToShow = 0.0005f;
    constexpr float    TurnToShow = 0.9999999f;

    // Frames hidden before the texture is let go of (about 10 s)
    constexpr uint32_t ReleaseAfterFrames = 900;

  }


  VrQuestMarker::VrQuestMarker(VrPainter& painter, IVRBackend& backend, VrGameImages& images)
  : m_panel(painter, backend, VrPanelId::QuestMarker),
    m_list(VrQuestMarkerImage::Width, VrQuestMarkerImage::Height),
    m_images(images) { }


  VrQuestMarker::~VrQuestMarker() {
    hide();
  }


  void VrQuestMarker::hide() {
    m_panel.hide();
    m_placed = false;
  }


  void VrQuestMarker::show(bool shown, const VrVector3& target, const VrVector3& player,
      const VrPose& reference, const VrGameCameraPose& camera, const VrPose& head) {
    if (!shown || !m_config.enabled || m_failed) {
      hide();

      // Let go of the texture when there was no target for a while
      if (m_drawn && ++m_idleFrames > ReleaseAfterFrames) {
        m_panel.release();
        m_drawn = false;
        m_idleFrames = 0;
      }

      return;
    }

    m_idleFrames = 0;

    // The arrow's tip above the target
    VrVector3 tip = { target.x, target.y, target.z + std::clamp(m_config.height, -5.0f, 20.0f) * VrGameUnitsPerMetre };
    VrVector3 anchor = vrTransformPoint(reference, vrComputeGamePointInReference(camera, tip, VrGameUnitsPerMetre));
    VrWorldTilePlace place = vrPlaceQuestMarker(m_config, head, anchor);

    if (!place.visible) {
      hide();
      return;
    }

    // In steps that change its text, as on the compass
    int32_t metres = vrCompassDistanceStep(vrCompassMetres(player, target));
    int32_t level  = vrQuestTargetLevel((target.z - player.z) / VrGameUnitsPerMetre, m_config.levelMetres);

    if (!m_drawn || metres != m_shownMetres || level != m_shownLevel) {
      vrPaintQuestMarker(m_list, m_images.picture(QuestPicture), m_images.font(), VrGameImages::hudColour(), metres, level);

      if (!m_panel.paint(m_list)) {
        Logger::err("VR: Failed to draw the quest's marker in the world, it is not shown");
        m_failed = true;
        hide();
        return;
      }

      m_drawn       = true;
      m_placed      = false;
      m_shownMetres = metres;
      m_shownLevel  = level;
    }

    // The image stands on the arrow's tip: up by half its height
    VrVector3 up = vrRotate(place.pose.orientation, { 0.0f, 1.0f, 0.0f });
    float lift = 0.5f * place.width * float(VrQuestMarkerImage::Height) / float(VrQuestMarkerImage::Width);
    place.pose.position.x += up.x * lift;
    place.pose.position.y += up.y * lift;
    place.pose.position.z += up.z * lift;

    VrVector3 moved = {
      place.pose.position.x - m_shownPose.position.x,
      place.pose.position.y - m_shownPose.position.y,
      place.pose.position.z - m_shownPose.position.z };
    const VrQuaternion& a = place.pose.orientation;
    const VrQuaternion& b = m_shownPose.orientation;
    float turned = std::fabs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w);

    if (!m_placed || !m_panel.shown()) {
      m_panel.show(place.pose, place.width);
      m_placed     = true;
      m_shownPose  = place.pose;
      m_shownWidth = place.width;
    } else if (vrLength(moved) > MoveToShow * std::min(place.distance, std::max(m_config.maxDistance, 1.0f)) || turned < TurnToShow
     || std::fabs(place.width - m_shownWidth) > 0.01f * place.width) {
      m_panel.move(place.pose, place.width);
      m_shownPose  = place.pose;
      m_shownWidth = place.width;
    }
  }

}
