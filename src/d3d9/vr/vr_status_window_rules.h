#pragma once

#include <atomic>

namespace dxvk {

  /**
   * \brief Whether the small "playing in VR" window is to be shown
   *
   * The game's window is hidden in VR (VrGameWindow). Without the
   * spectator's or the emulator preview's window the game would have no
   * window on the desktop at all: nothing to close it with, and Windows
   * treats it as a process in the background.
   *
   * \param [in] option d3d9.vrStatusWindow
   * \param [in] gameWindowHidden Whether FNVVR hides the game's window
   * \param [in] previewShown Whether the emulator's preview window is shown
   * \param [in] spectatorShown Whether the spectator window is shown
   */
  bool vrStatusWindowWanted(bool option, bool gameWindowHidden, bool previewShown, bool spectatorShown);

  /**
   * \brief The question whether to quit, asked when one of FNVVR's windows is closed
   *
   * At most one question is open at a time: closing a window again while
   * it is shown asks nothing more. A "yes" is taken once, by the game's
   * main thread, which then quits the game as the console's qqq does.
   * Thread-safe: asked and answered on the question's thread, taken on the
   * game's.
   */
  class VrQuitRequest {

  public:

    /// Starts a question; \c false if one is open already or the game quits
    bool begin();

    /// Ends the open question with the player's answer
    void answer(bool quit);

    /// Whether the player answered yes since the last call; true only once
    bool take();

    /**
     * \brief Gives a taken request back when the game could not be told to
     *    quit, so closing the window asks again
     */
    void failed();

    /// Whether a question is open
    bool asking() const { return m_asking.load(); }

  private:

    std::atomic<bool> m_asking = { false };
    std::atomic<bool> m_quit   = { false };
    std::atomic<bool> m_taken  = { false };

  };

}
