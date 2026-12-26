#include <algorithm>
#include <string>

#include "../../util/log/log.h"
#include "../../util/util_string.h"

#include "vr_button_legend.h"

namespace dxvk {

  namespace {

    using Layout = VrButtonLegendLayout;

    // The game's gamepad buttons, as its menus and HUD show them
    const char* buttonImage(char button) {
      switch (button) {
        case 'A': return "interface\\shared\\button\\general_button_a.dds";
        case 'B': return "interface\\shared\\button\\general_button_b.dds";
        case 'X': return "interface\\shared\\button\\general_button_x.dds";
        case 'Y': return "interface\\shared\\button\\general_button_y.dds";
        default:  return nullptr;
      }
    }

    // Height of a letter drawn instead of an image, as a share of the button's square
    constexpr float LetterShare = 0.6f;

    void paintButton(VrPaintList& list, char button, float top, const VrColour& colour,
        const VrImage* image, const VrPaintFont* font) {
      float left = 0.5f * (float(list.width()) - Layout::ButtonSize);

      if (image) {
        list.drawImage(*image, VrPaintImageUse::Shape, left, top,
          left + Layout::ButtonSize, top + Layout::ButtonSize, 0.0f, 0.0f, 1.0f, 1.0f, colour);
        return;
      }

      if (!font)
        return;

      std::string text(1, button);
      float capitals = std::max(font->metrics.glyph(button).ascent, 1.0f);
      float scale    = LetterShare * Layout::ButtonSize / capitals;
      float width    = VrPaintList::measureText(*font, text, scale);
      float baseline = top + 0.5f * (Layout::ButtonSize + capitals * scale);
      list.drawText(*font, text, 0.5f * (float(list.width()) - width), baseline, scale, colour);
    }

  }


  void vrPaintButtonLegend(VrPaintList& list, const VrButtonLegendButtons& buttons,
      const VrColour& colour, const VrImage* upper, const VrImage* lower, const VrPaintFont* font) {
    list.clear();

    float total = 2.0f * Layout::ButtonSize + Layout::ButtonGap;
    float top   = 0.5f * (float(list.height()) - total);

    paintButton(list, buttons.upper, top, colour, upper, font);
    paintButton(list, buttons.lower, top + Layout::ButtonSize + Layout::ButtonGap, colour, lower, font);
  }


  VrButtonLegend::VrButtonLegend(VrPainter& painter, IVRBackend& backend, VrGameImages& images, float width)
  : m_panel(painter, backend, VrPanelId::ButtonLegend),
    m_list(Layout::ImageWidth, Layout::ImageHeight),
    m_images(images),
    m_width(width) { }


  void VrButtonLegend::update(const VrPose* head, const VrControllerState* controllers, float dt) {
    if (m_failed)
      return;

    std::array<VrPose, VrHandCount> poses;
    std::array<const VrPose*, VrHandCount> legends = { };

    for (uint32_t i = 0; head && i < VrHandCount; i++) {
      if (!controllers[i].isActive)
        continue;

      poses[i]   = vrComputeButtonLegendPose(controllers[i], *head);
      legends[i] = &poses[i];
    }

    int32_t hand = m_gaze.update(head, legends, dt);

    if (hand < 0 || !legends[hand]) {
      m_panel.hide();
      return;
    }

    if (hand != m_drawnHand) {
      VrButtonLegendButtons buttons = vrButtonLegendButtons(VrHand(hand));
      const VrImage*     upper = m_images.picture(buttonImage(buttons.upper));
      const VrImage*     lower = m_images.picture(buttonImage(buttons.lower));
      const VrPaintFont* font  = m_images.font();

      vrPaintButtonLegend(m_list, buttons, VrGameImages::hudColour(), upper, lower, font);

      if (!m_panel.paint(m_list)) {
        Logger::err("VR: Failed to draw the button legend, it is not shown");
        m_failed = true;
        m_panel.hide();
        return;
      }

      // Drawn again on the next frame until the game has loaded what it shows
      m_drawnHand = (upper && lower) || font ? hand : -1;

      if (!m_logged) {
        Logger::info(str::format("VR: A hand is looked at, its button legend is shown (",
          upper && lower ? "the game's button images" : font ? "letters" : "nothing loaded yet", ")"));
        m_logged = true;
      }

      m_panel.show(*legends[hand], m_width);
      return;
    }

    m_panel.move(*legends[hand], m_width);
  }


  void VrButtonLegend::hide() {
    m_gaze.reset();
    m_panel.hide();
  }

}
