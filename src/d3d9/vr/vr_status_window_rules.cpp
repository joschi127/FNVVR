#include "vr_status_window_rules.h"

namespace dxvk {

  bool vrStatusWindowWanted(bool option, bool gameWindowHidden, bool previewShown, bool spectatorShown) {
    // The preview and the spectator are windows of their own already
    return option && gameWindowHidden && !previewShown && !spectatorShown;
  }


  bool VrDesktopWindows::start() {
    return change(State::Unmanaged, State::Status);
  }


  void VrDesktopWindows::stop() {
    m_state.store(State::Unmanaged);
  }


  bool VrDesktopWindows::requestSpectator() {
    return change(State::Status, State::Spectator);
  }


  bool VrDesktopWindows::closeSpectator() {
    // Closed again before the main thread took the window away: still only that
    return change(State::Spectator, State::Status) || m_state.load() == State::Status;
  }


  void VrDesktopWindows::spectatorFailed() {
    change(State::Spectator, State::Status);
  }


  VrDesktopWindows::Step VrDesktopWindows::step(bool spectatorOpen) const {
    switch (m_state.load()) {
      case State::Status:    return spectatorOpen ? Step::Close : Step::None;
      case State::Spectator: return spectatorOpen ? Step::None : Step::Open;
      default:               return Step::None;
    }
  }


  bool VrDesktopWindows::change(State from, State to) {
    return m_state.compare_exchange_strong(from, to);
  }


  bool VrQuitRequest::begin() {
    // After a yes the game quits: nothing more to ask
    if (m_quit.load() || m_taken.load())
      return false;

    bool expected = false;
    return m_asking.compare_exchange_strong(expected, true);
  }


  void VrQuitRequest::answer(bool quit) {
    if (quit)
      m_quit.store(true);

    m_asking.store(false);
  }


  bool VrQuitRequest::take() {
    if (!m_quit.exchange(false))
      return false;

    m_taken.store(true);
    return true;
  }


  void VrQuitRequest::failed() {
    m_taken.store(false);
  }

}
