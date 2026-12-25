#pragma once

#include "vr_button_legend_layout.h"
#include "vr_game_images.h"
#include "vr_paint_panel.h"

namespace dxvk {

  /**
   * \brief Draws a hand's legend: its two face buttons stacked, as the game
   *    shows its gamepad buttons, in the HUD's colour
   *
   * \param [out] list Paint list of the layout's size
   * \param [in] buttons The buttons, upper one first
   * \param [in] colour The HUD's colour
   * \param [in] upper The game's image of the upper button, or \c nullptr
   *    to draw its letter in the font instead
   * \param [in] lower Same for the lower button
   * \param [in] font Font of the letters, or \c nullptr to draw none
   */
  void vrPaintButtonLegend(VrPaintList& list, const VrButtonLegendButtons& buttons,
    const VrColour& colour, const VrImage* upper, const VrImage* lower, const VrPaintFont* font);

  /**
   * \brief A small legend of the face buttons above the hand looked at
   *
   * For players new to the VR controllers (d3d9.vrButtonLegend, off by
   * default): Y above X just above the left controller, B above A just above
   * the right one, shown only while the player looks at that hand (see
   * VrButtonLegendGaze). One small panel, drawn again only when it moves to
   * the other hand.
   *
   * Only used on the game's main thread.
   */
  class VrButtonLegend {

  public:

    /**
     * \param [in] width Width of the legend in the room, in metres
     */
    VrButtonLegend(VrPainter& painter, IVRBackend& backend, VrGameImages& images, float width);

    void setSubmitter(VrFrameSubmitter* submitter) {
      m_panel.setSubmitter(submitter);
    }

    /**
     * \brief Shows the legend of the hand looked at, if any
     *
     * \param [in] head Head pose in tracking space, \c nullptr if not tracked
     * \param [in] controllers Both controllers, by VrHand
     * \param [in] dt Time since the previous frame, in seconds
     */
    void update(const VrPose* head, const VrControllerState* controllers, float dt);

    /**
     * \brief Hides the legend until a hand is looked at again
     */
    void hide();

  private:

    VrPaintPanel       m_panel;
    VrPaintList        m_list;
    VrGameImages&      m_images;
    float              m_width;
    VrButtonLegendGaze m_gaze;

    // Hand the image shows, or -1 before it was drawn completely
    int32_t            m_drawnHand = -1;
    bool               m_failed    = false;
    bool               m_logged    = false;

  };

}
