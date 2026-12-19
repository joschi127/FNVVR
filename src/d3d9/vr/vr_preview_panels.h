#pragma once

#include "../d3d9_include.h"

#include "../../util/com/com_pointer.h"

#include "vr_backend.h"

namespace dxvk {

  /**
   * \brief A panel as the preview and spectator windows draw it
   */
  struct VrPreviewPanel {
    Com<IDirect3DTexture9> texture;
    VrPose        pose;
    float         width  = 0.0f;
    VrPanelAnchor anchor = VrPanelAnchor::Room;
    bool          premultiplied = false;
  };

  /**
   * \brief Panels and lasers for the windows on the desktop
   *
   * A headset's runtime composites the panels and lasers into its view
   * only, and the emulator has no compositor at all, so the emulator's
   * preview (d3d9.vrPreviewPanels) and the spectator window draw them
   * themselves. The D3D9 texture of a panel is noted where it is handed to
   * the backend (VrD3D9Bridge, VrFrameSubmitter); which panels and lasers
   * are shown, and where, is noted by VrPanelTracker, which sees every call
   * the backend gets. Off unless enabled: nothing is kept then.
   *
   * The tracker's calls may come from the renderer's submission thread,
   * the others from the render thread: all of them lock.
   */
  class VrPreviewPanels {

  public:

    /// Turns the recording on: before the backend is wrapped in a VrPanelTracker
    static void enable();

    /// Lets go of every recorded panel's texture, as the device's textures go
    static void clear();

    /// Turns the recording off again and lets go of everything, when no window draws the panels
    static void disable();

    static bool enabled();

    /// Called for every panel handed to the backend through the D3D9 bridge
    static void record(VrPanelId id, IDirect3DTexture9* texture, const VrPose& pose, float width,
      VrPanelAnchor anchor, bool premultiplied);

    /// Called by the tracker when the backend shows, moves or hides a panel
    static void setShown(VrPanelId id, bool shown, const VrPose* pose, float width, VrPanelAnchor anchor);

    /// Called by the tracker when the backend shows or hides a laser, \c nullptr to hide
    static void setPointer(VrHand hand, const VrPointerSubmission* pointer);

    /// Called by the tracker when the session ends: nothing is shown any more
    static void forgetShown();

    /// Lets go of the textures of hidden panels: their owners may free them.
    /// On the game's thread, which owns the textures
    static void releaseHidden();

    /// The panel if it is shown and its texture known
    static bool panel(VrPanelId id, VrPreviewPanel& result);

    /// The hand's laser if it is shown
    static bool pointer(VrHand hand, VrPointerSubmission& result);

  };

}
