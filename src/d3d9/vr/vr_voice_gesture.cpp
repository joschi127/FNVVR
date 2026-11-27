#include <atomic>
#include <cstring>

#include "vr_voice_gesture.h"

namespace dxvk {

  namespace {

    std::atomic<int32_t> g_voiceGestureState = { -1 };

  }


  void VrVoiceGesture::setMode(VrVoiceGestureMode mode) {
    m_mode    = mode;
    m_talking = false;
    vrSetVoiceGestureState(mode == VrVoiceGestureMode::Off ? -1 : 0);
  }


  void VrVoiceGesture::update(bool pressed, bool held) {
    switch (m_mode) {
      case VrVoiceGestureMode::Off:
        m_talking = false;
        return;

      case VrVoiceGestureMode::Toggle:
        if (pressed)
          m_talking = !m_talking;
        break;

      case VrVoiceGestureMode::Hold:
        m_talking = held;
        break;
    }

    vrSetVoiceGestureState(m_talking ? 1 : 0);
  }


  int32_t vrVoiceGestureState() {
    return g_voiceGestureState.load(std::memory_order_relaxed);
  }


  void vrSetVoiceGestureState(int32_t state) {
    g_voiceGestureState.store(state, std::memory_order_relaxed);
  }


  bool vrParseVoiceGestureMode(const char* name, VrVoiceGestureMode& mode) {
    if (!name)
      return false;

    if (!std::strcmp(name, "off"))    { mode = VrVoiceGestureMode::Off;    return true; }
    if (!std::strcmp(name, "toggle")) { mode = VrVoiceGestureMode::Toggle; return true; }
    if (!std::strcmp(name, "hold"))   { mode = VrVoiceGestureMode::Hold;   return true; }
    return false;
  }

}
