#include "vr_status_window_rules.h"

namespace dxvk {

  bool vrStatusWindowWanted(bool option, bool gameWindowHidden, bool previewShown, bool spectatorShown) {
    // The preview and the spectator are windows of their own already
    return option && gameWindowHidden && !previewShown && !spectatorShown;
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
