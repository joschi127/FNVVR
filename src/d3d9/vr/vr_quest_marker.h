#pragma once

#include "vr_compass_layout.h"
#include "vr_game_images.h"
#include "vr_game_space.h"
#include "vr_paint_panel.h"
#include "vr_world_tile_place.h"

namespace dxvk {

  /**
   * \brief The marker of the active quest's target, standing in the world
   *
   * The compass's arrow, pointing down, above the nearest target of the
   * active quest's objective (or the door that leads there, as on the
   * compass), with the distance to it, and a triangle pointing up or down
   * when the target is on another level. Panels are drawn over the scene,
   * so a target a floor up or down is seen through the floor, at its place.
   * See VrQuestMarkerConfig.
   *
   * Runs on the game's main thread.
   */
  class VrQuestMarker {

  public:

    VrQuestMarker(VrPainter& painter, IVRBackend& backend, VrGameImages& images);

    ~VrQuestMarker();

    void setSubmitter(VrFrameSubmitter* submitter) {
      m_panel.setSubmitter(submitter);
    }

    void setConfig(const VrQuestMarkerConfig& config) {
      m_config = config;
    }

    const VrQuestMarkerConfig& config() const {
      return m_config;
    }

    /**
     * \brief Shows the marker, or hides it
     *
     * \param [in] shown Whether the HUD is shown in the world now and there is a target
     * \param [in] target The target in the game world, in game units
     * \param [in] player The player in the game world, in game units
     * \param [in] reference Recenter reference, see vrMakeRecenterReference
     * \param [in] camera The game's camera this frame
     * \param [in] head Head pose in tracking space
     */
    void show(bool shown, const VrVector3& target, const VrVector3& player,
      const VrPose& reference, const VrGameCameraPose& camera, const VrPose& head);

    void hide();

  private:

    VrPaintPanel        m_panel;
    VrPaintList         m_list;
    VrGameImages&       m_images;
    VrQuestMarkerConfig m_config;

    bool                m_failed = false;
    bool                m_drawn  = false;
    bool                m_placed = false;
    int32_t             m_shownMetres = -2;
    int32_t             m_shownLevel  = 0;
    VrPose              m_shownPose   = { };
    float               m_shownWidth  = 0.0f;
    uint32_t            m_idleFrames  = 0;

  };

}
