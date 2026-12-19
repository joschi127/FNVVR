#pragma once

#include <cstdint>
#include <string>

#include "vr_types.h"

namespace dxvk {

  /**
   * \brief What the spectator window shows of the interface
   *
   * The interface is not in the eye images: it is on the panels the runtime
   * draws over them (see VrStereoRenderer). Menus are shown in every mode.
   */
  enum class VrSpectatorHud : uint32_t {
    /// No HUD, only the world, the menus and the tiles in the world
    Off,
    /// The HUD at fixed places on the monitor, as a flat game shows it
    Flat,
    /// The panels where the headset shows them
    Vr,
  };

  /**
   * \brief Reads d3d9.vrSpectatorHud: off, 2d or vr, or 0, 1 or 2
   * \returns \c false if the text is none of them
   */
  bool vrParseSpectatorHud(const std::string& text, VrSpectatorHud& result);

  /**
   * \brief Settings of the spectator window, see dxvk.conf
   */
  struct VrSpectatorConfig {
    bool           enabled     = true;
    VrEye          eye         = VrEye::Right;
    /// Horizontal field of view shown, in degrees, 0 for the widest the eye allows
    float          fov         = 90.0f;
    bool           fullscreen  = true;
    /// Monitor of the fullscreen window, 0 for the primary one
    uint32_t       monitor     = 0;
    /// Width of the client area of the window when not fullscreen
    uint32_t       windowWidth = 1280;
    VrSpectatorHud hud         = VrSpectatorHud::Flat;
    /// Width of the compass bar of the 2D HUD, a share of the window's width
    float          compassWidth = 0.5f;
    /// How dark the world gets behind a menu, 0 to 1
    float          menuDim      = 0.5f;
  };

  /**
   * \brief A rectangle in the window, in pixels
   */
  struct VrSpectatorRect {
    float left   = 0.0f;
    float top    = 0.0f;
    float right  = 0.0f;
    float bottom = 0.0f;

    float width()  const { return right - left; }
    float height() const { return bottom - top; }
  };

  /**
   * \brief The part of an eye image the window shows
   *
   * In texture coordinates of the eye image, 0 to 1 from the left and top.
   */
  struct VrSpectatorCrop {
    float u0 = 0.0f;
    float v0 = 0.0f;
    float u1 = 1.0f;
    float v1 = 1.0f;
  };

  /**
   * \brief The part of an eye image to show in a window
   *
   * The eye images are not distorted: the runtime corrects for the lenses
   * only on the way to the headset. A rectangle centred on the eye's
   * forward axis, with the window's aspect ratio, so the image is neither
   * stretched nor squeezed, as wide as the field of view asks but never
   * beyond the eye's image on any side.
   *
   * \param [in] fov The eye's field of view
   * \param [in] windowAspect Width of the window over its height
   * \param [in] fovDegrees Horizontal field of view, 0 for the widest
   * \returns The whole image if the field of view or aspect is unusable
   */
  VrSpectatorCrop vrSpectatorCrop(const VrFov& fov, float windowAspect, float fovDegrees);

  /**
   * \brief Where a point of the eye image lands in the window
   *
   * \param [in] crop The shown part of the eye image
   * \param [in] u From 0 at the eye image's left edge to 1 at its right edge
   * \param [in] v From 0 at the eye image's top edge to 1 at its bottom edge
   */
  void vrSpectatorMapPoint(const VrSpectatorCrop& crop, float u, float v,
    float windowWidth, float windowHeight, float& x, float& y);

  /**
   * \brief The largest rectangle of an image's aspect inside an area, centred
   *
   * \param [in] scale Share of the area the rectangle may take, 0 to 1
   */
  VrSpectatorRect vrSpectatorFit(float imageWidth, float imageHeight,
    const VrSpectatorRect& area, float scale = 1.0f);

  /**
   * \brief Sizes of the HUD panels' images, width over height, 0 if not shown
   */
  struct VrSpectatorHudImages {
    float compass = 0.0f;
    float head    = 0.0f;
    float stand   = 0.0f;
    float wrist   = 0.0f;
  };

  /**
   * \brief Places of the HUD panels in the 2D HUD, empty if not shown
   */
  struct VrSpectatorHudLayout {
    VrSpectatorRect compass;
    VrSpectatorRect head;
    VrSpectatorRect stand;
    VrSpectatorRect wrist;
  };

  /**
   * \brief Lays the HUD out on the monitor the way a flat game does
   *
   * The compass bar, with the health and ammunition below it, at the top in
   * the middle. The head panel holds the game's own HUD texts (messages,
   * objectives, subtitles) where the game places them on its screen, so it
   * covers the window below the compass bar, whose left end the messages
   * would cover otherwise. The lines of conversation and chat at the
   * bottom in the middle. The health bar and compass of the right hand only
   * when the compass bar is not shown, at the bottom left.
   */
  VrSpectatorHudLayout vrSpectatorHudLayout(float windowWidth, float windowHeight,
    const VrSpectatorHudImages& images, float compassWidth);

}
