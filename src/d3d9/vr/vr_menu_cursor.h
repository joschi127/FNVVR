#pragma once

#include "vr_menu_pointer.h"
#include "vr_pipboy_panel_layout.h"

namespace dxvk {

  /**
   * \brief Moves the game's menu cursor and presses its mouse button
   *
   * Two calls of the game are redirected, see findings/input.md:
   *
   * - After OSInputGlobals::Poll has read the mouse, the left button and
   *   the wheel are replaced with the pointer's, and the real mouse's
   *   movement is dropped, while the pointer drives the cursor.
   * - Before InterfaceManager::UpdateCursor, the cursor's node is placed
   *   where the laser points. The game then derives the cursor's screen
   *   position, and the tile under it, as it does for the mouse.
   *
   * The interface only uses the cursor in mouse mode, which VrGamepadHook
   * switches to while the pointer drives the cursor.
   */
  class VrMenuCursor {

  public:

    /**
     * \brief Redirects the game's calls
     * \returns \c true if both calls matched and were redirected
     */
    static bool install();

    /**
     * \brief Whether the pointer may be used in the menus shown now
     *
     * Lockpicking and V.A.T.S. are driven by the sticks, which the
     * interface ignores in mouse mode.
     */
    static bool pointerAllowed();

    /**
     * \brief Whether the game's cursor is over a tile that takes clicks
     *
     * As the interface last picked it, in mouse mode. \c true when the
     * hooks are not installed, so that the trigger keeps clicking.
     */
    static bool overTarget();

    /**
     * \brief Whether the companion wheel is shown
     *
     * Its options are clicked with a laser, A and X as well as the
     * triggers, as in a dialogue.
     */
    static bool companionWheelShown();

    /**
     * \brief Whether the menu to wait or sleep is shown
     */
    static bool sleepWaitShown();

    /**
     * \brief Sets the pointer's state for the next game frame
     *
     * Called once per frame, on the game's thread.
     */
    static void update(const VrPointerState& state);

    /**
     * \brief Quicksaves with the game's own quicksave at the next poll of the
     *    game's input (the quicksave gesture). Nothing without the hook.
     */
    static void tapQuicksave();

    /**
     * \brief Whether the quicksave gesture can save (the hook and the game's
     *    quicksave were found); without it B at the Pip-Boy jumps as before
     */
    static bool quicksaveAvailable();

    /**
     * \brief Whether the menu panel shows the open Pip-Boy's screen
     *
     * The laser on the panel then places the point the Pip-Boy picks its
     * tiles at, see VrStereoRenderer::setPipBoyPanel. The panel shows the
     * top left part of the screen given by the crop's shares, on the
     * rectangle \c inside, its edges as shares of the panel's sides.
     */
    static void setPipBoyPanel(bool shown, const VrShareRect& crop,
      const VrPanelMargins& inside);
  };

}
