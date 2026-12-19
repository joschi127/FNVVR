#pragma once

namespace dxvk {

  /**
   * \brief Marks the presents of FNVVR's own windows on the game's device
   *
   * The preview and spectator windows present their own swapchains, which
   * run through the same present as the game's (VrSystem::onPresent). Those
   * presents are not game frames: the VR layer must not take them as one,
   * copy them to the menu panel or hide their window. Set for the present
   * of such a window, on the thread that presents.
   */
  class VrOwnPresent {

  public:

    VrOwnPresent()  { s_active = true; }
    ~VrOwnPresent() { s_active = false; }

    VrOwnPresent(const VrOwnPresent&) = delete;
    VrOwnPresent& operator = (const VrOwnPresent&) = delete;

    /// Whether this thread presents one of FNVVR's own windows now
    static bool active() { return s_active; }

  private:

    static inline thread_local bool s_active = false;

  };

}
