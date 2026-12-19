#include "vr_preview_panels.h"

#include <array>
#include <atomic>
#include <mutex>

namespace dxvk {

  namespace {

    struct TrackedPanel {
      VrPreviewPanel panel;
      bool           shown = false;
    };

    struct TrackedPointer {
      VrPointerSubmission pointer;
      bool                shown = false;
    };

    std::atomic<bool> g_enabled = { false };
    std::mutex g_mutex;
    std::array<TrackedPanel, VrPanelCount> g_panels;
    std::array<TrackedPointer, VrHandCount> g_pointers;

  }


  void VrPreviewPanels::enable() {
    clear();
    g_enabled = true;
  }


  void VrPreviewPanels::clear() {
    std::lock_guard<std::mutex> lock(g_mutex);

    // A hidden panel keeps its texture until here, so that a panel shown
    // again without a new image (moved) is still drawn: the panels' owners
    // keep these textures alive anyway
    for (TrackedPanel& panel : g_panels)
      panel = TrackedPanel();

    for (TrackedPointer& pointer : g_pointers)
      pointer = TrackedPointer();
  }


  bool VrPreviewPanels::enabled() {
    return g_enabled;
  }


  void VrPreviewPanels::record(VrPanelId id, IDirect3DTexture9* texture, const VrPose& pose, float width,
      VrPanelAnchor anchor, bool premultiplied) {
    uint32_t index = uint32_t(id);

    if (!g_enabled || index >= VrPanelCount)
      return;

    std::lock_guard<std::mutex> lock(g_mutex);
    VrPreviewPanel& panel = g_panels[index].panel;
    panel.texture = texture;
    panel.pose = pose;
    panel.width = width;
    panel.anchor = anchor;
    panel.premultiplied = premultiplied;
  }


  void VrPreviewPanels::setShown(VrPanelId id, bool shown, const VrPose* pose, float width, VrPanelAnchor anchor) {
    uint32_t index = uint32_t(id);

    if (!g_enabled || index >= VrPanelCount)
      return;

    std::lock_guard<std::mutex> lock(g_mutex);
    TrackedPanel& panel = g_panels[index];
    panel.shown = shown;

    if (shown && pose) {
      panel.panel.pose   = *pose;
      panel.panel.width  = width;
      panel.panel.anchor = anchor;
    }
  }


  void VrPreviewPanels::setPointer(VrHand hand, const VrPointerSubmission* pointer) {
    uint32_t index = uint32_t(hand);

    if (!g_enabled || index >= VrHandCount)
      return;

    std::lock_guard<std::mutex> lock(g_mutex);
    g_pointers[index].shown = pointer != nullptr;

    if (pointer)
      g_pointers[index].pointer = *pointer;
  }


  void VrPreviewPanels::forgetShown() {
    std::lock_guard<std::mutex> lock(g_mutex);

    for (TrackedPanel& panel : g_panels)
      panel.shown = false;

    for (TrackedPointer& pointer : g_pointers)
      pointer.shown = false;
  }


  bool VrPreviewPanels::panel(VrPanelId id, VrPreviewPanel& result) {
    uint32_t index = uint32_t(id);

    if (!g_enabled || index >= VrPanelCount)
      return false;

    std::lock_guard<std::mutex> lock(g_mutex);
    const TrackedPanel& panel = g_panels[index];

    if (!panel.shown || !panel.panel.texture.ptr())
      return false;

    result = panel.panel;
    return true;
  }


  bool VrPreviewPanels::pointer(VrHand hand, VrPointerSubmission& result) {
    uint32_t index = uint32_t(hand);

    if (!g_enabled || index >= VrHandCount)
      return false;

    std::lock_guard<std::mutex> lock(g_mutex);

    if (!g_pointers[index].shown)
      return false;

    result = g_pointers[index].pointer;
    return true;
  }

}
