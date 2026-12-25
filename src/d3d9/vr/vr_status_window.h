#pragma once

namespace dxvk {

  /**
   * \brief Small window on the desktop while the game plays in VR
   *
   * FNVVR hides the game's window (VrGameWindow). Without the spectator's or
   * the emulator preview's window the game then had no window at all: nothing
   * on the taskbar, nothing to close it with. This window says that the game
   * plays in the headset; closing it asks whether to quit, as closing the
   * spectator window does (d3d9.vrStatusWindow, ADR 0009).
   *
   * The window has a thread of its own, which also pumps its messages, and
   * the question whether to quit is a message box on a thread of its own:
   * neither waits for the game's threads nor holds them up. It never takes
   * the focus by itself (shown without activating, not activated by clicks).
   */
  class VrStatusWindow {

  public:

    /// Whether the window is wanted, see vrStatusWindowWanted
    static void configure(bool enabled);

    /**
     * \brief Shows the window, once, if configured
     *
     * \param [in] spectatorShown Whether the spectator window is shown, which
     *    is a window on the desktop already
     */
    static void start(bool spectatorShown);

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
     * Called on the game's main thread, once per frame.
     */
    static void applyQuit();

  };

}
