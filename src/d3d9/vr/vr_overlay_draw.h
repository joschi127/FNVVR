#pragma once

#include <functional>
#include <vector>

#include "../d3d9_include.h"

#include "../../util/com/com_pointer.h"

#include "vr_preview_panels.h"
#include "vr_spectator_view.h"
#include "vr_types.h"

namespace dxvk {

  /**
   * \brief A corner of a quad drawn into a window, in pixels
   */
  struct VrOverlayVertex {
    float x   = 0.0f;
    float y   = 0.0f;
    /// One over the distance, for perspective correct texturing, 1 for flat quads
    float rhw = 1.0f;
    float u   = 0.0f;
    float v   = 0.0f;
  };

  /// Maps a point of an eye image (0 to 1 from the left and top) to the window's pixels
  using VrEyeToWindow = std::function<void(float u, float v, float& x, float& y)>;

  /**
   * \brief The panels in the order a headset shows them
   *
   * The menu, the tiles in the world and the compass, the head's HUD over
   * them, the hands' panels over that.
   */
  const std::vector<VrPanelId>& vrHeadsetPanelOrder();

  /// The colour a hand's laser is drawn in
  D3DCOLOR vrPointerColor(const VrPointerSubmission& pointer);

  /**
   * \brief Where a panel's corners land in a window, as an eye sees it
   *
   * \param [in] panel The panel, with its texture
   * \param [in] head The head pose, for panels anchored to the head
   * \param [in] eye The eye the window shows
   * \param [in] toWindow Maps the eye's image to the window
   * \param [out] corners Top left, top right, bottom right, bottom left
   * \returns \c false if a corner is not in front of the eye
   */
  bool vrProjectPanel(const VrPreviewPanel& panel, const VrPose& head, const VrEyeView& eye,
    const VrEyeToWindow& toWindow, VrOverlayVertex corners[4]);

  /**
   * \brief Where a hand's laser lands in a window, as an eye sees it
   * \returns \c false if an end is not in front of the eye
   */
  bool vrProjectPointer(const VrPointerSubmission& pointer, const VrEyeView& eye,
    const VrEyeToWindow& toWindow, VrOverlayVertex ends[2]);

  /**
   * \brief Draws textured quads, lines and dark areas over a window's image
   *
   * With the fixed function pipeline on the game's device: saves the
   * device's state before and puts it back after, so the game does not see
   * any of it. Render thread only.
   */
  class VrOverlayDraw {

  public:

    explicit VrOverlayDraw(IDirect3DDevice9* device);

    /// Starts drawing into a surface \returns \c false if nothing can be drawn
    bool begin(IDirect3DSurface9* target, uint32_t width, uint32_t height);

    /// Puts the device's state back
    void end();

    /// A textured quad, corners as from vrProjectPanel
    void quad(IDirect3DTexture9* texture, bool premultiplied, const VrOverlayVertex corners[4]);

    /// A whole texture, flat in a rectangle
    void image(IDirect3DTexture9* texture, bool premultiplied, const VrSpectatorRect& rect);

    /// A rectangle of one colour, blended by its alpha
    void fill(const VrSpectatorRect& rect, D3DCOLOR color);

    /// A line of one colour, blended by its alpha
    void line(const VrOverlayVertex ends[2], D3DCOLOR color);

  private:

    enum class Mode { None, Textured, Colored };

    void setMode(Mode mode);

    IDirect3DDevice9*          m_device;
    Com<IDirect3DStateBlock9>  m_state;
    Com<IDirect3DSurface9>     m_oldTarget;
    Com<IDirect3DSurface9>     m_oldDepth;
    bool                       m_drawing = false;
    bool                       m_began   = false;
    Mode                       m_mode    = Mode::None;

  };

}
