#include "vr_preview_panels.h"

#include <array>
#include <atomic>
#include <mutex>

namespace dxvk {

  namespace {

    struct TrackedPanel {
      VrPreviewPanel panel;
      bool           shown = false;
      // The order of the last image and the last hide: with the submission
      // thread a hide can arrive after the next image was already noted
      uint64_t       recorded = 0;
      uint64_t       hidden   = 0;
    };

    struct TrackedPointer {
      VrPointerSubmission pointer;
      bool                shown = false;
    };

    std::atomic<bool> g_enabled = { false };
    std::mutex g_mutex;
    uint64_t g_sequence = 0;
    std::array<TrackedPanel, VrPanelCount> g_panels;
    std::array<TrackedPointer, VrHandCount> g_pointers;

  }


  void VrPreviewPanels::enable() {
    clear();
    g_enabled = true;
  }


  void VrPreviewPanels::clear() {
    std::lock_guard<std::mutex> lock(g_mutex);

    for (TrackedPanel& panel : g_panels)
      panel = TrackedPanel();

    for (TrackedPointer& pointer : g_pointers)
      pointer = TrackedPointer();
  }


  void VrPreviewPanels::disable() {
    g_enabled = false;
    clear();
  }


  void VrPreviewPanels::releaseHidden() {
    // Released outside the lock: the last reference may free the texture
    std::array<Com<IDirect3DTexture9>, VrPanelCount> released;

    {
      std::lock_guard<std::mutex> lock(g_mutex);

      for (uint32_t i = 0; i < VrPanelCount; i++) {
        const TrackedPanel& panel = g_panels[i];

        if (!panel.shown && panel.recorded < panel.hidden && panel.panel.texture != nullptr)
          released[i] = std::move(g_panels[i].panel.texture);
      }
    }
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
    g_panels[index].recorded = ++g_sequence;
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

    if (!shown)
      panel.hidden = ++g_sequence;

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

    for (TrackedPanel& panel : g_panels) {
      panel.shown  = false;
      panel.hidden = ++g_sequence;
    }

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
