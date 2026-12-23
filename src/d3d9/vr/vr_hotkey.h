#pragma once

#include <string>

namespace dxvk {

  /**
   * \brief Virtual-key code of a key name from dxvk.conf
   *
   * Names: Space, Backspace, Tab, Enter, Insert, Delete, Home, End, PageUp,
   * PageDown, Pause, F1 to F12, A to Z and 0 to 9, upper or lower case.
   *
   * \param [in] name Key name, empty for none
   * \param [out] key Virtual-key code, 0 for none
   * \returns \c false if the name is unknown (\p key is 0 then)
   */
  bool vrParseKeyName(const std::string& name, int& key);

  /**
   * \brief A keyboard key FNVVR reads itself
   *
   * Keys sent to Fallout: New Vegas do not reach the game under FNVVR (run
   * c110), so a key for a VR action (a controller's touchpad swipe that a
   * tool turns into a key, for example) is read with GetAsyncKeyState,
   * whatever window is in front. Only the press counts, once.
   */
  class VrHotkey {
  public:
    VrHotkey() = default;
    explicit VrHotkey(int key) : m_key(key) { }

    bool enabled() const {
      return m_key != 0;
    }

    int key() const {
      return m_key;
    }

    /**
     * \brief Takes the key's state of this frame
     *
     * \param [in] down The key is held now
     * \returns \c true on the frame the key went down
     */
    bool update(bool down) {
      bool pressed = m_key != 0 && down && !m_down;
      m_down = down;
      return pressed;
    }

  private:
    int  m_key  = 0;
    bool m_down = false;
  };

}
