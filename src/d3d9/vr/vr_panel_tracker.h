#pragma once

#include <memory>

#include "vr_backend.h"

namespace dxvk {

  /**
   * \brief Passes everything to a backend and notes what it shows
   *
   * For the windows that draw the panels and lasers themselves: the
   * emulator's preview and the spectator window. A runtime composites the
   * panels into the headset's view only, so they learn which panels and
   * lasers are shown, and where, from here (see VrPreviewPanels). Put
   * between the backend and anything else that wraps it, so that it sees
   * every call the backend gets.
   */
  class VrPanelTracker : public IVRBackend {

  public:

    explicit VrPanelTracker(std::unique_ptr<IVRBackend> inner);

    const char* name() const override { return m_inner->name(); }
    VrVulkanRequirements queryVulkanRequirements() override { return m_inner->queryVulkanRequirements(); }
    std::vector<std::string> queryDeviceExtensions(VkPhysicalDevice physicalDevice) override {
      return m_inner->queryDeviceExtensions(physicalDevice);
    }
    VkPhysicalDevice selectPhysicalDevice(VkInstance instance) override {
      return m_inner->selectPhysicalDevice(instance);
    }
    bool beginSession(const VrGraphicsBinding& binding) override { return m_inner->beginSession(binding); }
    void endSession() override;
    bool beginPanelSession() override { return m_inner->beginPanelSession(); }
    VrSessionState sessionState() const override { return m_inner->sessionState(); }
    VrExtent recommendedEyeExtent() const override { return m_inner->recommendedEyeExtent(); }

    VrFrameTiming waitFrame() override { return m_inner->waitFrame(); }
    void beginFrame() override { m_inner->beginFrame(); }
    VrInputState pollInput(int64_t displayTime) override { return m_inner->pollInput(displayTime); }
    void setInputContext(VrInputContext context) override { m_inner->setInputContext(context); }
    std::array<VrEyeView, VrEyeCount> locateViews(int64_t displayTime) override {
      return m_inner->locateViews(displayTime);
    }

    bool supportsEyeTracking() override { return m_inner->supportsEyeTracking(); }
    bool locateGaze(std::array<VrGaze, VrEyeCount>& gaze) override { return m_inner->locateGaze(gaze); }

    bool submitFrame(const VrFrameSubmission& frame) override { return m_inner->submitFrame(frame); }
    void submitEmptyFrame(int64_t displayTime) override { m_inner->submitEmptyFrame(displayTime); }
    bool submitPanel(VrPanelId id, const VrPanelSubmission& panel) override;
    bool panelsNeedFrames() const override { return m_inner->panelsNeedFrames(); }
    void hidePanel(VrPanelId id) override;
    bool movePanel(VrPanelId id, const VrPose& pose, float width, VrPanelAnchor anchor) override;
    bool submitPanelPixels(VrPanelId id, const VrPanelPixels& panel) override {
      return m_inner->submitPanelPixels(id, panel);
    }

    void showPointer(VrHand hand, const VrPointerSubmission& pointer) override;
    void hidePointer(VrHand hand) override;
    void applyHaptic(VrHand hand, float amplitude, int64_t durationNs) override {
      m_inner->applyHaptic(hand, amplitude, durationNs);
    }
    void fadeView(float seconds, float opacity) override { m_inner->fadeView(seconds, opacity); }

  private:

    std::unique_ptr<IVRBackend> m_inner;

  };

}
