#include "vr_panel_tracker.h"

#include "vr_preview_panels.h"

namespace dxvk {

  VrPanelTracker::VrPanelTracker(std::unique_ptr<IVRBackend> inner)
  : m_inner(std::move(inner)) { }


  void VrPanelTracker::endSession() {
    VrPreviewPanels::forgetShown();
    m_inner->endSession();
  }


  bool VrPanelTracker::submitPanel(VrPanelId id, const VrPanelSubmission& panel) {
    bool shown = m_inner->submitPanel(id, panel);
    VrPreviewPanels::setShown(id, shown, &panel.pose, panel.width, panel.anchor);
    return shown;
  }


  void VrPanelTracker::hidePanel(VrPanelId id) {
    m_inner->hidePanel(id);
    VrPreviewPanels::setShown(id, false, nullptr, 0.0f, VrPanelAnchor::Room);
  }


  bool VrPanelTracker::movePanel(VrPanelId id, const VrPose& pose, float width, VrPanelAnchor anchor) {
    if (!m_inner->movePanel(id, pose, width, anchor))
      return false;

    VrPreviewPanels::setShown(id, true, &pose, width, anchor);
    return true;
  }


  void VrPanelTracker::showPointer(VrHand hand, const VrPointerSubmission& pointer) {
    m_inner->showPointer(hand, pointer);
    VrPreviewPanels::setPointer(hand, &pointer);
  }


  void VrPanelTracker::hidePointer(VrHand hand) {
    m_inner->hidePointer(hand);
    VrPreviewPanels::setPointer(hand, nullptr);
  }

}
