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
   * \brief Which of FNVVR's windows is on the desktop: the small one or the
   *    spectator's, opened with the small one's button
   *
   * The small window's button asks for the spectator window. The game's main
   * thread, which owns that window, opens it at its next frame; the small
   * window then goes. Closing a spectator window opened this way only brings
   * the small window back, and the game plays on. A spectator window that is
   * there from the start (d3d9.vrSpectator) is not managed here: closing it
   * asks whether to quit.
   *
   * Thread-safe: the buttons are on the small window's thread, the rest on
   * the game's.
   */
  class VrDesktopWindows {

  public:

    /// What the game's main thread has to do with the spectator window
    enum class Step { None, Open, Close };

    /// The small window is to be shown; \c false if it is managed already
    bool start();

    /// Neither window belongs on the desktop: the game does not play in VR
    void stop();

    /// The button; \c false if there is nothing to open or it is asked for already
    bool requestSpectator();

    /**
     * \brief The spectator window is closed by the player
     *
     * \returns \c true if that only leads back to the small window,
     *    \c false if it is to ask whether to quit the game
     */
    bool closeSpectator();

    /// The spectator window could not be opened: back to the small window
    void spectatorFailed();

    /**
     * \brief What to do now, for the main thread, once per frame
     * \param [in] spectatorOpen Whether the spectator window exists
     */
    Step step(bool spectatorOpen) const;

    /// Whether the small window is the one to be shown
    bool statusShown() const { return m_state.load() == State::Status; }

  private:

    enum class State { Unmanaged, Status, Spectator };

    bool change(State from, State to);

    std::atomic<State> m_state = { State::Unmanaged };

  };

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

    /// Whether a yes waits to be taken
    bool pending() const { return m_quit.load(); }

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
