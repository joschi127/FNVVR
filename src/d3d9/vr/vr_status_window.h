#pragma once

#include "vr_status_window_rules.h"

namespace dxvk {

  /**
   * \brief Small window on the desktop while the game plays in VR
   *
   * FNVVR hides the game's window (VrGameWindow). Without the spectator's or
   * the emulator preview's window the game then had no window at all: nothing
   * on the taskbar, nothing to close it with. This window says that the game
   * plays in the headset, from the game's start on. It has two buttons: one
   * opens the spectator window in its place, until that is closed; the other
   * asks whether to quit, as closing this window does (d3d9.vrStatusWindow,
   * ADR 0009, the rules are VrDesktopWindows').
   *
   * The window has a thread of its own, which also pumps its messages, and
   * the question whether to quit is a message box on a thread of its own:
   * neither waits for the game's threads nor holds them up. It never takes
   * the focus by itself (shown without activating, not activated by clicks).
   */
  class VrStatusWindow {

  public:

    /// Whether the window may be shown, see vrStatusWindowWanted
    static void configure(bool enabled);

    static bool enabled();

    /// Shows the window if configured; does nothing while it or the
    /// spectator window it opened is shown
    static void start();

    /// Takes the window away: the game does not play in VR
    static void stop();

    /**
     * \brief What to do with the spectator window, see VrDesktopWindows::step
     *
     * Called on the game's main thread, once per frame, which then opens or
     * closes the window and reports it.
     */
    static VrDesktopWindows::Step spectatorStep(bool spectatorOpen);

    /// The spectator window was opened as asked, or could not be
    static void spectatorOpened(bool success);

    /// The spectator window is gone: this one comes back
    static void spectatorClosed();

    /**
     * \brief The player closes the spectator window
     *
     * \returns \c true if the window is to go and the game plays on. With
     *    \c false it stays, and whether to quit the game is asked
     */
    static bool closeSpectator();

    /**
     * \brief Asks on the desktop whether to quit the game
     *
     * From any thread, returns at once. One question at a time; a yes is
     * carried out by \ref applyQuit on the game's main thread.
     */
    static void askToQuit();

    /**
     * \brief Quits the game if the player said yes, as the console's qqq does
     *
     * Called on the game's main thread, once per frame. A yes given while
     * the game still starts waits until the game can be told.
     */
    static void applyQuit();

  };

}
